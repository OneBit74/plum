# Testing a UI

**After this lesson** a program clicks through your app and tells you what no longer works.

By now the app can do a lot: add, tick, remove, undo, with a mouse and with the keyboard. Any change
could break one of these. A **test** is code that uses your code and checks the result.

## Start with what has no window

The easiest things to test are plain functions. Do you remember why `addTask` and `summary` were kept
apart from the window in lesson 11? This is the reward:

<!-- code: test-tasks -->
```cpp
void testTasks() {
  const todo::Tasks tasks;
  check(todo::addTask(tasks, "  Call Ada "), "a title is added");
  check(tasks.peek().at(0).title == "Call Ada", "without the spaces around it");
  check(!todo::addTask(tasks, "   "), "spaces are no title");
  check(todo::summary(tasks.peek()) == "1 task left", "one task is counted");
}
```
<!-- /code -->

`check` is a small function that prints a message when something is wrong. Here is the start of the new
file `todo_test.cpp`:

<!-- code: test-program -->
```cpp
#include <cstdio>
#include <exception>
#include <string>
#include <vector>

#include "plum/plum.hpp"
#include "plum/testing/ui_test.hpp"

#include "my_app_templates.hpp"
#include "saving.hpp"
#include "todo.hpp"

int failures = 0;

void check(bool good, const char* what) {
  if (!good) {
    std::printf("FAILED: %s\n", what);
    ++failures;
  }
}

```
<!-- /code -->

And its end:

<!-- code: test-main -->
```cpp
int main() try {
  testTasks();
  testAddAndUndo();
  testKeyboard();
  testRemoveDone();
  testSpaces();
  std::printf(failures == 0 ? "All good\n" : "%d failed\n", failures);
  return failures == 0 ? 0 : 1;
} catch (const std::exception& error) {
  std::printf("%s\n", error.what());
  return 1;
}
```
<!-- /code -->

A test program needs no framework. It returns 0 when all is good and something else when not, and every
tool understands that.

> `int main() try { ... } catch` puts the whole function into a `try` block. PLUM's test functions throw
> an exception when they cannot find something.

## A window that is only pretended

For the UI, `plum::testing::UiTest` pretends to be a window. It has a world and a root, and it runs frames, but it
draws nothing. So a test is fast and runs on computers without a screen. This builds the app in one:

<!-- code: test-app -->
```cpp
// The app as in main(), with a window that is only pretended.
struct App {
  plum::UndoStack history;
  plum::testing::UiTest test;
  todo::Tasks tasks;

  App() {
    todo::registerBehaviors(test.world());
    plum::defineTemplates(test.world(), my_app_templates());
    const plum::LayoutContainer column{.padding = glm::vec4{24}, .gap = 12,
                                       .align = plum::LayoutAlign::Stretch};
    todo::buildTodo(plum::spawn(test.root(), column), tasks, history);
    plum::useUndoStack(test.root(), history);
  }
};
```
<!-- /code -->

It is `buildScene` again, without the store: every `App` starts with an empty list. Tests should not
depend on what an earlier one left behind, nor touch your real tasks.

> The order of the members matters, as in `main()`: they are destroyed from the last to the first, and
> `history` has to live longest.

## Using it like a person

Now the test does what you would do:

<!-- code: test-clicks -->
```cpp
void testAddAndUndo() {
  App app;
  app.test.click("New task");
  app.test.type("Water the plants");
  app.test.press(plum::Key::Enter);
  check(app.test.shows("Water the plants"), "Enter adds a task");
  check(app.test.shows("1 task left"), "the count follows");

  app.test.click("Remove Water the plants");
  app.test.wait(0.5);  // the row leaves first
  check(!app.test.shows("Water the plants"), "Remove removes it");
  check(app.test.shows("No tasks yet"), "an empty list says so");

  app.test.click("Undo remove");
  check(app.test.shows("Water the plants"), "Undo brings it back");
}
```
<!-- /code -->

- `click` finds a thing by the name that a screen reader says, and presses the mouse in the middle of it.
  The names from the last lesson pay off a second time.
- `type` and `press` go to whatever has the focus.
- `shows` tells whether something with that name is there.
- `wait` lets time pass. The row has to close before the task is gone. The test does not really wait: it
  tells the UI that half a second went by.

The test never looks at entities or components. It checks what the user would see. You can rebuild the
inside of the app as you like, and the test still tells you whether it works.

The keyboard deserves a test too. Things like the focus break easily, and nobody notices for weeks:

<!-- code: test-keyboard -->
```cpp
void testKeyboard() {
  App app;
  todo::addTask(app.tasks, "One");
  todo::addTask(app.tasks, "Two");
  app.test.wait(0.5);  // the rows come in: a button that moves is hard to click
  app.test.click("Remove One");
  app.test.wait(0.5);
  check(app.test.focusedName() == "Remove Two", "the next row has the focus");
  app.test.press(plum::Key::Enter);
  app.test.wait(0.5);
  check(app.tasks.peek().empty(), "Enter on it removes that one too");
}
```
<!-- /code -->

## Running it

Add this to the end of `CMakeLists.txt`:

```cmake
enable_testing()
add_executable(my_app_test todo_test.cpp todo.cpp)
target_link_libraries(my_app_test PRIVATE Plum::plum Plum::testing)
plum_add_templates(my_app_test templates NAME my_app_templates)
add_test(NAME my_app_test COMMAND my_app_test)
```

`UiTest` is in a library of its own, `Plum::testing`, since your app does not need it.

Build and run it:

```sh
cmake --build --preset debug
./build/debug/my_app_test
```

You should read "All good". The lines about a missing image cache before it are fine: nothing is drawn, so
the test does not need the picture. Now break something on purpose: remove the line with
`FocusMovesToNextRow` in `buildTodo`, build, and run it again. It says "FAILED: the next row has the
focus". Always do this once with a new test. A test that cannot fail tests nothing.

`ctest --test-dir build/debug` runs all tests of a project. That is useful once there are several, and it
is the command to run on a server after each change.

If `click` does not find something, the program prints the name and a list of what there is. Compare
the two; most often it is a typing error.

## What it cannot see

`UiTest` does not know whether your app is beautiful, or whether a text fits into its box: as we use
it here it has no fonts, so all texts have the size zero. Look at that yourself. (It can load the real ones; the guide
[says how](../../docs/GUIDE.md#testing-a-ui).)

Do not test everything either. PLUM's own buttons are tested. Test what you wrote, and above all what
went wrong before: when you find a mistake, first write the test that shows it, then correct it.

For larger projects, use a framework such as [GoogleTest](https://google.github.io/googletest/). It
prints both values when a comparison fails. `UiTest` works with any of them.

## Try it

- Write a test for "Remove done": two tasks, one is ticked, and it goes.
- Test that a task entered with spaces around it is shown without them, this time through the window.

One lesson is left: [Shipping it](23-shipping.md).

## Answers

<details>
<summary>Remove done</summary>

<!-- code: test-remove-done -->
```cpp
void testRemoveDone() {
  App app;
  todo::addTask(app.tasks, "One");
  todo::addTask(app.tasks, "Two");
  app.test.wait(0.5);
  app.test.click("Two");  // the checkbox
  check(app.test.shows("1 task left"), "a tick counts");
  app.test.click("Remove done");
  check(app.test.shows("One"), "what is not done stays");
  check(!app.test.shows("Two"), "what is done goes");
}
```
<!-- /code -->

The button "Remove done" is only there when a task is done. `click` would report it if not, so this
tests that as well. No `wait` is needed after it, since these rows go at once.

</details>

<details>
<summary>Spaces</summary>

<!-- code: test-spaces -->
```cpp
void testSpaces() {
  App app;
  app.test.click("New task");
  app.test.type("  Call Ada ");
  app.test.press(plum::Key::Enter);
  check(app.test.shows("Call Ada"), "a title is shown without the spaces around it");
}
```
<!-- /code -->

This one is close to what `testTasks` checks already. Both have their use: the first tells you exactly
which function is wrong, the second that all parts work together.

</details>
