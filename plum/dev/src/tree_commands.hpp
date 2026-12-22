// SPDX-License-Identifier: MPL-2.0
#pragma once

// What the Inspector's trees of entities (the scene's, the templates') do alike: structure
// editing (tree_edit.hpp) by drags, keys and the context menu, and choosing the selection.

#include <cstdint>
#include <functional>

#include <flecs.h>

#include "plum/ecs/focus.hpp"
#include "inspector_state.hpp"
#include "tree_edit.hpp"

namespace plum::dev {

class TreeCommands {
 public:
  /// `removeTemplate`: deletes a template, or says why it cannot (the Templates panel).
  /// `picked`: called with a row's entity when it becomes the selection.
  TreeCommands(InspectorState& state, std::function<void(flecs::entity)> removeTemplate,
               std::function<void(flecs::entity)> picked)
      : state_(state), removeTemplate_(std::move(removeTemplate)), picked_(std::move(picked)) {}

  /// Handles `tree` (a TreeView whose keys are entities of the application) and the menu on
  /// the scroll area around its rows, for the row a right click selects.
  void connect(flecs::entity tree, flecs::entity scroll, float textSize);
  [[nodiscard]] StructureEditor& editor() { return editor_; }

 private:
  void run(const TreeCommand& chosen);
  void onKey(KeyInput& input);
  [[nodiscard]] flecs::entity appEntity(std::uint64_t key) const;

  InspectorState& state_;
  std::function<void(flecs::entity)> removeTemplate_;
  std::function<void(flecs::entity)> picked_;
  StructureEditor editor_{state_.history, state_.writes};
  flecs::entity clipboard_;  // copied or cut (application's world)
  bool cut_{false};
};

}  // namespace plum::dev
