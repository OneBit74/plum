// SPDX-License-Identifier: MIT-0
#include "logo.hpp"

#include <utility>

#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/render/path.hpp"
#include "plum/render/stroke.hpp"

namespace tutorial {
namespace {

using namespace plum;

constexpr float kDrawing = 256.0F;       // the width and height the numbers below are for
constexpr glm::vec2 kLight{100, 112};    // where the skin is lightest

// The fruit's outline, shrunk by `scale` towards the light.
Path fruit(float scale) {
  const auto at = [scale](float x, float y) { return kLight + (glm::vec2{x, y} - kLight) * scale; };
  Path path;
  path.moveTo(at(124, 72))
      .cubicTo(at(142, 58), at(172, 54), at(196, 70))
      .cubicTo(at(228, 92), at(238, 132), at(226, 172))
      .cubicTo(at(214, 214), at(176, 246), at(128, 246))
      .cubicTo(at(80, 246), at(42, 214), at(30, 172))
      .cubicTo(at(18, 132), at(28, 92), at(60, 70))
      .cubicTo(at(84, 54), at(108, 58), at(124, 72));
  return path.close();
}

}  // namespace

flecs::entity addLogo(flecs::entity parent, float size) {
  const flecs::entity logo = spawn(parent, LayoutItem{.width = SizeRule::fixed(size), .height = SizeRule::fixed(size), .shrink = 0},
                                   Accessible{.hidden = true});  // decoration: the name stands beside it
  const flecs::entity drawing = spawn(logo, Transform2D{.scale = glm::vec2{size / kDrawing}});
  float z = 0.0F;  // parts draw in the order they are made
  const auto add = [&](PathVisual visual) { spawn(drawing, DrawOrder{.z = z += 0.01F}, std::move(visual)); };

  Path stem;
  stem.moveTo({122, 76}).cubicTo({120, 52}, {126, 32}, {142, 14});
  add({.path = stem, .stroke = Stroke{.width = 13, .color = {0.48F, 0.29F, 0.16F, 1}, .cap = LineCap::Round}});
  Path leaf;
  leaf.moveTo({134, 54}).cubicTo({150, 18}, {196, 8}, {236, 24}).cubicTo({222, 62}, {176, 82}, {134, 54}).close();
  add({.path = leaf, .fill = glm::vec4{0.40F, 0.70F, 0.32F, 1}});

  // The skin from its dark rim to the light: outlines in one another, each a little lighter.
  constexpr glm::vec4 kRim{0.29F, 0.11F, 0.47F, 1};
  constexpr glm::vec4 kMiddle{0.48F, 0.21F, 0.71F, 1};
  constexpr glm::vec4 kLit{0.71F, 0.48F, 0.91F, 1};
  constexpr int kSteps = 16;
  for (int i = 0; i < kSteps; ++i) {
    const float t = static_cast<float>(i) / (kSteps - 1);
    add({.path = fruit(1.0F - (0.95F * t)), .fill = t < 0.5F ? glm::mix(kRim, kMiddle, t * 2) : glm::mix(kMiddle, kLit, (t * 2) - 1)});
  }

  Path crease;
  crease.moveTo({124, 72}).cubicTo({140, 112}, {142, 168}, {120, 226});
  add({.path = crease, .stroke = Stroke{.width = 9, .color = {0.20F, 0.06F, 0.35F, 0.55F}, .cap = LineCap::Round}});
  spawn(drawing, DrawOrder{.z = z + 0.01F}, Transform2D{.position = {76, 116}, .rotation = 0.42F},
        BoxVisual{.size = {34, 60}, .color = {1, 1, 1, 0.45F}, .cornerRadii = CornerRadii{17}});
  return logo;
}

}  // namespace tutorial
