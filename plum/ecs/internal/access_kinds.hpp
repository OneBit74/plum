// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal: how what is built on the core of plum/ecs (the widgets) tells screen readers what
// it is. Each widget adds an AccessKind to the world when its components are registered; the
// accessibility tree (accessibility.cpp) knows only the core's components (texts, buttons,
// text fields, scroll containers...) and asks the kinds for the rest.

#include <any>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <flecs.h>

#include "plum/accessibility/accessibility.hpp"

namespace plum::detail {

/// The node an entity becomes. `leaf`: the entities in it are its parts, no nodes of their own.
struct AccessDescription {
  AccessNode node;
  bool leaf{true};
};

/// One building of the tree: keeps what is worked out for a widget as a whole, so that not
/// each of its rows has to.
class AccessBuild {
 public:
  /// What `make()` returned for `entity` the first time it was asked for in this building.
  /// One type per entity.
  template <typename T, typename Make>
  const T& once(flecs::entity entity, const Make& make) {
    std::any& kept = kept_[entity.id()];
    if (!kept.has_value()) {
      kept = std::any{T{make()}};
    }
    return *std::any_cast<T>(&kept);
  }

 private:
  std::unordered_map<flecs::entity_t, std::any> kept_;
};

/// A kind of entity screen readers get to know. Plain functions, as nothing is captured.
struct AccessKind {
  /// Whether the entity is of this kind; the first kind added that matches counts.
  bool (*matches)(flecs::entity entity){nullptr};
  /// Its node; nullopt: none, the nodes in it belong to what is around it. Without a function
  /// the entity is left out with everything in it (an overlay that is no content).
  std::optional<AccessDescription> (*describe)(flecs::entity entity, AccessBuild& build){nullptr};
  /// For popups, which hang under the scene's top entity: what they are listed under.
  flecs::entity (*owner)(flecs::entity popup){nullptr};
  /// Does what a screen reader asks for; false: not this kind's, the usual happens (a click,
  /// focus, a context menu).
  bool (*act)(flecs::entity entity, const AccessActionRequest& request){nullptr};
  /// For a widget whose ScrollContainer is a part of it: that part, which its node's scroll
  /// actions move. Without a function the entity itself, if it scrolls.
  flecs::entity (*scroller)(flecs::entity entity){nullptr};
};

/// Adds a kind (once: adding it again changes nothing).
void addAccessKind(const flecs::world& world, const AccessKind& kind);
/// Adds a source of a node's description, asked when the application gave none; empty: none.
void addAccessHelp(const flecs::world& world, std::string (*help)(flecs::entity entity));

/// AccessKind::matches for entities with the component `C`.
template <typename C>
bool isAccessKind(flecs::entity entity) {
  return entity.has<C>();
}

// --- For the descriptions ---

/// A node whose parts are not nodes of their own.
inline AccessDescription accessLeaf(flecs::entity e, AccessRole role, std::string name = {}) {
  return {.node = {.id = e.id(), .role = role, .name = std::move(name)}, .leaf = true};
}
/// ... that is pressed.
inline AccessDescription accessPressed(flecs::entity e, AccessRole role, std::string name) {
  AccessDescription d = accessLeaf(e, role, std::move(name));
  d.node.actions.push_back(AccessAction::Click);
  return d;
}
/// A node with the nodes below it as its children.
inline AccessDescription accessGroup(flecs::entity e, AccessRole role, std::string name = {}) {
  return {.node = {.id = e.id(), .role = role, .name = std::move(name)}, .leaf = false};
}
/// The first text in `e`'s subtree (depth first, skipping hidden parts).
std::string firstText(flecs::entity e);

// --- Whether anyone listens ---

/// Set by UiSystem before anything is updated: whether a screen reader is connected to one of
/// its windows.
void setAccessConnected(const flecs::world& world, bool connected);
/// While true, a node's entity must not become another item: nodes are known by their entity,
/// so what the screen reader stands on would silently change. Widgets that would reuse an
/// entity for another item make a new one instead.
[[nodiscard]] bool accessConnected(const flecs::world& world);

}  // namespace plum::detail
