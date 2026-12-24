// SPDX-License-Identifier: MIT-0
// The to-do list's window. What is in it: todo.cpp.
#include <cstdio>
#include <exception>

#include <flecs.h>
#include <fruit/fruit.h>

#include "plum/plum.hpp"

#include "todo.hpp"

namespace {

using Services = fruit::Component<plum::Application, plum::IWindow, plum::IRenderer, plum::IClipboard, plum::IFontCache>;

Services getServices() {
  return fruit::createComponent()
      .registerProvider([] { return plum::WindowConfig{.title = "To do", .width = 420, .height = 480, .applicationId = PLUM_APP_ID}; })
      .registerProvider([] { return plum::AssetConfig{.root = plum::programDirectory() / PLUM_APP_ASSETS_DIR}; })
      .install(plum::getWindowComponent)
      .install(plum::getRendererComponent)
      .install(plum::getFontCacheComponent);
}

}  // namespace

int main() try {
  fruit::Injector<plum::Application, plum::IWindow, plum::IRenderer, plum::IClipboard, plum::IFontCache> services(getServices);
  auto* window = services.get<plum::IWindow*>();
  auto* app = services.get<plum::Application*>();

  flecs::world world;  // after the services, so it goes first
  plum::UiSystem ui(world, services.get<plum::IClipboard*>());
  plum::registerFontAssets(world, *services.get<plum::IFontCache*>(), "fonts/Inter-Regular.ttf");

  const flecs::entity root = world.entity("scene").set<plum::Transform2D>({});
  const flecs::entity panel =
      plum::spawn(root, plum::LayoutContainer{.padding = glm::vec4{16}, .gap = 12, .align = plum::LayoutAlign::Stretch},
                  plum::surface(plum::ThemeColor::Window));
  const todo::Tasks tasks;
  todo::addTask(tasks, "Learn PLUM");
  todo::buildTodo(panel, tasks);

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
