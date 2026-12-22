// A minimal PLUM application: one window with a title, a counter and a button.
// Start here: replace the scene in main() with your own.
#include <memory>
#include <string>

#include <flecs.h>
#include <fruit/fruit.h>

#include "plum/app/application.hpp"
#include "plum/assets/font_cache.hpp"
#include "plum/assets/image_cache.hpp"  // AssetConfig
#include "plum/assets/program_directory.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/render/renderer_component.hpp"

namespace {

// The services the app uses: a window, its renderer and fonts. Fruit builds them; the
// scene itself (everything on screen) lives in the ECS world.
fruit::Component<plum::Application, plum::IWindow, plum::IRenderer, plum::IClipboard, plum::IFontCache>
getRootComponent() {
  return fruit::createComponent()
      .registerProvider([] { return plum::WindowConfig{.title = "My app", .width = 480, .height = 320}; })
      .registerProvider([] { return plum::AssetConfig{.root = plum::programDirectory() / MY_APP_ASSETS_DIR}; })
      .install(plum::getWindowComponent)
      .install(plum::getRendererComponent)
      .install(plum::getFontCacheComponent);
}

}  // namespace

int main() {
  fruit::Injector<plum::Application, plum::IWindow, plum::IRenderer, plum::IClipboard, plum::IFontCache>
      injector(getRootComponent);
  plum::IWindow* window = injector.get<plum::IWindow*>();

  flecs::world world;  // declared after the injector, so it is destroyed first
  plum::UiSystem ui(world, injector.get<plum::IClipboard*>());
  // Text without its own font uses this one.
  plum::registerFontAssets(world, *injector.get<plum::IFontCache*>(), "fonts/Inter-Regular.ttf");

  // ---- The scene ---------------------------------------------------------------------
  const flecs::entity root = world.entity("scene").set<plum::Transform2D>({});
  // A column filling the window, in the theme's window color.
  const flecs::entity panel =
      plum::spawn(root, plum::LayoutContainer{.padding = glm::vec4{24}, .gap = 16},
                  plum::surface(plum::ThemeColor::Window));
  plum::makeLabel(panel, "Hello, PLUM", 28.0F);
  const flecs::entity counter = plum::makeLabel(panel, "Clicked 0 times", 16.0F, plum::ThemeColor::TextDim);
  const flecs::entity button = plum::makeButton(panel, "Click me", {.textSize = 16.0F});
  // Observers are called as const: state that changes lives outside the lambda.
  const auto count = std::make_shared<int>(0);
  button.observe<plum::Click>([counter, count](plum::Click&) {
    counter.ensure<plum::TextVisual>().text = "Clicked " + std::to_string(++*count) + " times";
  });

  // ---- The frame loop ----------------------------------------------------------------
  plum::Application* app = injector.get<plum::Application*>();
  app->setOnDemand(true);  // draw only when something changes
  app->run([&](plum::IRenderer& renderer) {
    ui.update(root, plum::uiInput(*window, static_cast<float>(app->seconds())), renderer);
    ui.draw(root, renderer);
    app->requestFrameIn(plum::UiSystem::nextFrameIn(world));
  });
}
