// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal: how what is built on the core of plum/ecs (the widgets) keeps view state with
// Persist (persistence.hpp lists what and under which keys). Each widget with some adds a
// PersistKind to the world when its components are registered; persistence.cpp does the
// core's: windows, positions, scrolling, texts.

#include <string>
#include <string_view>

#include <flecs.h>

#include "plum/ecs/persistence.hpp"

namespace plum::detail {

/// The store's key for `part` of what `persist` keeps.
std::string persistKey(const Persist& persist, std::string_view part);

/// What Persist keeps of one kind of entity. Plain functions, as nothing is captured.
struct PersistKind {
  bool (*matches)(flecs::entity entity){nullptr};
  /// Applies what is saved, if anything. `persist` is a copy: the entity may change.
  void (*restore)(flecs::entity entity, const Persist& persist, const SettingsStore& store){nullptr};
  void (*save)(flecs::entity entity, const Persist& persist, SettingsStore& store){nullptr};
  /// It is placed by something other than layout: its position is not its own to keep.
  bool placed{false};
};

/// Adds a kind (once: adding it again changes nothing). An entity may be of several: all of
/// them are restored and saved, in the order they were added.
void addPersistKind(const flecs::world& world, const PersistKind& kind);

/// The usual kind: entities with the component `C`.
template <typename C>
void persistComponent(const flecs::world& world,
                      void (*restore)(flecs::entity entity, const Persist& persist, const SettingsStore& store),
                      void (*save)(flecs::entity entity, const Persist& persist, SettingsStore& store),
                      bool placed = false) {
  addPersistKind(world, {.matches = [](flecs::entity entity) { return entity.has<C>(); },
                         .restore = restore,
                         .save = save,
                         .placed = placed});
}

}  // namespace plum::detail
