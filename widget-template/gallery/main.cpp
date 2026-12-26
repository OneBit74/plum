// Shows the library's widgets in a window, to look at and try while working on them.
#include <cstdio>
#include <string>

#include <flecs.h>
#include <fruit/fruit.h>

#include "my_widgets/rating.hpp"
#include "plum/plum.hpp"

namespace {

using Services = fruit::Component<plum::Application, plum::IWindow, plum::IWindowSystem, plum::IRenderer,
                                  plum::IClipboard, plum::IFontCache, plum::IImageCache>;
Services getRootComponent() {
  return fruit::createComponent()
      .registerProvider([] {
        return plum::WindowConfig{.title = "My widgets", .width = 480, .height = 320, .applicationId = PLUM_APP_ID};
      })
      .registerProvider([] { return plum::AssetConfig{.root = plum::programDirectory() / PLUM_APP_ASSETS_DIR}; })
      .install(plum::getWindowComponent)
      .install(plum::getRendererComponent)
      .install(plum::getFontCacheComponent)
      .install(plum::getImageCacheComponent);
}

}  // namespace

int main() {
  fruit::Injector<plum::Application, plum::IWindow, plum::IWindowSystem, plum::IRenderer, plum::IClipboard,
                  plum::IFontCache, plum::IImageCache>
      injector(getRootComponent);
  plum::IWindow* window = injector.get<plum::IWindow*>();
  auto* windows = injector.get<plum::IWindowSystem*>();

  flecs::world world;  // declared after the injector, so it is destroyed first
  plum::UiSystem ui(world, injector.get<plum::IClipboard*>());
  plum::registerFontAssets(world, *injector.get<plum::IFontCache*>(), "fonts/Inter-Regular.ttf");
  plum::registerImageAssets(world, *injector.get<plum::IImageCache*>());
  plum::dev::watchAssets(world);  // builds with dev tools: a saved image shows at once
  ui.setWindowSystem(windows, window);
  plum::setUiWakeup(world, [window] { window->wake(); });
  plum::dev::install(ui, {.clipboard = injector.get<plum::IClipboard*>()});  // F12: the Inspector

  for (const plum::TemplateProblem& problem : my_widgets::install(world)) {
    std::fprintf(stderr, "%s: %s\n", problem.file.c_str(), problem.message.c_str());
  }

  plum::dev::watchTemplates(world, my_widgets::templates());  // and a saved template file

  const flecs::entity root = world.entity("scene").set<plum::Transform2D>({});
  const flecs::entity panel =
      plum::spawn(root, plum::LayoutContainer{.padding = glm::vec4{24}, .gap = 16},
                  plum::surface(plum::ThemeColor::Window));
  plum::makeLabel(panel, "Rating", 22.0F);
  const plum::State<int> stars{3};
  const flecs::entity rating = my_widgets::makeRating(panel);
  plum::bind(rating, &my_widgets::Rating::value, stars);
  plum::bindText(plum::makeLabel(panel, ""), [stars] { return std::to_string(stars.get()) + " of 5"; });
  // Widgets have to look right in every theme.
  const plum::State<bool> light{false};
  plum::bind(plum::spawn(panel, plum::ToggleSwitch{.label = "Light theme"}), &plum::ToggleSwitch::on, light);
  plum::effect(panel, [light](flecs::entity e) { plum::useTheme(e.world(), light.get() ? "Light" : "Dark"); });

  plum::Application* app = injector.get<plum::Application*>();
  app->setWindowSystem(windows);
  app->setOnDemand(true);  // draw only when something changes
  app->run([&](plum::IRenderer& renderer) {
    ui.update(root, plum::uiInput(*window, app->seconds()), renderer);
    ui.draw(root, renderer);
    app->requestFrameIn(plum::UiSystem::nextFrameIn(world));
  });
}
