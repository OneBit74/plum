# Lists and scrolling

**After this lesson** you can show a list of any length that changes while the program runs.

## A row for every task

A program with a list has two things to keep equal: the tasks it knows, and the rows on the screen.
You could make and delete the rows yourself, as in lesson 6. Then every change of the list needs
matching code for the rows. `bindEach` does it for you:

<!-- guide-example: a-list -->
```cpp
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
```

<img src="images/a-list.png" width="212" alt="Two tasks and a button that adds more">
<!-- /guide-example -->

You give it four things: where the rows go, the list, what identifies a task, and a function that
makes one row. The click only changes the list. `mutate` hands you the value inside the state, to
change it in place.

## Why an id?

When the list changes, PLUM compares it with the rows it has. It makes rows for new tasks, deletes
the rows of tasks that are gone, and moves the others. For that it must recognize a task, and two
tasks may well have the same title. So each gets a number that never changes: its **key**, here
`&Task::id`.

Do not use the position in the list as a key. When the first task goes, every other task gets a new
position, and PLUM would take each for another one.

## Rows that change their task

The function for a row gets a `State<Task>`: this one task. Read it in a binding, and the row follows.
Change it, and the change goes into the list:

<!-- guide-example: rows-that-change -->
```cpp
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
```

<img src="images/rows-that-change.png" width="330" alt="Tasks with checkboxes and Remove buttons, and how many are left">
<!-- /guide-example -->

- `bindWith` is for a component with several members that depend on a state. The function gets the
  component and fills them in.
- `Toggled` is the event of a checkbox the user clicked. The handler changes the task, not the box.
- Remove changes the list. The row disappears because its task is gone. No `afterEvents` is needed,
  as `bindEach` deletes the row at a safe moment.

> The lines with `erase_if` and `ranges::count` are ordinary C++20. `&Task::done` tells `count` which
> member to look at.

## More than fits

A long list needs a scrollbar. Add a `ScrollContainer` to the container that holds the rows. Use the
mouse wheel, or drag the bar:

<!-- guide-example: scrolling -->
```cpp
const flecs::entity list =
    plum::spawn(page, plum::LayoutContainer{.padding = glm::vec4{10}, .gap = 6},
                plum::LayoutItem{plum::SizeRule::fixed(240), plum::SizeRule::fixed(170)},
                plum::surface(plum::ThemeColor::Surface, plum::ThemeRadius::Control),
                plum::ScrollContainer{});
for (int i = 1; i <= 30; ++i) {
  plum::makeLabel(list, "Task number " + std::to_string(i));
}
```

<img src="images/scrolling.png" width="336" alt="A small box with a scrollbar; seven of its thirty lines show">
<!-- /guide-example -->

If nothing scrolls, look at the height. The container needs one that does not depend on its content,
so `fixed` or `grow`. With `fit` it simply gets as tall as the whole list, and there is nothing to
scroll.

Every task has a row here, also those you cannot see. That is fine for hundreds. For many thousands,
`ListView` makes only the rows in view: see "A long list" in the
[guide](../../docs/GUIDE.md).

## Try it

- Add a button that sorts the tasks by title. Which code for the rows do you need?
- Join the pieces: put the field from lesson 8 above the list, and let it add tasks. Lesson 11 has the
  answer.

The app is almost complete. [Next](10-themes.md) we change its colors.

## Answer

<details>
<summary>Sorting the tasks</summary>

None. You sort the list, and the rows follow. They are moved, not made again:

<!-- guide-example: sort-tasks -->
```cpp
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
```

<img src="images/sort-tasks.png" width="212" alt="Three tasks and a button that sorts them">
<!-- /guide-example -->

</details>
