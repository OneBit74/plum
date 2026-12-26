# Undo

**After this lesson** the user can take back every change to the tasks, with a button or with the
keyboard.

Remove a task below, tick another, and take both back:

<!-- demo: undo-todo -->
<img src="images/undo-todo.png" width="399" alt="The to-do app with three tasks">
<!-- /demo -->

## Why undo

You could ask "Really remove this task?" before every click on Remove. People stop reading such
questions after the third one and click Yes, also on the day when it was a mistake. Undo is better for
both sides: nothing gets in the way, and nothing is lost.

## A stack of steps

Undo needs a memory of what happened. PLUM's `UndoStack` is a list of **steps**. Each step knows
how to go back and how to go forward again. Here is the counter from lesson 1 with one:

<!-- guide-example: undo-counter -->
```cpp
const plum::State<int> count{0};
const auto history = std::make_shared<plum::UndoStack>();

plum::bindText(plum::makeLabel(page, ""), [count] {
  return "Clicked " + std::to_string(count.get()) + " times";
});
plum::makeButton(page, "Click me").observe<plum::Click>([count, history](plum::Click&) {
  plum::setState(*history, "click", count, count.get() + 1);
});
plum::makeButton(page, "Undo").observe<plum::Click>([history](plum::Click&) {
  history->undo();
});
plum::makeButton(page, "Redo").observe<plum::Click>([history](plum::Click&) {
  history->redo();
});
```

<img src="images/undo-counter.png" width="205" alt="A counter with a button to undo and one to redo">
<!-- /guide-example -->

`setState` sets a state, as `set` does, and also puts a step on the stack: the value before, the value
after, and a name for it. `undo` goes one step back, `redo` one forward. Click three times, undo
twice, and click again. Now Redo does nothing: a new step replaces the ones you had taken back.

The label is bound to `count`, so it follows by itself. Undo only changes the state, and that is why
it is so little work here. In a program whose click handlers change labels directly, undo
would have to know every one of them.

> `std::make_shared` creates an object that lives as long as somebody holds a copy of the pointer.
> Here the click handlers do. A stack cannot be copied itself, unlike a `State`.

## Recording a change of the tasks

The functions from lesson 11, `addTask`, `removeTask` and `removeDone`, change the tasks with
`mutate`. They can stay as they are. We only have to notice what they did. Add this to `todo.cpp`,
into the `namespace` without a name:

<!-- code: undo-record -->
```cpp
// Calls `change`, and records what it did to the tasks as one step.
void record(plum::UndoStack& history, std::string label, const Tasks& tasks,
            const std::function<void()>& change) {
  std::vector<Task> before = tasks.peek();
  change();
  const std::vector<Task>& after = tasks.peek();
  if (after != before) {
    history.push(std::move(label), std::make_unique<plum::StateChange<std::vector<Task>>>(
                                       tasks, std::move(before), after));
  }
}
```
<!-- /code -->

`record` copies the tasks, lets the change happen, and compares. If something is different, it
puts a step on the stack. `StateChange` is the step that `setState` made for you above. `push` is for
changes that were already made.

Is it not wasteful to copy the whole list for each step? For a few hundred tasks nobody will notice,
and it is very hard to get wrong. For large data, you can write steps of your own that remember only
what is different: see `UndoCommand` in the [guide](../../docs/GUIDE.md).

> `std::function<void()>` holds any function that you can call without arguments, a lambda too. The
> lambdas for `record` capture with `[&]`, by reference. That is fine because `record` calls them
> right away. A handler runs much later, so it must not do that with local variables.

## In the rows

Both handlers in `makeRow` now go through `record`:

<!-- code: undo-row -->
```cpp
box.observe<plum::Toggled>([tasks, task, &history](plum::Toggled& toggled) {
  record(history, "tick", tasks, [&] {
    setDone(tasks, task.get().id, toggled.on);
  });
});
remove.observe<plum::Click>([tasks, task, &history](plum::Click&) {
  record(history, "remove", tasks, [&] { removeTask(tasks, task.get().id); });
});
```
<!-- /code -->

`makeRow` gets the stack as one more parameter, `plum::UndoStack& history`. The handlers capture it
with `&history`, by reference, because it cannot be copied. That is only allowed if the stack lives
longer than the UI. We will take care of that in `main()`.

The checkbox used to change its own `task`. That worked, but such a change reaches the list only with
the next frame, and `record` compares right away. It would find no difference. So ticking gets a
function that changes the list itself, like the others:

<!-- code: undo-set-done -->
```cpp
void setDone(const Tasks& tasks, std::uint64_t id, bool done) {
  tasks.mutate([&](std::vector<Task>& all) {
    const auto found = std::ranges::find(all, id, &Task::id);
    if (found != all.end()) {
      found->done = done;
    }
  });
}
```
<!-- /code -->

## In the window

`buildTodo` gets the parameter too, here and in `todo.hpp`, which now needs
`#include "plum/core/undo.hpp"`. It hands the stack to the rows:

<!-- code: undo-rows -->
```cpp
plum::bindEach(list, tasks, &Task::id,
               [tasks, &history](flecs::entity rows, const plum::State<Task>& task) {
                 return makeRow(rows, tasks, task, history);
               });
```
<!-- /code -->

Adding a task is one more change to record:

<!-- code: undo-add -->
```cpp
const auto addTyped = [tasks, field, &history] {
  record(history, "add", tasks, [&] {
    if (addTask(tasks, field.get<plum::TextField>().text)) {
      field.ensure<plum::TextField>().text.clear();
      field.modified<plum::TextField>();
    }
  });
};
```
<!-- /code -->

And the row at the bottom gets the button. This replaces everything from `bottom` to the end of the
function:

<!-- code: undo-bottom -->
```cpp
const flecs::entity bottom = plum::spawn(parent, plum::rowLayout());
const flecs::entity left = plum::makeLabel(bottom, "", 0, plum::ThemeColor::TextDim);
left.set<plum::LayoutItem>({.width = plum::SizeRule::grow()});
plum::bindText(left, [tasks] { return summary(tasks.get()); });

const flecs::entity undo = plum::makeButton(bottom, "Undo");
undo.observe<plum::Click>([&history](plum::Click&) { history.undo(); });
plum::bindText(undo, [&history] { return "Undo " + history.undoLabel().get(); });
plum::bindShown(undo, [&history] { return history.canUndo().get(); });

const flecs::entity clear = plum::makeButton(bottom, "Remove done");
clear.observe<plum::Click>([tasks, &history](plum::Click&) {
  record(history, "remove done", tasks, [&] { removeDone(tasks); });
});
plum::bindShown(clear, [tasks] {
  return std::ranges::any_of(tasks.get(), &Task::done);
});
```
<!-- /code -->

`undoLabel` and `canUndo` are states of the stack, so the button can say what it will take back,
and is not there when there is nothing to undo. The text on the left grows now, which keeps both buttons
at the right, whichever of them is shown.

## In main.cpp

`buildScene` passes the stack on, and its last line is new:

<!-- code: undo-scene -->
```cpp
void buildScene(flecs::entity page, plum::SettingsStore& settings,
                plum::UndoStack& history) {
  page.set<plum::LayoutContainer>({.padding = glm::vec4{24}, .gap = 12,
                                   .align = plum::LayoutAlign::Stretch});
  const std::vector<todo::Task> first{{.id = 1, .title = "Learn PLUM"}};
  const todo::Tasks tasks = plum::persistent(settings, "tasks", first);
  todo::buildTodo(page, tasks, history);
  plum::useUndoStack(page.parent(), history);
}
```
<!-- /code -->

`useUndoStack` adds the keys that people know: Ctrl+Z to undo, Ctrl+Shift+Z or Ctrl+Y to redo, and
Cmd+Z and Cmd+Shift+Z on a Mac.

Why `page.parent()`? A key goes to the entity with the focus and from there up through its parents, as
a click does. But a click on Remove deletes the very button that had the focus. With no focus at all,
keys go to the root, the entity at the very top, and in your program that is the parent of `page`. A
stack connected to `page` would miss them.

In `main()`, write `plum::UndoStack history;` **above** `flecs::world world;`, and pass it to
`buildScene` as the last argument. The place matters. C++ destroys local variables in the opposite
order, so the world with all its handlers goes first and the stack after it.

Build it and remove a task. If the button does nothing or does not appear, a handler still changes the
tasks without `record`. If the program crashes when you close it, the stack is below the world.

## What the keys do in a text field

Type a word into the field and press Ctrl+Z. The word goes, not a task. A text field has an undo of
its own, and it gets the keys first while the cursor is in it. Click beside the field, and the keys
work on the tasks again. This is how people know it from other programs.

## Try it

- Add a button for redo beside the one for undo.
- Make a slider with undo. Drag it once: how many steps should that be?
- Which changes in the app should not be on the stack?

The steps are not saved. After a restart, the user starts with the tasks as they are and nothing to
take back, as in most programs.

In the [next lesson](15-images.md) the app gets a picture.

## Answers

<details>
<summary>A button for redo</summary>

It is the same with the other half of the stack:

<!-- guide-example: redo-button -->
```cpp
const flecs::entity redo = plum::makeButton(bottom, "Redo");
redo.observe<plum::Click>([&history](plum::Click&) { history.redo(); });
plum::bindText(redo, [&history] { return "Redo " + history.redoLabel().get(); });
plum::bindShown(redo, [&history] { return history.canRedo().get(); });
```

<img src="images/redo-button.png" width="192" alt="A button that says Redo add">
<!-- /guide-example -->

</details>

<details>
<summary>A slider</summary>

One step. Nobody wants to undo a drag pixel by pixel. With `true` as the last argument, `setState`
joins a change to the step before it:

<!-- guide-example: undo-slider -->
```cpp
const plum::State<float> volume{50.0F};
const auto history = std::make_shared<plum::UndoStack>();
plum::useUndoStack(page, *history);

const flecs::entity slider = plum::spawn(
    page, plum::Slider{.min = 0, .max = 100},
    plum::LayoutItem{plum::SizeRule::fixed(220), plum::SizeRule::fixed(8)});
plum::bind(slider, &plum::Slider::value, volume);
slider.observe<plum::ValueChanged>([volume, history](plum::ValueChanged& changed) {
  plum::setState(*history, "volume", volume, static_cast<float>(changed.value), true);
});
plum::makeButton(page, "Undo").observe<plum::Click>([history](plum::Click&) {
  history->undo();
});
```

<img src="images/undo-slider.png" width="316" alt="A slider and a button that undoes a drag">
<!-- /guide-example -->

`useUndoStack` is needed here for more than the keys: it notices when the user lets go and presses
again, and starts a new step then.

</details>

<details>
<summary>What does not belong on the stack</summary>

The light theme, how far the list is scrolled, the size of the window. They are not part of the
user's work. Someone who presses Ctrl+Z wants the task back, and would be surprised to see the colors
change.

</details>
