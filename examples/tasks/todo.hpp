// SPDX-License-Identifier: MIT-0

// The to-do list after part two of the tutorial (tutorial/): saved tasks, undo, templates, behaviors,
// animation, names for screen readers, a test and a package. ../todo is the app after part one.
// The lessons show parts of this code, so no line is longer than 90 characters.

// clang-format off
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <flecs.h>

#include "plum/core/state.hpp"
#include "plum/core/undo.hpp"

namespace todo {

struct Task {
  std::uint64_t id{0};  // tells tasks with the same title apart
  std::string title;
  bool done{false};

  friend bool operator==(const Task&, const Task&) = default;
};

using Tasks = plum::State<std::vector<Task>>;

/// Adds `title` at the end, without the spaces around it; an empty one is not added.
bool addTask(const Tasks& tasks, std::string title);
void removeTask(const Tasks& tasks, std::uint64_t id);
void removeDone(const Tasks& tasks);

/// "Nothing to do", "1 task left", "2 tasks left".
[[nodiscard]] std::string summary(const std::vector<Task>& tasks);

// guide:begin title-entered
/// Emitted on an AddBar when the user entered a title.
struct TitleEntered {
  std::string title;
};

/// The code behind the templates. Call it before the templates are used.
void registerBehaviors(const flecs::world& world);
// guide:end

/// The app's controls, as children of the column `parent`. They show and change `tasks`, and record
/// each change in `history`, which outlives them. Needs the templates AddBar and TaskRow.
void buildTodo(flecs::entity parent, const Tasks& tasks, plum::UndoStack& history);

}  // namespace todo
// clang-format on
