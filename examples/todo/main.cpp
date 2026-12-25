// SPDX-License-Identifier: MIT-0
// The to-do list's window. What is in it: todo.cpp; how the tasks are kept: saving.hpp. Lesson 13
// shows parts of this.
#include <cstdio>
#include <exception>
#include <vector>

#include <flecs.h>
#include <fruit/fruit.h>

#include "plum/plum.hpp"

#include "saving.hpp"
#include "todo.hpp"

namespace {

using Services = fruit::Component<plum::Application, plum::IWindow, plum::IRenderer, plum::IClipboard, plum::IFontCache, plum::SettingsStore>;

Services getServices() {
  return fruit::createComponent()
      .registerProvider([] { return plum::WindowConfig{.title = "To do", .width = 420, .height = 480, .applicationId = PLUM_APP_ID}; })
      .registerProvider([] { return plum::AssetConfig{.root = plum::programDirectory() / PLUM_APP_ASSETS_DIR}; })
      // clang-format off
      // guide:begin saving-services
      .registerProvider([] {
        return plum::SettingsConfig{.saveBetweenRuns = true, .application = "To do"};
      })
      .install(plum::getSettingsComponent)
      // guide:end
      // clang-format on
      .install(plum::getWindowComponent)
      .install(plum::getRendererComponent)
      .install(plum::getFontCacheComponent);
}

// clang-format off
// guide:begin saving-scene
void buildScene(flecs::entity page, plum::SettingsStore& settings) {
  page.set<plum::LayoutContainer>({.padding = glm::vec4{24}, .gap = 12,
                                   .align = plum::LayoutAlign::Stretch});
  const std::vector<todo::Task> first{{.id = 1, .title = "Learn PLUM"}};
  const todo::Tasks tasks = plum::persistent(settings, "tasks", first);
  todo::buildTodo(page, tasks);
}
// guide:end
// clang-format on

}  // namespace

int main() try {
  fruit::Injector<plum::Application, plum::IWindow, plum::IRenderer, plum::IClipboard, plum::IFontCache, plum::SettingsStore> services(getServices);
  auto* window = services.get<plum::IWindow*>();
  auto* app = services.get<plum::Application*>();

  flecs::world world;  // after the services, so it goes first
  plum::UiSystem ui(world, services.get<plum::IClipboard*>());
  plum::registerFontAssets(world, *services.get<plum::IFontCache*>(), "fonts/Inter-Regular.ttf");

  const flecs::entity root = world.entity("scene").set<plum::Transform2D>({});
  const flecs::entity page = plum::spawn(root, plum::LayoutContainer{}, plum::surface(plum::ThemeColor::Window));
  // clang-format off
  // guide:begin saving-main
  auto* settings = services.get<plum::SettingsStore*>();
  ui.setSettings(settings);  // looks for changes after each frame, and saves them
  buildScene(page, *settings);
  // guide:end
  // clang-format on

  app->setOnDemand(true);  // draw only when something changes
  app->run([&](plum::IRenderer& renderer) {
    ui.update(root, plum::uiInput(*window, app->seconds()), renderer);
    ui.draw(root, renderer);
    app->requestFrameIn(plum::UiSystem::nextFrameIn(world));
  });
} catch (const std::exception& error) {
  std::fprintf(stderr, "todo: %s\n", error.what());
  return 1;
}
