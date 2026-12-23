// SPDX-License-Identifier: MIT-0
// A plum, drawn from boxes and paths only (no images): the fruit is a closed outline of
// cubic Beziers, shaded by translucent copies of it shrunk towards the light; a soft shadow
// under it and the shine on it are blurred boxes (ShadowVisual); the crease, stem and leaf
// veins are strokes that taper with width stops. Nothing moves, so after the first frames
// the app sleeps (on-demand frames).
#include <array>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <initializer_list>
#include <span>

#include <flecs.h>
#include <fruit/fruit.h>

#include "plum/app/application.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/render/path.hpp"
#include "plum/render/renderer_component.hpp"
#include "plum/render/stroke.hpp"

using namespace plum;

namespace {

constexpr glm::vec2 kCanvas{320, 360};
constexpr glm::vec2 kPlumCenter{160, 200};  // the fruit's origin in the canvas
constexpr glm::vec2 kLight{-38, -46};       // where the light hits the fruit (shading focus)

constexpr glm::vec4 kSkinDark{0.24F, 0.07F, 0.28F, 1};
constexpr glm::vec4 kSkinLight{0.62F, 0.30F, 0.66F, 1};
constexpr glm::vec4 kStem{0.36F, 0.24F, 0.14F, 1};
constexpr glm::vec4 kLeafDark{0.20F, 0.42F, 0.17F, 1};
constexpr glm::vec4 kLeafLight{0.42F, 0.66F, 0.28F, 1};

// ---- The outline ---------------------------------------------------------------------

// The fruit's outline around its origin as cubic Bezier pieces (start, control, control,
// end; each starts where the one before ends): a slightly lopsided oval with a dip at the
// top where the stem sits.
constexpr glm::vec2 kTop{0, -96};
constexpr std::array<std::array<glm::vec2, 3>, 4> kOutline{{
    {{{34, -124}, {114, -112}, {112, -8}}},   // right shoulder
    {{{110, 72}, {62, 120}, {0, 120}}},       // right side down to the bottom
    {{{-64, 120}, {-110, 66}, {-108, -12}}},  // left side up
    {{{-106, -108}, {-34, -124}, kTop}},      // left shoulder back to the dip
}};

// The outline shrunk by `scale` towards `focus` (1: the outline itself), its dip raised
// by `fill` pixels (the shading's inner layers are rounder).
Path outline(float scale = 1, glm::vec2 focus = {0, 0}, float fill = 0) {
  const auto at = [&](glm::vec2 p) { return focus + (p - focus) * scale; };
  const glm::vec2 lift{0, -fill};
  Path path;
  path.moveTo(at(kTop + lift));
  for (std::size_t i = 0; i < kOutline.size(); ++i) {
    const auto& piece = kOutline[i];
    const bool first = i == 0;
    const bool last = i + 1 == kOutline.size();
    path.cubicTo(at(piece[0] + (first ? lift : glm::vec2{0})), at(piece[1]),
                 at(piece[2] + (last ? lift : glm::vec2{0})));
  }
  return path.close();
}

// ---- The picture ---------------------------------------------------------------------

// Hands out increasing DrawOrder z values, so the parts draw in the order they are made:
// at equal z the renderer groups by material (boxes, strokes, fills), which would put
// every box under every fill.
struct Painter {
  flecs::entity parent;
  float z = 0;
  DrawOrder next() { return {.z = z += 0.01F}; }
};

// A soft blurred ellipse: a transparent circle box whose ShadowVisual is all that shows,
// squashed into an ellipse by the transform's scale.
void glow(Painter& painter, glm::vec2 at, glm::vec2 size, float rotation, float blur, glm::vec4 color) {
  spawn(painter.parent,
        painter.next(),
        Transform2D{.position = at, .rotation = rotation, .scale = size / size.x},
        BoxVisual{.size = glm::vec2{size.x}, .color = glm::vec4{0}, .cornerRadii = CornerRadii{size.x / 2}},
        ShadowVisual{.offset = {0, 0}, .blur = blur, .color = color});
}

// A path drawn in the fruit's coordinates.
void path(Painter& painter, PathVisual visual) {
  spawn(painter.parent, painter.next(), Transform2D{}, std::move(visual));
}

// A stroke that narrows from `from` to `to` pixels along its length, with round ends.
Stroke tapered(glm::vec4 color, float from, float to) {
  return Stroke{.color = color, .cap = LineCap::Round, .widths = {{0, from}, {1, to}}};
}

void buildPlum(flecs::entity parent) {
  // Everything is placed by hand around the fruit's origin, in a layer layout leaves alone.
  Painter fruit{spawn(parent, floatingAt(kPlumCenter))};

  // The shadow on the table under it.
  glow(fruit, {6, 128}, {170, 26}, 0, 18, {0, 0, 0, 0.45F});

  // The skin: the dark outline, then translucent copies shrunk towards the light, each a
  // little lighter, which build up a smooth-ish gradient from the rim to the lit side.
  path(fruit, {.path = outline(), .fill = kSkinDark});
  constexpr int kSteps = 18;
  for (int i = 1; i <= kSteps; ++i) {
    const float t = static_cast<float>(i) / kSteps;
    glm::vec4 color = glm::mix(kSkinDark, kSkinLight, t);
    color.a = 0.22F;
    path(fruit, {.path = outline(1 - 0.78F * t, kLight, 24 * t), .fill = color});
  }

  // The bloom (the dusty, pale wax on a plum) and the shine where the light hits.
  glow(fruit, {-22, -4}, {90, 130}, -0.35F, 28, {0.85F, 0.80F, 1, 0.16F});
  glow(fruit, {-56, -52}, {34, 16}, -0.7F, 10, {1, 1, 1, 0.55F});
  glow(fruit, {-62, -46}, {8, 4}, -0.7F, 3, {1, 1, 1, 0.8F});

  // The crease from the stem down the fruit, fading out at the bottom.
  Path crease;
  crease.moveTo({2, -90}).cubicTo({34, -48}, {40, 40}, {8, 112});
  Stroke creaseStroke = tapered({0.16F, 0.04F, 0.2F, 1}, 5, 0.5F);
  creaseStroke.colors = {{0, {0.16F, 0.04F, 0.2F, 0.75F}}, {1, {0.16F, 0.04F, 0.2F, 0}}};
  path(fruit, {.path = crease, .stroke = creaseStroke});
  // A lit edge beside it, so the crease reads as a fold.
  Path creaseLight;
  creaseLight.moveTo({-5, -84}).cubicTo({24, -46}, {29, 30}, {2, 96});
  Stroke lightStroke = tapered({}, 3, 0.5F);
  lightStroke.colors = {{0, {0.86F, 0.62F, 0.9F, 0.45F}}, {1, {0.86F, 0.62F, 0.9F, 0}}};
  path(fruit, {.path = creaseLight, .stroke = lightStroke});

  // The leaf: two halves (shade and light) meeting at the midrib, then the midrib and veins.
  constexpr glm::vec2 kBase{10, -126};
  constexpr glm::vec2 kTip{124, -150};
  Path leaf;
  leaf.moveTo(kBase).cubicTo({38, -178}, {92, -184}, kTip).cubicTo({96, -116}, {40, -110}, kBase).close();
  path(fruit, {.path = leaf, .fill = kLeafDark});
  Path leafLight;
  leafLight.moveTo(kBase).cubicTo({38, -178}, {92, -184}, kTip).quadTo({64, -142}, kBase).close();
  path(fruit, {.path = leafLight, .fill = kLeafLight});
  Path midrib;
  midrib.moveTo(kBase).quadTo({64, -142}, kTip);
  path(fruit, {.path = midrib, .stroke = tapered({0.80F, 0.88F, 0.55F, 0.9F}, 2.5F, 0.4F)});
  // Veins from the midrib towards the edges, alternating sides.
  for (const auto& [from, to] : std::initializer_list<std::pair<glm::vec2, glm::vec2>>{
           {{36, -136}, {44, -158}}, {{56, -141}, {68, -165}}, {{78, -145}, {94, -166}},
           {{44, -138}, {54, -124}}, {{66, -143}, {80, -130}}, {{88, -147}, {104, -138}}}) {
    Path vein;
    vein.moveTo(from).quadTo((from + to) / 2.0F + glm::vec2{6, 0}, to);
    path(fruit, {.path = vein, .stroke = tapered({0.80F, 0.88F, 0.55F, 0.55F}, 1.4F, 0.3F)});
  }

  // The stem, last, over the leaf's base: brown, bent, thinning towards its cut end, with
  // a lighter cut face.
  Path stem;
  stem.moveTo({0, -88}).cubicTo({-2, -112}, {2, -134}, {16, -150});
  path(fruit, {.path = stem, .stroke = tapered(kStem, 8, 5)});
  Path stemLight;
  stemLight.moveTo({-2, -98}).cubicTo({-3, -116}, {0, -132}, {12, -146});
  path(fruit, {.path = stemLight, .stroke = tapered({0.58F, 0.44F, 0.28F, 1}, 2, 1.2F)});
  spawn(fruit.parent,
        fruit.next(),
        Transform2D{.position = {16, -150}, .rotation = 0.75F},
        BoxVisual{.size = {6, 3}, .color = {0.70F, 0.58F, 0.40F, 1}, .cornerRadii = CornerRadii{1.5F}});
}

// ---- The application -----------------------------------------------------------------

// The services: a window and its renderer (no text, so no fonts).
fruit::Component<Application, IWindow, IRenderer, IClipboard> getRootComponent() {
  return fruit::createComponent()
      .registerProvider([] {
        const glm::ivec2 size = glm::ivec2{kCanvas} + 40;
        return WindowConfig{.title = "Plum", .width = size.x, .height = size.y, .applicationId = PLUM_APP_ID};
      })
      .install(getWindowComponent)
      .install(getRendererComponent);
}

}  // namespace

int main() try {
  fruit::Injector<Application, IWindow, IRenderer, IClipboard> injector(getRootComponent);
  IWindow* window = injector.get<IWindow*>();

  flecs::world world;  // after the injector, so it is destroyed first
  UiSystem ui(world, injector.get<IClipboard*>());

  const flecs::entity root = world.entity("scene").set<Transform2D>({});
  // A panel that fills the window and keeps the picture in its middle.
  const flecs::entity panel = spawn(root,
                                    LayoutContainer{.align = LayoutAlign::Center, .justify = LayoutJustify::Center},
                                    surface(ThemeColor::Window));
  const flecs::entity canvas = spawn(panel, LayoutItem{SizeRule::fixed(kCanvas.x), SizeRule::fixed(kCanvas.y)});
  buildPlum(canvas);

  Application* app = injector.get<Application*>();
  app->setOnDemand(true);  // a still picture: draw on input and resizes only
  app->run([&](IRenderer& renderer) {
    ui.update(root, uiInput(*window, static_cast<float>(app->seconds())), renderer);
    ui.draw(root, renderer);
    app->requestFrameIn(UiSystem::nextFrameIn(world));
  });
} catch (const std::exception& error) {
  std::fprintf(stderr, "plum: %s\n", error.what());
  return EXIT_FAILURE;
}
