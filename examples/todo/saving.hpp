// SPDX-License-Identifier: MIT-0
// How the tasks are saved. Lesson 13 shows this code, so no line is longer than 90 characters.

// clang-format off
// guide:begin saving-codec
#pragma once

#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "plum/settings/settings_store.hpp"

#include "todo.hpp"

/// Tasks as text, a line for each: "1 - Learn PLUM", or "1 x Learn PLUM" when it is done.
template <>
struct plum::SettingCodec<std::vector<todo::Task>> {
  static std::string encode(const std::vector<todo::Task>& tasks) {
    std::string text;
    for (const todo::Task& task : tasks) {
      text += std::to_string(task.id) + (task.done ? " x " : " - ") + task.title + "\n";
    }
    return text;
  }

  static std::optional<std::vector<todo::Task>> decode(std::string_view text) {
    std::vector<todo::Task> tasks;
    std::istringstream lines{std::string{text}};
    for (std::string line; std::getline(lines, line);) {
      std::istringstream in{line};
      todo::Task task;
      char mark = ' ';
      if (!(in >> task.id >> mark >> std::ws) || !std::getline(in, task.title)) {
        return std::nullopt;  // not a task
      }
      task.done = mark == 'x';
      tasks.push_back(task);
    }
    return tasks;
  }
};
// guide:end
// clang-format on
