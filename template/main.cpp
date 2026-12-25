// A minimal PLUM application: one window with a title, a counter and a button.
// Start here: replace the scene in main() with your own. The counter's look is a template
// file, templates/counter.plum; what it does is the behavior "counter" below.
#include <cstdio>
#include <string>

#include <flecs.h>
#include <fruit/fruit.h>

#include "plum/plum.hpp"  // all of PLUM; single headers (plum/ecs/widgets.hpp ...) compile faster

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

  ui.setWindowSystem(windows, window);  // more windows, such as the Inspector's
  plum::setUiWakeup(world, [window] { window->wake(); });  // work for the UI while the loop sleeps
#ifndef NDEBUG  // tools for you, not for those who get the program: only in debug builds
  plum::dev::watchAssets(world);  // a saved image or font shows at once
  // F12 opens the Inspector (needs a PLUM with dev tools: the dev shell's and the SDKs' are).
  plum::dev::install(ui, {.clipboard = injector.get<plum::IClipboard*>()});
#endif

  // ---- Templates ---------------------------------------------------------------------
  plum::behavior<CounterParts>(world, "counter", addCounter);
  for (const plum::TemplateProblem& problem : plum::defineTemplates(world, my_app_templates())) {
    std::fprintf(stderr, "%s: %s\n", problem.file.c_str(), problem.message.c_str());
  }
#ifndef NDEBUG
  plum::dev::watchTemplates(world, my_app_templates());  // a saved file changes the running program
#endif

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
    ui.update(root, plum::uiInput(*window, app->seconds()), renderer);
    ui.draw(root, renderer);
    app->requestFrameIn(plum::UiSystem::nextFrameIn(world));
  });
}
