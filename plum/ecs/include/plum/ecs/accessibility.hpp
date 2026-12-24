// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include <flecs.h>

#include "plum/accessibility/accessibility.hpp"

namespace plum {

/// How screen readers see an entity, for what the engine cannot tell by itself (a custom
/// control, an image) or to rename a widget. The engine describes its widgets on its own
/// (a Checkbox is a check box named by its label, a Slider a slider with its range...),
/// plain text as labels, and anything Interactive and Focusable as a button named by its
/// text.
struct Accessible {
  AccessRole role{AccessRole::Unknown};  // Unknown: keep the role the engine finds
  std::string name{};                    // empty: keep the name the engine finds
  std::string description{};             // empty: the entity's Tooltip text, if any
  bool hidden{false};                    // leave the entity and its subtree out (decoration)
  /// Speak its text, and that of what is in it, when it changes: for a status line or an
  /// error message (Polite), never on by itself. An entity without a role becomes a group.
  /// Set it before the change that is to be heard.
  AccessLive live{AccessLive::Off};
};

/// The accessibility tree under `root`: the window node (id kAccessWindowNode, its children
/// the top-level nodes) first, then every node in depth-first order. Hidden subtrees and
/// engine overlays (focus ring, scrollbars, tooltips) are left out; entities without a role
/// pass their children up to the nearest node. A widget's parts (a checkbox's mark and
/// label) are not nodes of their own; a dropdown's list and a context menu's popups are
/// children of their owner. `focusNode` receives the node to report as focused: `focused`
/// or its nearest ancestor that is a node (else the window). `texts`: text fields get their
/// AccessNode::text; it is kept in the world and made again only for fields that changed.
[[nodiscard]] std::vector<AccessNode> buildAccessTree(flecs::entity root, float contentScale, flecs::entity focused,
                                                      std::uint64_t* focusNode = nullptr, bool texts = true);

/// Sends the tree to a screen-reader adapter: what changed since the last call, or
/// everything after the adapter (re)activated. UiSystem owns one.
class AccessTreeSender {
 public:
  /// Returns how many nodes it sent.
  std::size_t send(flecs::entity root, IAccessibility& access, float contentScale, flecs::entity focused);

 private:
  std::unordered_map<std::uint64_t, AccessNode> sent_;
  std::uint64_t activations_{0};
};

/// Turns screen-reader requests into the input widgets already handle: Click is a click
/// (bubbling, as from the keyboard), Focus a focus request, Increment/Decrement and SetValue
/// change sliders, number fields and text fields (emitting ValueChanged / TextChanged as
/// the user's changes do), ShowContextMenu a ContextRequested, Expand/Collapse and the moves
/// of a tree item what its keys do. Requests for entities
/// behind a modal, gone or unknown are ignored. Returns whether any was applied.
bool applyAccessActions(flecs::entity root, std::span<const AccessActionRequest> requests);

/// One line for a node, e.g. `CheckBox "Sound" checked` (debug views, tests).
[[nodiscard]] std::string describeAccessNode(const AccessNode& node);

void registerAccessibilityComponents(const flecs::world& world);

}  // namespace plum
