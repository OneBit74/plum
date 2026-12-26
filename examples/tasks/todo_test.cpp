// SPDX-License-Identifier: MIT-0
// clang-format off
// guide:begin test-program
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

// guide:end
// guide:begin test-tasks
void testTasks() {
  const todo::Tasks tasks;
  check(todo::addTask(tasks, "  Call Ada "), "a title is added");
  check(tasks.peek().at(0).title == "Call Ada", "without the spaces around it");
  check(!todo::addTask(tasks, "   "), "spaces are no title");
  check(todo::summary(tasks.peek()) == "1 task left", "one task is counted");
}
// guide:end

// guide:begin test-app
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
// guide:end

// guide:begin test-clicks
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
// guide:end

// guide:begin test-keyboard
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
// guide:end

// guide:begin test-remove-done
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
// guide:end

// guide:begin test-spaces
void testSpaces() {
  App app;
  app.test.click("New task");
  app.test.type("  Call Ada ");
  app.test.press(plum::Key::Enter);
  check(app.test.shows("Call Ada"), "a title is shown without the spaces around it");
}
// guide:end

// guide:begin test-main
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
// guide:end
// clang-format on
