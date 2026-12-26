# Keeping data

**After this lesson** your tasks are still there when the program starts again.

This is the start of part two. It takes the to-do app from lesson 11 and gives it what people expect
of a program they use every day. At the end of part two, it looks like this:

<!-- demo: finished-tasks -->
<img src="images/finished-tasks.png" width="411" alt="The to-do app after part two: every task is a card, and the last change can be undone">
<!-- /demo -->

Try it: tick a task, remove one, and take it back. The new look comes in lesson 19. Until then, the app
looks as it did, and learns what you cannot see in a picture.

Saving comes first. This is your app from lesson 11 again. Change some tasks. Then close the app and
start it again with the button. The last line shows what is saved. The tutorial keeps that in memory
only; your program will write it to a file.

<!-- demo: saved-tasks -->
<img src="images/saved-tasks.png" width="351" alt="The to-do app, a button that closes and starts it, and the text in its settings file">
<!-- /demo -->

## Where the tasks go

Memory is empty when a program starts, so whatever should last has to be in a file. PLUM's
`SettingsStore` looks after such a file. It holds pairs of a name and a text, for example:

```text
light=true
tasks=1 - Learn PLUM\n2 x Water the plants\n
```

You never open or close this file yourself. The store reads it when the program starts, waits a
second after a change so that ten quick changes are written once, and writes what is left when the
program ends.

It is meant for small things: settings, the last page, a list like ours. A program for documents
or pictures writes those to files of its own, which the user can name and copy.

## From tasks to text and back

The store knows how to write numbers, `bool` and strings. It cannot know what a `Task` is. You tell
it with a **codec**, a pair of functions: one makes a text of the value, the other reads it again. This
is the new file `saving.hpp`:

<!-- code: saving-codec -->
```cpp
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
```
<!-- /code -->

`encode` writes a line for each task. `decode` takes the text apart in the same order: a number, a
mark, the rest of the line.

> `template <>` with a type in the angle brackets is a **specialization**: the version of a template
> for one type. PLUM declares `SettingCodec<T>` for any `T`, and this is what it means for a list of
> tasks. You can do this for any type of your own.

> `std::optional` is a value that may be missing, and `std::nullopt` is the missing one. `std::ws`
> skips spaces.

Why can `decode` fail? People can open the file and change it, and an older version of your program
may have written something else. A file is input, like what a user types, so check it. If a line makes
no sense, `decode` says so, and the program starts with its default value instead of with half
a list.

## A state that is saved

Now the tasks need to come from the store. One line in `buildScene` does it:

<!-- code: saving-scene -->
```cpp
void buildScene(flecs::entity page, plum::SettingsStore& settings) {
  page.set<plum::LayoutContainer>({.padding = glm::vec4{24}, .gap = 12,
                                   .align = plum::LayoutAlign::Stretch});
  const std::vector<todo::Task> first{{.id = 1, .title = "Learn PLUM"}};
  const todo::Tasks tasks = plum::persistent(settings, "tasks", first);
  todo::buildTodo(page, tasks);
}
```
<!-- /code -->

`persistent` gives you an ordinary `State`. It starts with what is saved under the name `"tasks"`. If
there is nothing yet, it starts with the last argument. From then on, the store notices when it
changes.

`buildTodo` and everything in it stay exactly as they were. The rows, the field and the buttons work
on a state, and they do not care where its value came from. That is what you get for keeping the
tasks apart from the window in lesson 11.

## Joining it to your program

The store is a service, like the window and the fonts, so `main.cpp` has to ask for it. First, add
`#include "saving.hpp"` at the top. Then add this to `getServices()`, before the other lines
with `.install`:

<!-- code: saving-services -->
```cpp
.registerProvider([] {
  return plum::SettingsConfig{.saveBetweenRuns = true, .application = "To do"};
})
.install(plum::getSettingsComponent)
```
<!-- /code -->

`.application` names the folder for the file. Saving is off until you ask for it with
`.saveBetweenRuns`: a program should not leave files on someone's computer by accident.

Second, add `plum::SettingsStore` to both lists of services: the one in `using Services` and the one
after `fruit::Injector` in `main()`. If the compiler answers with a long message from Fruit, one of
the two is missing.

Third, replace the call of `buildScene` in `main()`:

<!-- code: saving-main -->
```cpp
auto* settings = services.get<plum::SettingsStore*>();
ui.setSettings(settings);  // looks for changes after each frame, and saves them
buildScene(page, *settings);
```
<!-- /code -->

Build it, add a task, close the window and start the program again. The task is there. The whole
program is in [examples/todo](../../examples/todo).

You find the file here:

- macOS: `~/Library/Application Support/To do/settings.txt`
- Linux: `~/.config/To do/settings.txt`
- Windows: `%APPDATA%\To do\settings.txt`

If the tasks do not come back, look into it. Without a line that starts with `tasks=`, nothing
was saved: check `ui.setSettings` and `.saveBetweenRuns`. With one, the program could not read
it: check `decode`.

## Where the user was

There is a second kind of thing to keep: where the user left the window, how far a list was scrolled,
which tab was open. That is not your data, so you do not need a state for it. Give the entity a name
with the component `Persist`. For our list, that is one line in `buildTodo`:

<!-- code: saving-scroll -->
```cpp
list.set<plum::Persist>({"tasks/list"});
```
<!-- /code -->

Now the list opens where the user left it. "Settings kept between runs" in the
[guide](../../docs/GUIDE.md) lists what `Persist` can keep, the place of the window included.

## Try it

- Add a switch for the light theme that is remembered. You need `persistent` with a `bool`, a
  `ToggleSwitch` and `useTheme` from lesson 10.
- Close the program, change the title of a task in the file, and start it again.
- Now replace the number at the start of a task by a word. What do you see when the program starts,
  and what happens to the other tasks?

Next, [Undo](14-undo.md): a click on Remove is quickly done, and now the task is gone from the file
as well.

## Answers

<details>
<summary>A remembered theme</summary>

This goes into `buildScene`:

<!-- guide-example: saved-switch -->
```cpp
const plum::State<bool> light = plum::persistent(settings, "light", false);
const flecs::entity lightSwitch =
    plum::spawn(page, plum::ToggleSwitch{.label = "Light theme"});
plum::bind(lightSwitch, &plum::ToggleSwitch::on, light);
plum::effect(page, [light](flecs::entity self) {
  plum::useTheme(self.world(), light.get() ? "Light" : "Dark");
});
```

<img src="images/saved-switch.png" width="222" alt="A switch for the light theme">
<!-- /guide-example -->

`bind` joins the switch and the state in both directions. `effect` is new. It runs its function
now, and again whenever a state in it changes. Use it for things that are not a text or a
component, such as choosing a theme. It also runs at the start, so the saved theme is there from the
first frame.

</details>

<details>
<summary>A changed title</summary>

The app shows the new title. The program has to be closed while you do this: it reads the file only
at the start, and writes its own tasks when they change.

</details>

<details>
<summary>A line that makes no sense</summary>

You see "Learn PLUM", as on the first start. `decode` returned `std::nullopt`, so `persistent` used
its last argument. Your other tasks are still in the file, until the first change writes the new
list over them. If the tasks were worth more, you could leave out only the bad line: write
`continue` instead of `return std::nullopt`.

</details>
