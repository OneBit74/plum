// SPDX-License-Identifier: MIT-0
#include "todo.hpp"

#include <algorithm>
#include <utility>

#include "plum/ecs/bindings.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/widgets.hpp"

namespace todo {

// ---- The tasks: plain C++ that knows nothing of the UI ---------------------------------

bool addTask(const Tasks& tasks, std::string title) {
  const std::size_t first = title.find_first_not_of(' ');
  if (first == std::string::npos) {
    return false;
  }
  title = title.substr(first, title.find_last_not_of(' ') - first + 1);
  std::uint64_t id = 1;
  for (const Task& task : tasks.peek()) {
    id = std::max(id, task.id + 1);
  }
  tasks.mutate([&](std::vector<Task>& all) { all.push_back({.id = id, .title = std::move(title)}); });
  return true;
}

void removeTask(const Tasks& tasks, std::uint64_t id) {
  tasks.mutate([id](std::vector<Task>& all) { std::erase_if(all, [id](const Task& task) { return task.id == id; }); });
}

void removeDone(const Tasks& tasks) {
  tasks.mutate([](std::vector<Task>& all) { std::erase_if(all, [](const Task& task) { return task.done; }); });
}

std::string summary(const std::vector<Task>& tasks) {
  const auto left = std::ranges::count(tasks, false, &Task::done);
  if (left == 0) {
    return "Nothing to do";
  }
  return std::to_string(left) + (left == 1 ? " task left" : " tasks left");
}

// ---- What is on the screen -------------------------------------------------------------

namespace {

// A task: a checkbox with its title, and a button that removes it.
flecs::entity makeRow(flecs::entity list, const Tasks& tasks, const plum::State<Task>& task) {
  const flecs::entity row =
      plum::spawn(list, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 8, .align = plum::LayoutAlign::Center});
  const flecs::entity check = plum::spawn(row, plum::Checkbox{});
  plum::bindWith<plum::Checkbox>(check, [task](plum::Checkbox& box) {
    box.label = task.get().title;
    box.checked = task.get().done;
  });
  check.observe<plum::Toggled>([task](plum::Toggled& toggled) {
    task.mutate([&](Task& t) { t.done = toggled.on; });
  });
  const flecs::entity remove = plum::makeButton(row, "Remove", {.textSize = 13, .padding = {8, 3, 8, 3}});
  remove.set<plum::LayoutItem>({.shrink = 0, .pushToEnd = true});
  remove.observe<plum::Click>([tasks, task](plum::Click&) { removeTask(tasks, task.peek().id); });
  return row;
}

}  // namespace

void buildTodo(flecs::entity parent, const Tasks& tasks) {
  // A field and a button, side by side: Enter in the one does what a click on the other does.
  const flecs::entity top =
      plum::spawn(parent, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 8, .align = plum::LayoutAlign::Center});
  const flecs::entity field = plum::spawn(top, plum::TextField{.placeholder = "What needs to be done?"},
                                          plum::LayoutItem{.width = plum::SizeRule::grow()});
  const flecs::entity add = plum::makeButton(top, "Add", {.role = plum::ThemeColor::Accent});
  const auto addTyped = [tasks, field] {
    if (addTask(tasks, field.get<plum::TextField>().text)) {
      field.ensure<plum::TextField>().text.clear();
      field.modified<plum::TextField>();
    }
  };
  field.observe<plum::TextSubmitted>([addTyped] { addTyped(); });
  add.observe<plum::Click>([addTyped](plum::Click&) { addTyped(); });

  // The tasks: a row for each, made and removed as the list changes.
  const flecs::entity list = plum::spawn(
      parent, plum::LayoutContainer{.padding = glm::vec4{10}, .gap = 6, .align = plum::LayoutAlign::Stretch},
      plum::LayoutItem{.width = plum::SizeRule::grow(), .height = plum::SizeRule::grow(), .minSize = {0, 120}},
      plum::surface(plum::ThemeColor::Surface, plum::ThemeRadius::Control), plum::ScrollContainer{});
  plum::bindEach(list, tasks, &Task::id,
                 [tasks](flecs::entity rows, const plum::State<Task>& task) { return makeRow(rows, tasks, task); });

  const flecs::entity bottom =
      plum::spawn(parent, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 8, .align = plum::LayoutAlign::Center});
  plum::bindText(plum::makeLabel(bottom, "", 0, plum::ThemeColor::TextDim), [tasks] { return summary(tasks.get()); });
  const flecs::entity clear = plum::makeButton(bottom, "Remove done");
  clear.set<plum::LayoutItem>({.pushToEnd = true});
  clear.observe<plum::Click>([tasks](plum::Click&) { removeDone(tasks); });
  plum::bindShown(clear, [tasks] { return std::ranges::any_of(tasks.get(), &Task::done); });
}

}  // namespace todo
