// SPDX-License-Identifier: MIT-0
#pragma once

// A to-do list, the program the tutorial builds step by step (tutorial/). Here it is finished;
// main.cpp gives it a window, the tutorial shows it inside its first lesson.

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

/// The app's controls, as children of `parent` (a column). They show `tasks` and change it.
void buildTodo(flecs::entity parent, const Tasks& tasks);

}  // namespace todo
