// SPDX-License-Identifier: MIT-0

// A to-do list, the program the tutorial builds step by step (tutorial/). Here it is finished;
// main.cpp gives it a window. Lesson 11 shows this code, so no line is longer than 90 characters.

// clang-format off
// guide:begin todo-header
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <flecs.h>

#include "plum/core/state.hpp"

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

/// The app's controls, as children of the column `parent`. They show and change `tasks`.
void buildTodo(flecs::entity parent, const Tasks& tasks);

}  // namespace todo
// guide:end
// clang-format on
