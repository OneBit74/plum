// SPDX-License-Identifier: MIT-0
// The code of lesson 14 (see lessons.hpp): examples/todo with undo. Where it says so, the app's code
// is as in todo.cpp.
#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "plum/plum.hpp"

#include "lessons.hpp"
#include "saving.hpp"
#include "todo.hpp"

namespace todo {
namespace {

// clang-format off
// guide:begin undo-record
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
// guide:end

// guide:begin undo-set-done
void setDone(const Tasks& tasks, std::uint64_t id, bool done) {
  tasks.mutate([&](std::vector<Task>& all) {
    const auto found = std::ranges::find(all, id, &Task::id);
    if (found != all.end()) {
      found->done = done;
    }
  });
}
// guide:end

const plum::LayoutContainer rowLayout{.direction = plum::LayoutDirection::Row, .gap = 8,
                                      .align = plum::LayoutAlign::Center};

flecs::entity makeRow(flecs::entity list, const Tasks& tasks, const plum::State<Task>& task,
                      plum::UndoStack& history) {
  const flecs::entity row = plum::spawn(list, rowLayout);
  const flecs::entity box = plum::spawn(row, plum::Checkbox{});
  plum::bindWith<plum::Checkbox>(box, [task](plum::Checkbox& shown) {
    shown.label = task.get().title;
    shown.checked = task.get().done;
  });
  const flecs::entity remove =
      plum::makeButton(row, "Remove", {.textSize = 13, .padding = {8, 3, 8, 3}});
  remove.set<plum::LayoutItem>({.shrink = 0, .pushToEnd = true});
  // guide:begin undo-row
  box.observe<plum::Toggled>([tasks, task, &history](plum::Toggled& toggled) {
    record(history, "tick", tasks, [&] {
      setDone(tasks, task.get().id, toggled.on);
    });
  });
  remove.observe<plum::Click>([tasks, task, &history](plum::Click&) {
    record(history, "remove", tasks, [&] { removeTask(tasks, task.get().id); });
  });
  // guide:end
  return row;
}

}  // namespace

// Beside the one in todo.hpp.
void buildTodo(flecs::entity parent, const Tasks& tasks, plum::UndoStack& history);
void buildTodo(flecs::entity parent, const Tasks& tasks, plum::UndoStack& history) {
  const flecs::entity top = plum::spawn(parent, rowLayout);
  const flecs::entity field =
      plum::spawn(top, plum::TextField{.placeholder = "What needs to be done?"},
                  plum::LayoutItem{.width = plum::SizeRule::grow()});
  const flecs::entity add = plum::makeButton(top, "Add", {.role = plum::ThemeColor::Accent});
  // guide:begin undo-add
  const auto addTyped = [tasks, field, &history] {
    record(history, "add", tasks, [&] {
      if (addTask(tasks, field.get<plum::TextField>().text)) {
        field.ensure<plum::TextField>().text.clear();
        field.modified<plum::TextField>();
      }
    });
  };
  // guide:end
  field.observe<plum::TextSubmitted>([addTyped] { addTyped(); });
  add.observe<plum::Click>([addTyped](plum::Click&) { addTyped(); });

  const flecs::entity list = plum::spawn(
      parent,
      plum::LayoutContainer{.padding = glm::vec4{10}, .gap = 6, .align = plum::LayoutAlign::Stretch},
      plum::LayoutItem{.width = plum::SizeRule::grow(), .height = plum::SizeRule::grow(), .minSize = {0, 120}},
      plum::surface(plum::ThemeColor::Surface, plum::ThemeRadius::Control),
      plum::ScrollContainer{});
  // guide:begin undo-rows
  plum::bindEach(list, tasks, &Task::id,
                 [tasks, &history](flecs::entity rows, const plum::State<Task>& task) {
                   return makeRow(rows, tasks, task, history);
                 });
  // guide:end

  // guide:begin undo-bottom
  const flecs::entity bottom = plum::spawn(parent, rowLayout);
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
  // guide:end
}
// clang-format on

}  // namespace todo

namespace tutorial {
namespace {

// clang-format off
// guide:begin undo-scene
void buildScene(flecs::entity page, plum::SettingsStore& settings,
                plum::UndoStack& history) {
  page.set<plum::LayoutContainer>({.padding = glm::vec4{24}, .gap = 12,
                                   .align = plum::LayoutAlign::Stretch});
  const std::vector<todo::Task> first{{.id = 1, .title = "Learn PLUM"}};
  const todo::Tasks tasks = plum::persistent(settings, "tasks", first);
  todo::buildTodo(page, tasks, history);
  plum::useUndoStack(page.parent(), history);
}
// guide:end
// clang-format on

// The store and the stack are in main() for the reader; here they live until the page is gone.
void undoTodo(flecs::entity page) {
  struct Kept {
    plum::SettingsStore settings;
    plum::UndoStack history;
  };
  const auto kept = std::make_shared<Kept>();
  plum::effect(page, [kept](flecs::entity) {});
  kept->settings.set("tasks", std::vector<todo::Task>{{.id = 1, .title = "Learn PLUM"}, {.id = 2, .title = "Water the plants", .done = true}, {.id = 3, .title = "Call Ada"}});
  buildScene(plum::spawn(page, plum::LayoutItem{.width = plum::SizeRule::grow(), .height = plum::SizeRule::fixed(320), .maxSize = {460, 1e9F}}),
             kept->settings, kept->history);
  // The keys without a focus go to the root, which is the tutorial's here and outlives the stack.
  flecs::entity root = page;
  while (root.parent().id() != 0) {
    root = root.parent();
  }
  root.observe<plum::KeyInput>([root, history = std::weak_ptr{kept}](plum::KeyInput& input) {
    const auto shortcut = plum::undoShortcut(input.event, plum::shortcutStyleOf(root.world()));
    if (const auto alive = history.lock(); alive != nullptr && shortcut && !input.handled) {
      (void)(*shortcut == plum::UndoShortcut::Undo ? alive->history.undo() : alive->history.redo());
      input.handled = true;
    }
  });
}

void undoCounter(flecs::entity page) {
  // clang-format off
  // guide:begin undo-counter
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
  // guide:end
  // clang-format on
}

void undoSlider(flecs::entity page) {
  // clang-format off
  // guide:begin undo-slider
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
  // guide:end
  // clang-format on
}

void redoButton(flecs::entity page) {
  const auto kept = std::make_shared<plum::UndoStack>();
  plum::effect(page, [kept](flecs::entity) {});
  plum::UndoStack& history = *kept;
  const plum::State<int> count{0};
  plum::setState(history, "add", count, 1);
  history.undo();
  const flecs::entity bottom = plum::spawn(page, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 8});
  // clang-format off
  // guide:begin redo-button
  const flecs::entity redo = plum::makeButton(bottom, "Redo");
  redo.observe<plum::Click>([&history](plum::Click&) { history.redo(); });
  plum::bindText(redo, [&history] { return "Redo " + history.redoLabel().get(); });
  plum::bindShown(redo, [&history] { return history.canRedo().get(); });
  // guide:end
  // clang-format on
}

}  // namespace

std::vector<Example> undoAndRedo() {
  return {
      {"undo-todo", "The to-do app with three tasks", undoTodo},
      {"undo-counter", "A counter with a button to undo and one to redo", undoCounter},
      {"redo-button", "A button that says Redo add", redoButton},
      {"undo-slider", "A slider and a button that undoes a drag", undoSlider},
  };
}

}  // namespace tutorial
