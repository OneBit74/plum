// SPDX-License-Identifier: MIT-0
// The window of the to-do list. What is in it: todo.cpp and templates/.
#include <cstdio>
#include <exception>
#include <vector>

#include <flecs.h>
#include <fruit/fruit.h>

#include "plum/plum.hpp"

#include "my_app_templates.hpp"
#include "saving.hpp"
#include "todo.hpp"

namespace {

using Services = fruit::Component<plum::Application, plum::IWindow, plum::IWindowSystem, plum::IRenderer, plum::IClipboard,
                                  plum::IFontCache, plum::IImageCache, plum::SettingsStore, plum::IAccessibility>;

Services getServices() {
  return fruit::createComponent()
      .registerProvider([] { return plum::WindowConfig{.title = "Tasks", .width = 480, .height = 480, .applicationId = PLUM_APP_ID}; })
      .registerProvider([] { return plum::AssetConfig{.root = plum::programDirectory() / PLUM_APP_ASSETS_DIR}; })
      .registerProvider([] { return plum::SettingsConfig{.saveBetweenRuns = true, .application = "Tasks"}; })
      .install(plum::getSettingsComponent)
      // guide:begin access-services
      .install(plum::getAccessibilityComponent)
      // guide:end
      // guide:begin image-services
      .install(plum::getImageCacheComponent)
      // guide:end
      .install(plum::getWindowComponent)
      .install(plum::getRendererComponent)
      .install(plum::getFontCacheComponent);
}

void buildScene(flecs::entity page, plum::SettingsStore& settings, plum::UndoStack& history) {
  page.set<plum::LayoutContainer>({.padding = glm::vec4{24}, .gap = 12, .align = plum::LayoutAlign::Stretch});
  const std::vector<todo::Task> first{{.id = 1, .title = "Learn PLUM"}};
  const todo::Tasks tasks = plum::persistent(settings, "tasks", first);
  todo::buildTodo(page, tasks, history);
  plum::useUndoStack(page.parent(), history);
}

}  // namespace

int main() try {
  fruit::Injector<plum::Application, plum::IWindow, plum::IWindowSystem, plum::IRenderer, plum::IClipboard, plum::IFontCache, plum::IImageCache,
                  plum::SettingsStore, plum::IAccessibility>
      services(getServices);
  auto* window = services.get<plum::IWindow*>();
  auto* app = services.get<plum::Application*>();

  plum::UndoStack history;  // used by the world's handlers, so it goes after it
  flecs::world world;
  plum::UiSystem ui(world, services.get<plum::IClipboard*>());
  plum::registerFontAssets(world, *services.get<plum::IFontCache*>(), "fonts/Inter-Regular.ttf");
  // clang-format off
  // guide:begin image-main
  plum::registerImageAssets(world, *services.get<plum::IImageCache*>());
  // guide:end
  // guide:begin access-main
  ui.setAccessibility(services.get<plum::IAccessibility*>());
  // guide:end
  // guide:begin inspector-main
  auto* windows = services.get<plum::IWindowSystem*>();
  ui.setWindowSystem(windows, window);  // the Inspector has a window of its own
  app->setWindowSystem(windows);
  plum::setUiWakeup(world, [window] { window->wake(); });
#ifndef NDEBUG
  plum::dev::install(ui);  // F12 opens it
#endif
  // guide:end
  // guide:begin templates-main
  todo::registerBehaviors(world);
  for (const auto& problem : plum::defineTemplates(world, my_app_templates())) {
    std::fprintf(stderr, "%s: %s\n", problem.file.c_str(), problem.message.c_str());
  }
#ifndef NDEBUG
  plum::dev::watchTemplates(world, my_app_templates());
#endif
  // guide:end
  // clang-format on

  auto* settings = services.get<plum::SettingsStore*>();
  ui.setSettings(settings);
  const flecs::entity root = world.entity("scene").set<plum::Transform2D>({});
  buildScene(plum::spawn(root, plum::LayoutContainer{}, plum::surface(plum::ThemeColor::Window)), *settings, history);

  app->setOnDemand(true);  // draw only when something changes
  app->run([&](plum::IRenderer& renderer) {
    ui.update(root, plum::uiInput(*window, app->seconds()), renderer);
    ui.draw(root, renderer);
    app->requestFrameIn(plum::UiSystem::nextFrameIn(world));
  });
} catch (const std::exception& error) {
  std::fprintf(stderr, "tasks: %s\n", error.what());
  return 1;
}
