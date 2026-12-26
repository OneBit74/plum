// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <optional>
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
/// text. The value and state of a control of one's own go here too: bindWith<Accessible>()
/// keeps them current.
struct Accessible {
  AccessRole role{AccessRole::Unknown};  // Unknown: keep the role the engine finds
  std::string name{};                    // empty: keep the name the engine finds
  std::string description{};             // empty: the entity's Tooltip text, if any
  bool hidden{false};                    // leave the entity and its subtree out (decoration)
  /// Speak its text, and that of what is in it, when it changes: for a status line or an
  /// error message (Polite), never on by itself. An entity without a role becomes a group.
  /// Set it before the change that is to be heard.
  AccessLive live{AccessLive::Off};
  // For a control of one's own; unset: what the engine finds.
  std::string value{};                 // the value as text, where a number does not say it ("Medium")
  std::optional<bool> checked{};       // with AccessRole::CheckBox, Switch, RadioButton
  std::optional<double> number{};      // with AccessRole::Slider, SpinButton, ProgressIndicator
  std::optional<double> minimum{};
  std::optional<double> maximum{};
  std::optional<double> step{};
};

/// Event: a screen reader wants another value of a control that is Adjustable and has an
/// Accessible::number. Emitted on the control only. Its handler sets the value, within the
/// control's limits, and does what follows a change by the user (ValueChanged).
struct AdjustRequested {
  int steps{0};                   // up (1) or down (-1) by one step
  std::optional<double> value{};  // to this one instead
};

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

/// One line for a node, e.g. `CheckBox "Sound" checked` (debug views, tests).
[[nodiscard]] std::string describeAccessNode(const AccessNode& node);

}  // namespace plum
