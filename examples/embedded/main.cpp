// SPDX-License-Identifier: MIT-0
// PLUM inside a program that has its own window, bgfx and frames (game.cpp): a UI over the 3D
// scene, and another one on the sides of a cube in it, which can be used there. Both work on
// the same States. The game calls bgfx::init, bgfx::reset and bgfx::frame; the engine only
// submits into the views it was given.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <optional>
#include <string>
#include <variant>

#include <flecs.h>
#include <fruit/fruit.h>
#include <GLFW/glfw3.h>

#include "game.hpp"
#include "plum/assets/font_cache.hpp"
#include "plum/assets/image_cache.hpp"  // AssetConfig
#include "plum/assets/program_directory.hpp"
#include "plum/core/state.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/ui_texture.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/render/embedded_renderer.hpp"

using namespace plum;

namespace {

constexpr glm::vec2 kScreen{220, 220};

// What the game and both UIs share.
struct Shared {
  State<float> speed{0.4F};  // radians a second
  State<bool> turning{true};
  State<std::string> name{"Cube"};
  State<int> presses{0};
};

void speedSlider(flecs::entity parent, const Shared& shared) {
  bind(spawn(parent, LayoutItem{SizeRule::grow(), SizeRule::fixed(6)}, Slider{.min = 0.0F, .max = 2.0F}),
       &Slider::value, shared.speed);
}

// The UI over the scene.
void buildOverlay(flecs::entity root, const Shared& shared) {
  const flecs::entity window = makeWindow(root, {.position = {24, 24}, .width = SizeRule::fixed(230), .title = "Over the game"});
  bind(spawn(window, Checkbox{.label = "Turning (Space)"}), &Checkbox::checked, shared.turning);
  makeLabel(window, "Speed", 13.0F, ThemeColor::TextDim);
  speedSlider(window, shared);
  makeLabel(window, "Name on the cube", 13.0F, ThemeColor::TextDim);
  spawn(window, TextField{.placeholder = "Cube"}).observe<TextChanged>([shared](flecs::entity self) {
    const std::string text = self.get<TextField>().text();
    shared.name.set(text.empty() ? "Cube" : text);
  });
}

// The UI on the cube: the root of a scene of its own.
flecs::entity buildScreen(const flecs::world& world, const Shared& shared) {
  // Twice as many pixels as the size says: it is seen turned, from near by.
  const flecs::entity screen = compose(
      world.entity(), UiTexture{.size = kScreen, .contentScale = 2.0F},
      LayoutContainer{.padding = glm::vec4{18}, .gap = 12, .align = LayoutAlign::Stretch, .justify = LayoutJustify::Center},
      BoxVisual{.color = {0.08F, 0.09F, 0.14F, 0.9F}});
  bindText(makeLabel(screen, "", 24.0F), [shared] { return shared.name.get(); });
  speedSlider(screen, shared);
  makeButton(screen, "Press me here").observe<Click>([shared](Click&) { shared.presses.set(shared.presses.get() + 1); });
  bindText(makeLabel(screen, "", 13.0F, ThemeColor::TextDim),
           [shared] { return "Pressed " + std::to_string(shared.presses.get()) + " times"; });
  return screen;
}

// The engine's services: a renderer that uses the game's bgfx, and fonts. No window, no
// Application.
fruit::Component<IRenderer, IEmbeddedRenderer, IFontCache> getRootComponent(EmbeddedRendererConfig* config) {
  return fruit::createComponent()
      .bindInstance(*config)
      .registerProvider([] { return AssetConfig{.root = programDirectory() / PLUM_APP_ASSETS_DIR}; })
      .install(getEmbeddedRendererComponent)
      .install(getFontCacheComponent);
}

}  // namespace

int main() try {
  game::Game game;  // first: bgfx runs before the renderer is made, and until after it is gone
  EmbeddedRendererConfig config{
      .views = {.first = game::kOverlayViews, .count = game::kOverlayViewCount},
      .textureViews = {.first = game::kTextureViews, .count = game::kTextureViewCount},
      .contentScale = game.contentScale(),
  };
  fruit::Injector<IRenderer, IEmbeddedRenderer, IFontCache> injector(getRootComponent, &config);
  IRenderer& renderer = *injector.get<IRenderer*>();
  const IEmbeddedRenderer& embedded = *injector.get<IEmbeddedRenderer*>();

  flecs::world world;
  UiSystem ui(world);
  registerFontAssets(world, *injector.get<IFontCache*>(), "fonts/Inter-Regular.ttf");
  const Shared shared;
  const flecs::entity root = world.entity("scene").set<Transform2D>({});
  buildOverlay(root, shared);
  const flecs::entity screen = buildScreen(world, shared);

  double last = glfwGetTime();
  while (game.poll()) {
    const double now = glfwGetTime();
    // A key is the game's unless the user types into the UI.
    for (const InputEvent& event : game.input().events()) {
      const auto* key = std::get_if<KeyEvent>(&event);
      if (key != nullptr && key->key == Key::Space && key->action == KeyAction::Press && !ui.wantsText()) {
        shared.turning.set(!shared.turning.get());
      }
    }
    if (shared.turning.get()) {
      game.turn(shared.speed.get() * static_cast<float>(std::min(now - last, 0.1)));
    }
    last = now;

    // The UI's frame: into its views, whenever the game likes within its own frame.
    const UiInput input = uiInput(game.input(), static_cast<float>(now));
    renderer.beginFrame({game.pixels().x, game.pixels().y}, game.contentScale());
    // The cube gets the pointer where no window of the overlay is before it.
    ui.sendInput(screen, ui.pointerOnMesh(screen, input.pointer, [&](glm::vec2 point) -> std::optional<glm::vec2> {
      const std::optional<glm::vec2> on = pickTopmost(root, point).is_valid() ? std::nullopt : game.cubeAt(point);
      return on ? std::optional{*on * kScreen} : std::nullopt;
    }));
    ui.update(root, input, renderer);
    ui.draw(root, renderer);
    renderer.endFrame();
    game.input().nextFrame();

    const std::optional<TextureSurface> drawn = ui.textureSurface(screen);
    game.drawScene({drawn ? embedded.textureHandle(drawn->image) : kNoHandle});
    bgfx::frame();
  }
} catch (const std::exception& error) {
  std::fprintf(stderr, "embedded: %s\n", error.what());
  return EXIT_FAILURE;
}
