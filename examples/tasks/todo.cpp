// SPDX-License-Identifier: MIT-0

// clang-format off
#include "todo.hpp"

#include <algorithm>
#include <functional>
#include <memory>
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

namespace {

// guide:begin bundle-row
// Things beside each other, on one line.
struct Row : plum::Bundle {
  plum::LayoutContainer layout{.direction = plum::LayoutDirection::Row, .gap = 8,
                               .align = plum::LayoutAlign::Center};
};
// guide:end

// guide:begin bundle-list
// The box around the tasks. It takes the room that is left, and scrolls.
struct TaskList : plum::Bundle {
  plum::LayoutContainer layout{.padding = glm::vec4{10}, .gap = 6,
                               .align = plum::LayoutAlign::Stretch};
  plum::LayoutItem item{.width = plum::SizeRule::grow(),
                        .height = plum::SizeRule::grow(), .minSize = {0, 120}};
  plum::Surface look = plum::surface(plum::ThemeColor::Surface,
                                     plum::ThemeRadius::Control);
  plum::ScrollContainer scroll;
};
// guide:end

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

void setDone(const Tasks& tasks, std::uint64_t id, bool done) {
  tasks.mutate([&](std::vector<Task>& all) {
    const auto found = std::ranges::find(all, id, &Task::id);
    if (found != all.end()) {
      found->done = done;
    }
  });
}

// guide:begin focus-next-function
// Moves the focus to the button of the next row, or of the one before when there is none.
void focusNext(flecs::entity row) {
  flecs::entity next;
  bool passed = false;
  bool found = false;
  row.parent().children([&](flecs::entity other) {
    const flecs::entity remove = plum::part(other, "remove");
    if (other == row) {
      passed = true;
    } else if (remove.is_valid() && !found) {  // the list has other things in it, too
      next = remove;
      found = passed;  // the first after the row; until then, the last before it
    }
  });
  if (next.is_valid()) {
    plum::requestFocus(row.world(), next);
  }
}
// guide:end

// A task: a checkbox with its title, and a button that removes it.
flecs::entity makeRow(flecs::entity list, const Tasks& tasks, const plum::State<Task>& task,
                      plum::UndoStack& history) {
  // guide:begin row-parts
  const flecs::entity row =
      plum::instantiate(list, plum::findTemplate(list.world(), "TaskRow"));
  const flecs::entity box = plum::part(row, "box");
  const flecs::entity remove = plum::part(row, "remove");
  // guide:end
  plum::bindWith<plum::Checkbox>(box, [task](plum::Checkbox& shown) {
    shown.label = task.get().title;
    shown.checked = task.get().done;
  });
  box.observe<plum::Toggled>([tasks, task, &history](plum::Toggled& toggled) {
    record(history, "tick", tasks, [&] {
      setDone(tasks, task.get().id, toggled.on);
    });
  });
  // guide:begin row-enters
  const plum::AnimatedField scale = plum::field(&plum::Transform2D::scale);
  plum::animate(row, plum::Tween{.field = scale, .to = glm::vec2{1, 1},
                                 .from = glm::vec2{1, 0}, .seconds = 0.2F});
  // guide:end
  // guide:begin row-leaves
  remove.observe<plum::Click>([row, scale](plum::Click&) {
    plum::animate(row, plum::Tween{.field = scale, .to = glm::vec2{1, 0},
                                   .seconds = 0.15F});
  });
  row.observe<plum::AnimationFinished>(
      [tasks, task, &history](flecs::entity self, plum::AnimationFinished&) {
        if (self.get<plum::Transform2D>().scale.y == 0) {  // not when it came in
          record(history, "remove", tasks, [&] { removeTask(tasks, task.get().id); });
        }
      });
  // guide:end
  // guide:begin row-names
  plum::bindWith<plum::Accessible>(remove, [task](plum::Accessible& said) {
    said.name = "Remove " + task.get().title;
  });
  // guide:end
  // guide:begin row-focus
  remove.observe<plum::Click>([row](plum::Click&) { focusNext(row); });
  // guide:end
  return row;
}

}  // namespace

// guide:begin add-bar-behavior
// The parts of the template that the code needs, by name.
struct AddBarParts {
  plum::PartRef field{"field"};
  plum::PartRef add{"add"};
};

void registerBehaviors(const flecs::world& world) {
  plum::behavior<AddBarParts>(world, "add-bar", [](flecs::entity bar,
                                                   const AddBarParts& parts) {
    const auto enter = [bar, field = parts.field.entity] {
      const std::string title = field.get<plum::TextField>().text;
      field.ensure<plum::TextField>().text.clear();
      field.modified<plum::TextField>();
      bar.emit<TitleEntered>({title});
    };
    parts.field->observe<plum::TextSubmitted>([enter] { enter(); });
    parts.add->observe<plum::Click>([enter](plum::Click&) { enter(); });
  });
}
// guide:end

void buildTodo(flecs::entity parent, const Tasks& tasks, plum::UndoStack& history) {
  // guide:begin add-bar-use
  const flecs::entity bar =
      plum::instantiate(parent, plum::findTemplate(parent.world(), "AddBar"));
  bar.observe<TitleEntered>([tasks, &history](TitleEntered& entered) {
    record(history, "add", tasks, [&] { addTask(tasks, entered.title); });
  });
  // guide:end
  // guide:begin field-name
  plum::part(bar, "field").set<plum::Accessible>({.name = "New task"});
  // guide:end

  // guide:begin bundle-list-use
  const flecs::entity list = plum::spawn(parent, TaskList{});
  // guide:end
  // guide:begin empty-list
  const flecs::entity empty = plum::spawn(
      list, plum::LayoutContainer{.padding = glm::vec4{20}, .gap = 10,
                                  .align = plum::LayoutAlign::Center});
  plum::spawn(empty, plum::ImageVisual{.path = "images/plum.png", .size = {96, 96}});
  plum::makeLabel(empty, "No tasks yet", 0, plum::ThemeColor::TextDim);
  plum::bindShown(empty, [tasks] { return tasks.get().empty(); });
  // guide:end
  plum::bindEach(list, tasks, &Task::id,
                 [tasks, &history](flecs::entity rows, const plum::State<Task>& task) {
                   return makeRow(rows, tasks, task, history);
                 });

  const flecs::entity bottom = plum::spawn(parent, Row{});
  const flecs::entity left = plum::makeLabel(bottom, "", 0, plum::ThemeColor::TextDim);
  left.set<plum::LayoutItem>({.width = plum::SizeRule::grow()});
  // guide:begin summary-live
  left.set<plum::Accessible>({.live = plum::AccessLive::Polite});
  // guide:end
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
}

}  // namespace todo
// clang-format on
