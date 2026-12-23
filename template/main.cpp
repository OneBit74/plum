// A minimal PLUM application: one window with a title, a counter and a button.
// Start here: replace the scene in main() with your own. The counter's look is a template
// file, templates/counter.plum; what it does is the behavior "counter" below.
#include <cstdio>
#include <string>

#include <flecs.h>
#include <fruit/fruit.h>

#include "plum/app/application.hpp"
#include "plum/assets/font_cache.hpp"
#include "plum/assets/image_cache.hpp"  // AssetConfig
#include "plum/assets/program_directory.hpp"
#include "plum/core/state.hpp"
#include "plum/dev/asset_files.hpp"
#include "plum/dev/dev_mode.hpp"
#include "plum/dev/template_files.hpp"
#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/template_folder.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/ui_thread.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/render/renderer_component.hpp"

#include "my_app_templates.hpp"  // made by plum_add_templates (CMakeLists.txt)

namespace {

// The services the app uses: a window, its renderer and fonts. Fruit builds them; the
// scene itself (everything on screen) lives in the ECS world.
using Services = fruit::Component<plum::Application, plum::IWindow, plum::IWindowSystem, plum::IRenderer,
                                  plum::IClipboard, plum::IFontCache>;
Services getRootComponent() {
  return fruit::createComponent()
      .registerProvider([] {
        return plum::WindowConfig{.title = "My app", .width = 480, .height = 320, .applicationId = PLUM_APP_ID};
      })
      .registerProvider([] { return plum::AssetConfig{.root = plum::programDirectory() / PLUM_APP_ASSETS_DIR}; })
      .install(plum::getWindowComponent)
      .install(plum::getRendererComponent)
      .install(plum::getFontCacheComponent);
}

// The parts of the template the counter's code uses, by name.
struct CounterParts {
  plum::PartRef label{"label"};
  plum::PartRef button{"button"};
};

// What a counter does. It runs once for every instance of a template that names it.
void addCounter(flecs::entity /*counter*/, const CounterParts& parts) {
  const plum::State<int> count{0};
  plum::bindText(parts.label, [count] { return "Clicked " + std::to_string(count.get()) + " times"; });
  parts.button->observe<plum::Click>([count](plum::Click&) { count.set(count.peek() + 1); });
}

}  // namespace

int main() {
  fruit::Injector<plum::Application, plum::IWindow, plum::IWindowSystem, plum::IRenderer, plum::IClipboard,
                  plum::IFontCache>
      injector(getRootComponent);
  plum::IWindow* window = injector.get<plum::IWindow*>();
  auto* windows = injector.get<plum::IWindowSystem*>();

  flecs::world world;  // declared after the injector, so it is destroyed first
  plum::UiSystem ui(world, injector.get<plum::IClipboard*>());
  // Text without its own font uses this one.
  plum::registerFontAssets(world, *injector.get<plum::IFontCache*>(), "fonts/Inter-Regular.ttf");
  plum::dev::watchAssets(world);  // builds with dev tools: a saved image or font shows at once

  ui.setWindowSystem(windows, window);  // more windows, such as the Inspector's
  plum::setUiWakeup(world, [window] { window->wake(); });  // work for the UI while the loop sleeps
  // F12 opens the Inspector. Only in builds against PLUM with dev tools (the dev shell's);
  // in the packaged program this, watchAssets() and watchTemplates() do nothing.
  plum::dev::install(ui, {.clipboard = injector.get<plum::IClipboard*>()});

  // ---- Templates ---------------------------------------------------------------------
  plum::behavior<CounterParts>(world, "counter", addCounter);
  for (const plum::TemplateProblem& problem : plum::defineTemplates(world, my_app_templates())) {
    std::fprintf(stderr, "%s: %s\n", problem.file.c_str(), problem.message.c_str());
  }
  plum::dev::watchTemplates(world, my_app_templates());  // a saved file changes the running program

  // ---- The scene ---------------------------------------------------------------------
  const flecs::entity root = world.entity("scene").set<plum::Transform2D>({});
  // A column filling the window, in the theme's window color.
  const flecs::entity panel =
      plum::spawn(root, plum::LayoutContainer{.padding = glm::vec4{24}, .gap = 16},
                  plum::surface(plum::ThemeColor::Window));
  plum::makeLabel(panel, "Hello, PLUM", 28.0F);
  plum::instantiate(panel, plum::findTemplate(world, "Counter"));

  // ---- The frame loop ----------------------------------------------------------------
  plum::Application* app = injector.get<plum::Application*>();
  app->setWindowSystem(windows);  // input in any window wakes the loop
  app->setOnDemand(true);  // draw only when something changes
  app->run([&](plum::IRenderer& renderer) {
    ui.update(root, plum::uiInput(*window, static_cast<float>(app->seconds())), renderer);
    ui.draw(root, renderer);
    app->requestFrameIn(plum::UiSystem::nextFrameIn(world));
  });
}
