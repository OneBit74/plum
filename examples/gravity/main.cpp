// SPDX-License-Identifier: MIT-0
// Windows with gravity: they fall, stack, tip over their center of mass and swing from the pointer
// that holds them. This is the program around it; see gravity.hpp.
#include <cstdio>
#include <cstdlib>
#include <exception>

#include <flecs.h>
#include <fruit/fruit.h>

#include "plum/app/application.hpp"
#include "plum/assets/font_cache.hpp"
#include "plum/assets/image_cache.hpp"  // AssetConfig
#include "plum/assets/program_directory.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/render/renderer_component.hpp"

#include "dial.hpp"
#include "gravity.hpp"

using namespace plum;

namespace {

// The services: a window, its renderer and fonts.
fruit::Component<Application, IWindow, IRenderer, IClipboard, IFontCache> getRootComponent() {
  return fruit::createComponent()
      .registerProvider([] {
        return WindowConfig{.title = "Gravity", .width = 720, .height = 560, .applicationId = PLUM_APP_ID};
      })
      .registerProvider([] { return AssetConfig{.root = programDirectory() / PLUM_APP_ASSETS_DIR}; })
      .install(getWindowComponent)
      .install(getRendererComponent)
      .install(getFontCacheComponent);
}

}  // namespace

int main() try {
  fruit::Injector<Application, IWindow, IRenderer, IClipboard, IFontCache> injector(getRootComponent);
  IWindow* window = injector.get<IWindow*>();

  flecs::world world;  // after the injector, so it is destroyed first
  UiSystem ui(world, injector.get<IClipboard*>());
  registerFontAssets(world, *injector.get<IFontCache*>(), "fonts/Inter-Regular.ttf");
  gravity::registerDials(world);
  gravity::registerPhysics(world);

  const flecs::entity root = world.entity("scene").set<Transform2D>({});
  spawn(root, LayoutContainer{}, surface(ThemeColor::Field));  // the background: it fills the window
  gravity::buildWindows(root);

  Application* app = injector.get<Application*>();
  app->setOnDemand(true);  // draw only while something moves
  app->run([&](IRenderer& renderer) {
    gravity::simulate(world, renderer.viewportSize(), app->seconds());
    ui.update(root, uiInput(*window, app->seconds()), renderer);
    ui.draw(root, renderer);
    app->requestFrameIn(UiSystem::nextFrameIn(world));
  });
} catch (const std::exception& error) {
  std::fprintf(stderr, "gravity: %s\n", error.what());
  return EXIT_FAILURE;
}
