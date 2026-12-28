// SPDX-License-Identifier: MPL-2.0
#pragma once

// What the Inspector's trees of entities (the scene's, the templates') do alike: structure
// editing (tree_edit.hpp) by drags, keys and the context menu, and choosing the selection.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <flecs.h>

#include "plum/ecs/focus.hpp"
#include "inspector_state.hpp"
#include "plum/dev/inspector_parts.hpp"
#include "tree_edit.hpp"

namespace plum::dev {

class TreeCommands {
 public:
  /// `removeTemplate`: deletes a template, or says why it cannot (the Templates panel).
  /// `picked`: called when rows become the selection. `refused`: told why something was refused,
  /// "" when what it said is over. `pin`: opens a panel that stays on an entity.
  TreeCommands(InspectorState& state, std::function<void(flecs::entity)> removeTemplate,
               std::function<void()> picked, std::function<void(const std::string&)> refused,
               std::function<void(flecs::entity, PinKind)> pin)
      : state_(state), removeTemplate_(std::move(removeTemplate)), picked_(std::move(picked)), refused_(std::move(refused)), pin_(std::move(pin)) {}

  /// Handles `tree` (a TreeView whose keys are entities of the application) and the menu on
  /// the scroll area around its rows, for the row a right click selects (a selected one: for
  /// all of them).
  void connect(flecs::entity tree, flecs::entity scroll, float textSize);
  [[nodiscard]] StructureEditor& editor() { return editor_; }

 private:
  void run(const TreeCommand& chosen);
  // The same with several entities selected or in the clipboard; false when it is not for them.
  bool runForSeveral(TreeMenu command);
  void drop(const TreeMoveRequested& dropped);
  // The tree's selection changed, with the row `key`.
  void choose(flecs::entity tree, std::uint64_t key);
  void onKey(KeyInput& input);
  // Moves `entity`, or says why it cannot leave the instance it is a part of.
  bool move(flecs::entity entity, flecs::entity target, TreeDropPlace place);
  [[nodiscard]] flecs::entity appEntity(std::uint64_t key) const;

  InspectorState& state_;
  std::function<void(flecs::entity)> removeTemplate_;
  std::function<void()> picked_;
  std::function<void(const std::string&)> refused_;
  std::function<void(flecs::entity, PinKind)> pin_;
  StructureEditor editor_{state_.history, state_.writes};
  std::vector<flecs::entity> clipboard_;  // copied or cut (application's world)
  bool cut_{false};
};

}  // namespace plum::dev
