// SPDX-License-Identifier: MIT-0
// The app of lesson 11 (see lessons.hpp). Its code is in examples/todo.
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"

#include "lessons.hpp"
#include "todo.hpp"

namespace tutorial {
namespace {

// clang-format off
// guide:begin todo-scene
void buildScene(flecs::entity page) {
  page.set<plum::LayoutContainer>({.padding = glm::vec4{24}, .gap = 12,
                                   .align = plum::LayoutAlign::Stretch});
  const todo::Tasks tasks;
  todo::addTask(tasks, "Learn PLUM");
  todo::buildTodo(page, tasks);
}
// guide:end
// clang-format on

void finishedTodo(flecs::entity page) {
  buildScene(plum::spawn(page, plum::LayoutItem{.width = plum::SizeRule::grow(), .height = plum::SizeRule::fixed(300), .maxSize = {400, 1e9F}}));
}

}  // namespace

std::vector<Example> finishedApp() { return {{"finished-todo", "The to-do app with one task, Learn PLUM", finishedTodo}}; }

}  // namespace tutorial
