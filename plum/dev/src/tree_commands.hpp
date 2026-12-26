// SPDX-License-Identifier: MPL-2.0
#pragma once

// What the Inspector's trees of entities (the scene's, the templates') do alike: structure
// editing (tree_edit.hpp) by drags, keys and the context menu, and choosing the selection.

#include <cstdint>
#include <functional>
#include <string>

#include <flecs.h>

#include "plum/ecs/focus.hpp"
#include "inspector_state.hpp"
#include "plum/dev/inspector_parts.hpp"
#include "tree_edit.hpp"

namespace plum::dev {

class TreeCommands {
 public:
  /// `removeTemplate`: deletes a template, or says why it cannot (the Templates panel).
  /// `picked`: called with a row's entity when it becomes the selection. `refused`: told why
  /// a move of an entity of a template was refused. `pin`: opens a panel that stays on an entity.
  TreeCommands(InspectorState& state, std::function<void(flecs::entity)> removeTemplate,
               std::function<void(flecs::entity)> picked, std::function<void(const std::string&)> refused,
               std::function<void(flecs::entity, PinKind)> pin)
      : state_(state), removeTemplate_(std::move(removeTemplate)), picked_(std::move(picked)), refused_(std::move(refused)), pin_(std::move(pin)) {}

  /// Handles `tree` (a TreeView whose keys are entities of the application) and the menu on
  /// the scroll area around its rows, for the row a right click selects.
  void connect(flecs::entity tree, flecs::entity scroll, float textSize);
  [[nodiscard]] StructureEditor& editor() { return editor_; }

 private:
  void run(const TreeCommand& chosen);
  void onKey(KeyInput& input);
  // Whether `entity` stays where its template has it; says so.
  bool refuseMove(flecs::entity entity);
  [[nodiscard]] flecs::entity appEntity(std::uint64_t key) const;

  InspectorState& state_;
  std::function<void(flecs::entity)> removeTemplate_;
  std::function<void(flecs::entity)> picked_;
  std::function<void(const std::string&)> refused_;
  std::function<void(flecs::entity, PinKind)> pin_;
  StructureEditor editor_{state_.history, state_.writes};
  flecs::entity clipboard_;  // copied or cut (application's world)
  bool cut_{false};
};

}  // namespace plum::dev
