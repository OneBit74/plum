// SPDX-License-Identifier: MIT-0
// The code of lesson 13 (see lessons.hpp). What it adds to the app is in examples/todo.
#include <memory>
#include <string>
#include <vector>

#include "plum/core/state.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/themes.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/settings/settings_store.hpp"

#include "lessons.hpp"
#include "saving.hpp"
#include "tasks_app.hpp"
#include "todo.hpp"

namespace tutorial {
namespace {

constexpr const char* kFirst = "Learn PLUM";

// Where part two leads.
void finishedTasks(flecs::entity page) { runTasksApp(page, {"Learn PLUM", "Water the plants", "Call Ada"}, 1); }

// Starts the app in `place` with what `saved` has, as a program does. `file` follows what is saved.
void startApp(flecs::entity place, const plum::SettingsValues& saved, const plum::State<plum::SettingsValues>& file) {
  const auto settings = std::make_shared<plum::SettingsStore>();
  for (const auto& [key, value] : saved) {
    settings->setValue(key, value);
  }
  const flecs::entity page = plum::spawn(place, plum::LayoutContainer{.gap = 12, .align = plum::LayoutAlign::Stretch},
                                         plum::LayoutItem{.width = plum::SizeRule::grow(), .height = plum::SizeRule::grow()});
  const todo::Tasks tasks = plum::persistent(*settings, "tasks", std::vector<todo::Task>{{.id = 1, .title = kFirst}});
  todo::buildTodo(page, tasks);
  page.children([](flecs::entity list) {
    if (list.has<plum::ScrollContainer>()) {
      // guide:begin saving-scroll
      list.set<plum::Persist>({"tasks/list"});
      // guide:end
    }
  });
  plum::effect(page, [tasks, settings, file](flecs::entity) {
    (void)tasks.get();  // again when they change
    settings->sync();
    file.set(settings->values());
  });
}

// The app, a button that ends and starts it, and what is in its settings file meanwhile.
void savedTasks(flecs::entity page) {
  const plum::State<plum::SettingsValues> file;
  const flecs::entity place =
      plum::spawn(page, plum::LayoutContainer{.align = plum::LayoutAlign::Stretch},
                  plum::LayoutItem{.width = plum::SizeRule::grow(), .height = plum::SizeRule::fixed(250), .maxSize = {400, 1e9F}});
  startApp(place, {}, file);
  plum::makeButton(page, "Close it and start it again").observe<plum::Click>([place, file](plum::Click&) {
    plum::afterEvents(place.world(), [place, file] {
      place.children([](flecs::entity old) { old.destruct(); });
      startApp(place, file.peek(), file);
    });
  });
  plum::makeLabel(page, "The settings file now:", 13, plum::ThemeColor::TextDim);
  const flecs::entity text = plum::makeLabel(page, "", 13).set<plum::LayoutItem>({.width = plum::SizeRule::grow(), .maxSize = {400, 1e9F}});
  text.ensure<plum::TextVisual>().wrap = true;
  plum::bindText(text, [file] {
    const std::string all = plum::formatSettings(file.get());
    const std::size_t start = all.find("tasks=");  // after a comment
    return start == std::string::npos ? "(nothing yet)" : all.substr(start, all.find('\n', start) - start);
  });
}

void savedSwitch(flecs::entity page) {
  // For the reader the store comes from main(); here it lives as long as the example.
  const auto store = std::make_shared<plum::SettingsStore>();
  plum::SettingsStore& settings = *store;
  plum::effect(page, [store](flecs::entity) {});
  // clang-format off
  // guide:begin saved-switch
  const plum::State<bool> light = plum::persistent(settings, "light", false);
  const flecs::entity lightSwitch =
      plum::spawn(page, plum::ToggleSwitch{.label = "Light theme"});
  plum::bind(lightSwitch, &plum::ToggleSwitch::on, light);
  plum::effect(page, [light](flecs::entity self) {
    plum::useTheme(self.world(), light.get() ? "Light" : "Dark");
  });
  // guide:end
  // clang-format on
}

}  // namespace

std::vector<Example> keepingData() {
  return {
      {"finished-tasks", "The to-do app after part two: every task is a card, and the last change can be undone", finishedTasks},
      {"saved-tasks", "The to-do app, a button that closes and starts it, and the text in its settings file", savedTasks},
      {"saved-switch", "A switch for the light theme", savedSwitch},
  };
}

}  // namespace tutorial
