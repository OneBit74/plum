// SPDX-License-Identifier: MIT-0
#include "tasks_app.hpp"

#include <memory>

#include "plum/core/undo.hpp"
#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/template_folder.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/undo.hpp"

#include "forget_templates.hpp"
#include "tasks_app_templates.hpp"
#include "todo.hpp"  // of examples/tasks

namespace tutorial {

flecs::entity runTasksApp(flecs::entity parent, const std::vector<std::string>& titles, std::size_t ticked) {
  const flecs::world world = parent.world();
  if (!plum::findTemplate(world, "TaskRow").is_valid()) {  // once: the lessons share a world
    todo::registerBehaviors(world);
  }
  forgetTemplates(world, {"TaskRow", "AddBar"});  // lesson 19 changes them
  plum::defineTemplates(world, tasks_app_templates());
  const flecs::entity page = plum::spawn(
      parent, plum::LayoutContainer{.gap = 12, .align = plum::LayoutAlign::Stretch},
      plum::LayoutItem{.width = plum::SizeRule::grow(), .height = plum::SizeRule::fixed(270), .maxSize = {460, 1e9F}});
  const auto history = std::make_shared<plum::UndoStack>();
  plum::effect(page, [history](flecs::entity) {});  // lives as long as the page
  const todo::Tasks tasks;
  for (const std::string& title : titles) {
    todo::addTask(tasks, title);
  }
  if (ticked > 0) {
    plum::recordChange(*history, "tick", tasks, [&] {
      tasks.mutate([ticked](std::vector<todo::Task>& all) {
        for (std::size_t i = 0; i < ticked && i < all.size(); ++i) {
          all[i].done = true;
        }
      });
    });
  }
  todo::buildTodo(page, tasks, *history);
  plum::useUndoStack(page, *history);
  return page;
}

}  // namespace tutorial
