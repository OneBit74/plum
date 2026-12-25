// SPDX-License-Identifier: MIT-0
// The tutorial's window, on the desktop and in a web page. What is in it: tutorial.cpp.
#include <cstdio>
#include <exception>

#include <flecs.h>
#include <fruit/fruit.h>

#include "plum/plum.hpp"

#include "tutorial.hpp"

namespace {

using Root = fruit::Component<plum::Application, plum::IWindow, plum::IWindowSystem, plum::IRenderer, plum::IClipboard, plum::IFontCache, plum::IImageCache, plum::IAccessibility,
                              plum::IUrlOpener, plum::IPageAddress, plum::SettingsStore>;

Root getServices() {
  return fruit::createComponent()
      .registerProvider([](plum::SettingsStore* settings) {
        return plum::restoredWindowConfig(*settings, "window/main",
                                          {.title = "Learn PLUM", .width = 1100, .height = 760, .applicationId = PLUM_APP_ID});
      })
      .registerProvider([] { return plum::AssetConfig{.root = plum::programDirectory() / PLUM_APP_ASSETS_DIR}; })
      .registerProvider([] { return plum::SettingsConfig{.saveBetweenRuns = true, .application = "PLUM tutorial"}; })
      .install(plum::getSettingsComponent)
      .install(plum::getWindowComponent)
      .install(plum::getRendererComponent)
      .install(plum::getFontCacheComponent)
      .install(plum::getImageCacheComponent)
      .install(plum::getAccessibilityComponent);
}

}  // namespace

int main() try {
  fruit::Injector<plum::Application, plum::IWindow, plum::IWindowSystem, plum::IRenderer, plum::IClipboard, plum::IFontCache, plum::IImageCache, plum::IAccessibility,
                  plum::IUrlOpener, plum::IPageAddress, plum::SettingsStore>
      services(getServices);
  auto* window = services.get<plum::IWindow*>();
  auto* app = services.get<plum::Application*>();
  auto* settings = services.get<plum::SettingsStore*>();

  flecs::world world;  // after the services, so it goes first
  plum::UiSystem ui(world, services.get<plum::IClipboard*>());
  plum::registerFontAssets(world, *services.get<plum::IFontCache*>(), "fonts/Inter-Regular.ttf");
  plum::registerImageAssets(world, *services.get<plum::IImageCache*>());
  ui.setAccessibility(services.get<plum::IAccessibility*>());
  ui.setUrlOpener(services.get<plum::IUrlOpener*>());
  ui.setSettings(settings, "window/main");
#if !defined(NDEBUG) && !defined(__EMSCRIPTEN__)
  // Lesson 19 is about the Inspector: F12 opens it here, too. Not in the page, which would load longer.
  auto* windows = services.get<plum::IWindowSystem*>();
  ui.setWindowSystem(windows, window);
  app->setWindowSystem(windows);
  plum::setUiWakeup(world, [window] { window->wake(); });
  plum::dev::install(ui, {.clipboard = services.get<plum::IClipboard*>()});
#endif

  const flecs::entity root = world.entity("scene").set<plum::Transform2D>({});
  const tutorial::Tutorial tutorial{root,
                                    {.clipboard = services.get<plum::IClipboard*>(),
                                     .settings = settings,
                                     .address = services.get<plum::IPageAddress*>()}};

  app->setOnDemand(true);  // draw only when something changes
  app->run([&](plum::IRenderer& renderer) {
    tutorial.setWindowSize(renderer.viewportSize());
    ui.update(root, plum::uiInput(*window, app->seconds()), renderer);
    ui.draw(root, renderer);
    app->requestFrameIn(plum::UiSystem::nextFrameIn(world));
  });
} catch (const std::exception& error) {
  std::fprintf(stderr, "tutorial: %s\n", error.what());
  return 1;
}
