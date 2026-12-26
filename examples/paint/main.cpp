// SPDX-License-Identifier: MIT-0
// A minimal paint program: a white canvas to draw on by dragging, a palette, a slider for
// the brush size and a button that clears the canvas. The picture is plain ECS: each brush
// stroke is an entity with a PathVisual (a round-capped line through the pointer's
// positions) below the canvas, which clips it. White paints over, so it is the eraser.
#include <array>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <vector>

#include <flecs.h>
#include <fruit/fruit.h>

#include "plum/app/application.hpp"
#include "plum/assets/font_cache.hpp"
#include "plum/assets/image_cache.hpp"  // AssetConfig
#include "plum/assets/program_directory.hpp"
#include "plum/core/state.hpp"
#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/render/renderer_component.hpp"

using namespace plum;

namespace {

struct PaletteColor {
  const char* name;
  glm::vec4 color;
};

const std::array<PaletteColor, 10> kPalette{{
    {"Black", {0.0F, 0.0F, 0.0F, 1.0F}},
    {"Gray", {0.5F, 0.5F, 0.5F, 1.0F}},
    {"White (eraser)", {1.0F, 1.0F, 1.0F, 1.0F}},
    {"Brown", {0.55F, 0.33F, 0.16F, 1.0F}},
    {"Red", {0.9F, 0.15F, 0.15F, 1.0F}},
    {"Orange", {1.0F, 0.55F, 0.1F, 1.0F}},
    {"Yellow", {1.0F, 0.88F, 0.15F, 1.0F}},
    {"Green", {0.15F, 0.65F, 0.25F, 1.0F}},
    {"Blue", {0.15F, 0.4F, 0.9F, 1.0F}},
    {"Purple", {0.55F, 0.25F, 0.75F, 1.0F}},
}};

constexpr float kMinBrush = 1;
constexpr float kMaxBrush = 40;

struct Paint {
  State<glm::vec4> color{kPalette[0].color};
  State<float> size{6};  // the brush's diameter

  flecs::entity canvas;
  // The strokes on the canvas, by id: entities made in an event handler must not be kept.
  std::vector<flecs::entity_t> strokes;
  bool painting{false};           // the last stroke goes on until the button is released
  std::vector<glm::vec2> points;  // where the pointer was during it
};

// ---- The canvas ----------------------------------------------------------------------

// A smooth line along the pointer's positions. A single point gives a dot (a line too short to
// see, with round ends).
Path strokePath(const std::vector<glm::vec2>& points) {
  Path path;
  if (points.size() == 1) {
    return path.moveTo(points.front()).lineTo(points.front() + glm::vec2{0.1F, 0});
  }
  return path.bspline(points, 2);
}

// The canvas emits PointerHeld at the press, every frame while the button is down and at
// the release.
void paint(Paint& state, const PointerHeld& held) {
  if (!state.painting) {  // the press: a new stroke, on top of the earlier ones
    state.strokes.push_back(spawn(state.canvas, Transform2D{}).id());
    state.points.clear();
    state.painting = true;
  }
  // Moves under a pixel would only make the line jittery.
  if (state.points.empty() || glm::distance(state.points.back(), held.local) >= 1) {
    state.points.push_back(held.local);
    state.canvas.world().entity(state.strokes.back()).set<PathVisual>({.path = strokePath(state.points), .stroke = Stroke{.width = state.size.get(), .color = state.color.get(), .cap = LineCap::Round, .join = LineJoin::Round}});
  }
  if (held.released) {
    state.painting = false;
  }
}

void buildCanvas(flecs::entity parent, Paint& state) {
  state.canvas = spawn(parent,
                       LayoutItem{.width = SizeRule::grow(), .height = SizeRule::grow()},
                       BoxVisual{.color = kPalette[2].color},
                       Themed{.radius = ThemeRadius::Control},
                       ClipsChildren{},
                       Interactive{}, TracksPointer{});
  state.canvas.observe<PointerHeld>([&state](PointerHeld& held) { paint(state, held); });
}

// ---- The tools -----------------------------------------------------------------------

void buildTools(flecs::entity parent, Paint& state) {
  const flecs::entity bar = spawn(
      parent,
      LayoutContainer{.direction = LayoutDirection::Row, .gap = 12, .align = LayoutAlign::Center, .wrap = true});

  // The palette: each color in a ring, which shows the chosen one.
  const flecs::entity palette = spawn(bar, LayoutContainer{.direction = LayoutDirection::Row});
  for (const auto& [name, color] : kPalette) {
    const flecs::entity ring = spawn(palette,
                                     LayoutContainer{.padding = glm::vec4{4}},
                                     BoxVisual{.color = glm::vec4{0}},
                                     Themed{.border = ThemeColor::Accent, .radius = ThemeRadius::Control});
    bindWith<BorderVisual>(ring, [chosen = state.color, color](BorderVisual& border) {
      border.width = chosen.get() == color ? 2.0F : 0.0F;
    });
    const flecs::entity swatch = spawn(ring,
                                       LayoutItem{.width = SizeRule::fixed(22), .height = SizeRule::fixed(22)},
                                       BoxVisual{},
                                       InteractiveColors::fromBase(color),
                                       Themed{.radius = ThemeRadius::Control},
                                       Interactive{}, Focusable{},
                                       Tooltip{.text = name},
                                       Accessible{.role = AccessRole::Button, .name = name});
    swatch.observe<Click>([chosen = state.color, color](Click&) { chosen.set(color); });
  }

  // The brush size, with a dot of that size on a patch of canvas.
  const flecs::entity slider = spawn(bar,
                                     Slider{.min = kMinBrush, .max = kMaxBrush, .step = 1},
                                     LayoutItem{.width = SizeRule::fixed(120), .height = SizeRule::fixed(6)},
                                     Accessible{.name = "Brush size"});
  bind(slider, &Slider::value, state.size);
  const flecs::entity sizeLabel = makeLabel(bar, "", 0, ThemeColor::TextDim);
  sizeLabel.set<LayoutItem>({.width = SizeRule::fixed(42)});  // the same for every number
  bindText(sizeLabel, [size = state.size] { return std::to_string(static_cast<int>(size.get())) + " px"; });
  constexpr float kPatch = kMaxBrush + 4;
  const flecs::entity patch = spawn(bar,
                                    LayoutItem{.width = SizeRule::fixed(kPatch), .height = SizeRule::fixed(kPatch)},
                                    BoxVisual{.color = kPalette[2].color},
                                    Themed{.radius = ThemeRadius::Control});
  const flecs::entity preview = spawn(patch, floatingAt(glm::vec2{kPatch / 2}));
  bindWith<BoxVisual>(preview, [size = state.size, color = state.color](BoxVisual& dot) {
    dot = {.size = glm::vec2{size.get()}, .color = color.get(), .cornerRadii = CornerRadii{size.get() / 2}};
  });

  const flecs::entity clear = makeButton(bar, "Clear");
  clear.set<LayoutItem>({.pushToEnd = true});
  clear.observe<Click>([&state](Click&) {
    for (const flecs::entity_t stroke : state.strokes) {
      state.canvas.world().entity(stroke).destruct();
    }
    state.strokes.clear();
    state.painting = false;  // cleared by keyboard while painting: go on with a new stroke
  });
}

// ---- The application -----------------------------------------------------------------

// The services: a window, its renderer and fonts.
fruit::Component<Application, IWindow, IRenderer, IClipboard, IFontCache> getRootComponent() {
  return fruit::createComponent()
      .registerProvider([] {
        return WindowConfig{.title = "Paint", .width = 720, .height = 520, .applicationId = PLUM_APP_ID};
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

  Paint state;
  flecs::world world;  // after the injector, so it is destroyed first
  UiSystem ui(world, injector.get<IClipboard*>());
  registerFontAssets(world, *injector.get<IFontCache*>(), "fonts/Inter-Regular.ttf");

  const flecs::entity root = world.entity("scene").set<Transform2D>({});
  // A column that fills the window: the tools on top, the canvas below.
  const flecs::entity panel = spawn(root,
                                    LayoutContainer{.padding = glm::vec4{12}, .gap = 12, .align = LayoutAlign::Stretch},
                                    surface(ThemeColor::Window));
  buildTools(panel, state);
  buildCanvas(panel, state);

  Application* app = injector.get<Application*>();
  app->setOnDemand(true);  // draw only when something changes
  app->run([&](IRenderer& renderer) {
    ui.update(root, uiInput(*window, app->seconds()), renderer);
    ui.draw(root, renderer);
    app->requestFrameIn(UiSystem::nextFrameIn(world));
  });
} catch (const std::exception& error) {
  std::fprintf(stderr, "paint: %s\n", error.what());
  return EXIT_FAILURE;
}
