// SPDX-License-Identifier: MIT-0
// The program of lesson 2, whole: it is built as tutorial_first_window.
// clang-format off
// NOLINTBEGIN(bugprone-exception-escape): without error handling, to keep the lesson short
// guide:begin first-window
#include <flecs.h>
#include <fruit/fruit.h>

#include "plum/plum.hpp"

using Services = fruit::Component<plum::Application, plum::IWindow, plum::IRenderer,
                                  plum::IClipboard, plum::IFontCache>;

// What the program needs from the outside: a window, something that draws, fonts.
Services getServices() {
  return fruit::createComponent()
      .registerProvider([] {
        return plum::WindowConfig{.title = "My app", .width = 480, .height = 320};
      })
      .registerProvider([] {
        return plum::AssetConfig{.root = plum::programDirectory() / PLUM_APP_ASSETS_DIR};
      })
      .install(plum::getWindowComponent)
      .install(plum::getRendererComponent)
      .install(plum::getFontCacheComponent);
}

// What is in the window.
void buildScene(flecs::entity page) {
  plum::makeLabel(page, "Hello, window", 28.0F);
  plum::makeLabel(page, "Everything you see here is made in buildScene().");
}

int main() {
  fruit::Injector<plum::Application, plum::IWindow, plum::IRenderer,
                  plum::IClipboard, plum::IFontCache> services(getServices);
  plum::IWindow* window = services.get<plum::IWindow*>();
  plum::Application* app = services.get<plum::Application*>();

  // The world holds the UI, and the UiSystem brings it to life.
  flecs::world world;
  plum::UiSystem ui(world, services.get<plum::IClipboard*>());
  plum::IFontCache* fonts = services.get<plum::IFontCache*>();
  plum::registerFontAssets(world, *fonts, "fonts/Inter-Regular.ttf");

  // The root, and on it a page that fills the window.
  const flecs::entity root = world.entity().set<plum::Transform2D>({});
  const flecs::entity page =
      plum::spawn(root, plum::LayoutContainer{.padding = glm::vec4{24}, .gap = 12},
                  plum::surface(plum::ThemeColor::Window));
  buildScene(page);

  // The frame loop: runs until the window is closed.
  app->setOnDemand(true);
  app->run([&](plum::IRenderer& renderer) {
    ui.update(root, plum::uiInput(*window, app->seconds()), renderer);
    ui.draw(root, renderer);
    app->requestFrameIn(plum::UiSystem::nextFrameIn(world));
  });
}
// guide:end
// NOLINTEND(bugprone-exception-escape)
// clang-format on
