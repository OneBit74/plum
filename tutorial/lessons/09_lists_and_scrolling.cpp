// SPDX-License-Identifier: MIT-0
// The code of lesson 9 (see lessons.hpp).
#include <algorithm>
#include <string>
#include <vector>

#include "plum/core/state.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"

#include "lessons.hpp"

namespace tutorial {
namespace {

void aList(flecs::entity page) {
  // clang-format off
  // guide:begin a-list
  struct Task {
    int id{0};
    std::string title;
    bool done{false};
  };
  const plum::State<std::vector<Task>> tasks{
      {{1, "Water the plants"}, {2, "Pay the rent"}}};

  const flecs::entity list = plum::spawn(page, plum::LayoutContainer{.gap = 6});
  plum::bindEach(list, tasks, &Task::id,
                 [](flecs::entity parent, const plum::State<Task>& task) {
                   const flecs::entity row = plum::makeLabel(parent, "");
                   plum::bindText(row, [task] { return task.get().title; });
                   return row;
                 });

  plum::makeButton(page, "Add a task").observe<plum::Click>([tasks](plum::Click&) {
    tasks.mutate([](std::vector<Task>& all) {
      const int id = all.empty() ? 1 : all.back().id + 1;
      all.push_back({id, "Task number " + std::to_string(id)});
    });
  });
  // guide:end
  // clang-format on
}

void rowsThatChange(flecs::entity page) {
  // clang-format off
  // guide:begin rows-that-change
  struct Task {
    int id{0};
    std::string title;
    bool done{false};
  };
  const plum::State<std::vector<Task>> tasks{
      {{1, "Water the plants"}, {2, "Pay the rent", true}, {3, "Call Ada"}}};

  const auto makeRow = [tasks](flecs::entity parent, const plum::State<Task>& task) {
    const flecs::entity row = plum::spawn(
        parent, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 8,
                                      .align = plum::LayoutAlign::Center});
    const flecs::entity box = plum::spawn(row, plum::Checkbox{});
    plum::bindWith<plum::Checkbox>(box, [task](plum::Checkbox& shown) {
      shown.label = task.get().title;
      shown.checked = task.get().done;
    });
    box.observe<plum::Toggled>([task](plum::Toggled& toggled) {
      task.mutate([&toggled](Task& changed) { changed.done = toggled.on; });
    });

    plum::makeButton(row, "Remove").observe<plum::Click>([tasks, task](plum::Click&) {
      const int id = task.get().id;
      tasks.mutate([id](std::vector<Task>& all) {
        std::erase_if(all, [id](const Task& other) { return other.id == id; });
      });
    });
    return row;
  };
  const flecs::entity list = plum::spawn(page, plum::LayoutContainer{.gap = 6});
  plum::bindEach(list, tasks, &Task::id, makeRow);

  plum::bindText(plum::makeLabel(page, "", 0, plum::ThemeColor::TextDim), [tasks] {
    const auto left = std::ranges::count(tasks.get(), false, &Task::done);
    return std::to_string(left) + " left";
  });
  // guide:end
  // clang-format on
}

void scrolling(flecs::entity page) {
  // clang-format off
  // guide:begin scrolling
  const flecs::entity list =
      plum::spawn(page, plum::LayoutContainer{.padding = glm::vec4{10}, .gap = 6},
                  plum::LayoutItem{plum::SizeRule::fixed(240), plum::SizeRule::fixed(170)},
                  plum::surface(plum::ThemeColor::Surface, plum::ThemeRadius::Control),
                  plum::ScrollContainer{});
  for (int i = 1; i <= 30; ++i) {
    plum::makeLabel(list, "Task number " + std::to_string(i));
  }
  // guide:end
  // clang-format on
}

void sortTasks(flecs::entity page) {
  // clang-format off
  // guide:begin sort-tasks
  struct Task {
    int id{0};
    std::string title;
    bool done{false};
  };
  const plum::State<std::vector<Task>> tasks{
      {{1, "Water the plants"}, {2, "Pay the rent"}, {3, "Call Ada"}}};

  const flecs::entity list = plum::spawn(page, plum::LayoutContainer{.gap = 6});
  plum::bindEach(list, tasks, &Task::id,
                 [](flecs::entity parent, const plum::State<Task>& task) {
                   const flecs::entity row = plum::makeLabel(parent, "");
                   plum::bindText(row, [task] { return task.get().title; });
                   return row;
                 });

  plum::makeButton(page, "Sort by title").observe<plum::Click>([tasks](plum::Click&) {
    tasks.mutate([](std::vector<Task>& all) { std::ranges::sort(all, {}, &Task::title); });
  });
  // guide:end
  // clang-format on
}

}  // namespace

std::vector<Example> listsAndScrolling() {
  return {
      {"a-list", "Two tasks and a button that adds more", aList},
      {"rows-that-change", "Tasks with checkboxes and Remove buttons, and how many are left", rowsThatChange},
      {"scrolling", "A small box with a scrollbar; seven of its thirty lines show", scrolling},
      {"sort-tasks", "Three tasks and a button that sorts them", sortTasks},
  };
}

}  // namespace tutorial
