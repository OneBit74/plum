// SPDX-License-Identifier: MIT-0
// The code of lesson 1 (see lessons.hpp).
#include <string>

#include "plum/ecs/bindings.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/widgets.hpp"

#include "lessons.hpp"
#include "todo.hpp"

namespace tutorial {
namespace {

void todoApp(flecs::entity page) {
  const todo::Tasks tasks;
  todo::addTask(tasks, "Read lesson 1");
  todo::addTask(tasks, "Open a window");
  todo::addTask(tasks, "Build this app");
  todo::buildTodo(plum::spawn(page, plum::LayoutContainer{.gap = 12, .align = plum::LayoutAlign::Stretch},
                              plum::LayoutItem{.width = plum::SizeRule::grow(), .height = plum::SizeRule::fixed(260), .maxSize = {400, 1e9F}}),
                  tasks);
}

void counter(flecs::entity page) {
  // clang-format off
  // guide:begin counter
  const plum::State<int> count{0};

  const flecs::entity label = plum::makeLabel(page, "");
  plum::bindText(label, [count] {
    return "Clicked " + std::to_string(count.get()) + " times";
  });

  const flecs::entity button = plum::makeButton(page, "Click me");
  button.observe<plum::Click>([count](plum::Click&) { count.set(count.get() + 1); });
  // guide:end
  // clang-format on
}

void secondText(flecs::entity page) {
  // clang-format off
  // guide:begin second-text
  const plum::State<int> count{0};

  const flecs::entity label = plum::makeLabel(page, "");
  plum::bindText(label, [count] {
    return "Clicked " + std::to_string(count.get()) + " times";
  });
  const flecs::entity second = plum::makeLabel(page, "");
  plum::bindText(second, [count] {
    return count.get() % 2 == 0 ? "That is an even number." : "That is an odd number.";
  });

  const flecs::entity button = plum::makeButton(page, "Click me");
  button.observe<plum::Click>([count](plum::Click&) { count.set(count.get() + 1); });
  // guide:end
  // clang-format on
}

}  // namespace

std::vector<Example> whatAUiIs() {
  return {{"todo-app", "The finished to-do app: a text field, an Add button and three tasks", todoApp},
          {"counter", "A text that says how often the button below it was clicked", counter},
          {"second-text", "The counter with a second text that says whether the number is even", secondText}};
}

}  // namespace tutorial
