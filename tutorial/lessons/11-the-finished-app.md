# The finished app

**After this lesson** you have the whole to-do app in your own project. Almost every line of it is
something you have already seen.

<!-- demo: finished-todo -->
<img src="images/finished-todo.png" width="399" alt="The to-do app with one task, Learn PLUM">
<!-- /demo -->

## Two new files

So far everything was in `main.cpp`. The app gets files of its own: `todo.hpp` says what there is,
and `todo.cpp` does it. This is `todo.hpp`:

<!-- code: todo-header -->
```cpp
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
```
<!-- /code -->

`using Tasks` gives the long type a short name. The functions for the tasks are separate from the
function that builds the window, and that is on purpose.

> `operator==(...) = default` lets the compiler write the comparison of two tasks, member by member.
> With it, PLUM can tell whether a task really changed.

## The tasks

The first part of `todo.cpp` knows nothing about windows. It is plain C++ that changes a list, so you
could test it without opening a window:

<!-- code: todo-tasks -->
```cpp
#include "todo.hpp"

#include <algorithm>
#include <utility>

#include "plum/plum.hpp"

namespace todo {

bool addTask(const Tasks& tasks, std::string title) {
  const std::size_t first = title.find_first_not_of(' ');
  if (first == std::string::npos) {
    return false;
  }
  title = title.substr(first, title.find_last_not_of(' ') - first + 1);
  std::uint64_t id = 1;  // one more than the largest there is
  for (const Task& task : tasks.peek()) {
    id = std::max(id, task.id + 1);
  }
  tasks.mutate([&](std::vector<Task>& all) {
    all.push_back({.id = id, .title = std::move(title)});
  });
  return true;
}

void removeTask(const Tasks& tasks, std::uint64_t id) {
  tasks.mutate([id](std::vector<Task>& all) {
    std::erase_if(all, [id](const Task& task) { return task.id == id; });
  });
}

void removeDone(const Tasks& tasks) {
  tasks.mutate([](std::vector<Task>& all) {
    std::erase_if(all, [](const Task& task) { return task.done; });
  });
}

std::string summary(const std::vector<Task>& tasks) {
  const auto left = std::ranges::count(tasks, false, &Task::done);
  if (left == 0) {
    return "Nothing to do";
  }
  return std::to_string(left) + (left == 1 ? " task left" : " tasks left");
}
```
<!-- /code -->

`addTask` cuts spaces off both ends and refuses a title that has nothing else. A user will press Enter
in an empty field.

## One row

The second part makes the row for one task, as in lesson 9:

<!-- code: todo-row -->
```cpp
namespace {

const plum::LayoutContainer rowLayout{.direction = plum::LayoutDirection::Row, .gap = 8,
                                      .align = plum::LayoutAlign::Center};

// A task: a checkbox with its title, and a button that removes it.
flecs::entity makeRow(flecs::entity list, const Tasks& tasks,
                      const plum::State<Task>& task) {
  const flecs::entity row = plum::spawn(list, rowLayout);
  const flecs::entity box = plum::spawn(row, plum::Checkbox{});
  plum::bindWith<plum::Checkbox>(box, [task](plum::Checkbox& shown) {
    shown.label = task.get().title;
    shown.checked = task.get().done;
  });
  box.observe<plum::Toggled>([task](plum::Toggled& toggled) {
    task.mutate([&](Task& changed) { changed.done = toggled.on; });
  });

  const flecs::entity remove =
      plum::makeButton(row, "Remove", {.textSize = 13, .padding = {8, 3, 8, 3}});
  remove.set<plum::LayoutItem>({.shrink = 0, .pushToEnd = true});
  remove.observe<plum::Click>([tasks, task](plum::Click&) {
    removeTask(tasks, task.get().id);
  });
  return row;
}

}  // namespace
```
<!-- /code -->

`.shrink = 0` is new: when a long title needs more room than there is, the button does not get
smaller.

> The functions in a `namespace` without a name can only be used in this file.

## The window

The last part puts everything into the frame from lesson 5:

<!-- code: todo-window -->
```cpp
void buildTodo(flecs::entity parent, const Tasks& tasks) {
  // A field and a button. Enter in the one does what a click on the other does.
  const flecs::entity top = plum::spawn(parent, rowLayout);
  const flecs::entity field =
      plum::spawn(top, plum::TextField{.placeholder = "What needs to be done?"},
                  plum::LayoutItem{.width = plum::SizeRule::grow()});
  const flecs::entity add =
      plum::makeButton(top, "Add", {.role = plum::ThemeColor::Accent});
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
      parent,
      plum::LayoutContainer{.padding = glm::vec4{10}, .gap = 6,
                            .align = plum::LayoutAlign::Stretch},
      plum::LayoutItem{.width = plum::SizeRule::grow(), .height = plum::SizeRule::grow(),
                       .minSize = {0, 120}},
      plum::surface(plum::ThemeColor::Surface, plum::ThemeRadius::Control),
      plum::ScrollContainer{});
  plum::bindEach(list, tasks, &Task::id,
                 [tasks](flecs::entity rows, const plum::State<Task>& task) {
                   return makeRow(rows, tasks, task);
                 });

  const flecs::entity bottom = plum::spawn(parent, rowLayout);
  const flecs::entity left = plum::makeLabel(bottom, "", 0, plum::ThemeColor::TextDim);
  plum::bindText(left, [tasks] { return summary(tasks.get()); });
  const flecs::entity clear = plum::makeButton(bottom, "Remove done");
  clear.set<plum::LayoutItem>({.pushToEnd = true});
  clear.observe<plum::Click>([tasks](plum::Click&) { removeDone(tasks); });
  plum::bindShown(clear, [tasks] {
    return std::ranges::any_of(tasks.get(), &Task::done);
  });
}

}  // namespace todo
```
<!-- /code -->

Find these pieces in it:

- the field and the button, which both call `addTyped` (lesson 8);
- the list with `ScrollContainer` and `bindEach` (lesson 9);
- the summary and the button that is only there when it is useful (lesson 7);
- not one color in numbers (lesson 4).

`minSize` keeps the list at least 120 pixels tall, however small the window gets.

## Joining it to your program

Put the last three pieces one after the other into `todo.cpp`. Then three changes are left:

1. In `CMakeLists.txt`, add the new file: `add_executable(my_app main.cpp todo.cpp)`
2. At the top of `main.cpp`, add `#include "todo.hpp"`
3. In `main.cpp`, let `buildScene` build the app:

<!-- code: todo-scene -->
```cpp
void buildScene(flecs::entity page) {
  page.set<plum::LayoutContainer>({.padding = glm::vec4{24}, .gap = 12,
                                   .align = plum::LayoutAlign::Stretch});
  const todo::Tasks tasks;
  todo::addTask(tasks, "Learn PLUM");
  todo::buildTodo(page, tasks);
}
```
<!-- /code -->

The first line replaces the page's `LayoutContainer` by one that stretches its rows, as lesson 5
needed.

Build and start it. If the linker complains about an undefined symbol such as `todo::buildTodo`,
`todo.cpp` is missing in `CMakeLists.txt`.

## What is missing

Close the program and start it again: the tasks are gone. [Lesson 13](13-keeping-data.md) keeps them.
Other things to try now:

- a switch for the light theme;
- a button that sorts the tasks;
- a field that shows only tasks containing what you type.

The [guide](../../docs/GUIDE.md) has a recipe for most of what you will want next. Its section "Component reference" is the
place to look up what a component can do.

You can build a UI now. The [next lesson](12-the-tools.md) is about the tools under it. It ends part one.
Part two then makes this app one that you would want to use every day.
