// SPDX-License-Identifier: MIT-0
// The code is; the logo it draws is reserved: logo/LICENSE.md.
#include "logo.hpp"

#include <cmath>
#include <numbers>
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

constexpr float kDrawing = 256.0F;  // the width and height the numbers below are for

constexpr glm::vec4 rgb(unsigned hex) {
  return {static_cast<float>(hex >> 16U) / 255.0F, static_cast<float>((hex >> 8U) & 0xFFU) / 255.0F, static_cast<float>(hex & 0xFFU) / 255.0F, 1.0F};
}

struct Ellipse {
  glm::vec2 center;
  glm::vec2 radii;
};
constexpr Ellipse kFruit{{128, 150}, {86, 98}};
constexpr Ellipse kPanels{{128, 150}, {77, 89}};  // the fruit without the strokes that round the panels' corners
constexpr Ellipse kLight{{110, 138}, {92, 102}};  // outside it lies the shadow

// The shorter way along `ellipse` from `from`, where the path is, to `to`; both lie on it.
void arc(Path& path, const Ellipse& ellipse, glm::vec2 from, glm::vec2 to) {
  const auto angle = [&](glm::vec2 p) {
    const glm::vec2 d = (p - ellipse.center) / ellipse.radii;
    return std::atan2(d.y, d.x);
  };
  const float start = angle(from);
  const float sweep = std::remainder(angle(to) - start, 2 * std::numbers::pi_v<float>);
  constexpr int kPieces = 2;  // cubics; each is at most a quarter
  const float step = sweep / kPieces;
  const float handle = 4.0F / 3.0F * std::tan(step / 4);
  for (int i = 0; i < kPieces; ++i) {
    const float a = start + (step * static_cast<float>(i));
    const float b = a + step;
    const glm::vec2 p{std::cos(a), std::sin(a)};
    const glm::vec2 q{std::cos(b), std::sin(b)};
    const auto at = [&](glm::vec2 unit) { return ellipse.center + (unit * ellipse.radii); };
    path.cubicTo(at(p + (handle * glm::vec2{-p.y, p.x})), at(q - (handle * glm::vec2{-q.y, q.x})), at(q));
  }
}

}  // namespace

flecs::entity addLogo(flecs::entity parent, float size) {
  const flecs::entity logo = spawn(parent, LayoutItem{.width = SizeRule::fixed(size), .height = SizeRule::fixed(size), .shrink = 0},
                                   Accessible{.hidden = true});  // decoration: the name stands beside it
  const flecs::entity drawing = spawn(logo, Transform2D{.scale = glm::vec2{size / kDrawing}});
  float z = 0.0F;  // parts draw in the order they are made
  const auto add = [&](PathVisual visual) { spawn(drawing, DrawOrder{.z = z += 0.01F}, std::move(visual)); };
  const auto line = [&](const Path& path, float width, unsigned color) {
    add({.path = path, .stroke = Stroke{.width = width, .color = rgb(color), .cap = LineCap::Round}});
  };
  // A panel: a stroke in its own color rounds its corners.
  const auto panel = [&](const Path& path, unsigned color) {
    add({.path = path, .fill = rgb(color), .stroke = Stroke{.width = 18, .color = rgb(color), .join = LineJoin::Round}});
  };

  // The sidebar, and the two panels beside it in the color of their shadow.
  Path side;
  side.moveTo({91, 71.9F}).lineTo({91, 228.1F});
  arc(side, kPanels, {91, 228.1F}, {91, 71.9F});
  panel(side.close(), 0x6f2bb0);
  Path upper;
  upper.moveTo({121, 61.4F});
  arc(upper, kPanels, {121, 61.4F}, {202.8F, 129});
  panel(upper.lineTo({121, 129}).close(), 0x803fb8);
  Path lower;
  lower.moveTo({121, 159}).lineTo({204.6F, 159});
  arc(lower, kPanels, {204.6F, 159}, {121, 238.6F});
  panel(lower.close(), 0x9c6eca);

  // Their lit parts. The corners at the gaps are quarter circles.
  Path upperLight;
  upperLight.moveTo({112, 61.4F}).lineTo({112, 129});
  arc(upperLight, {{121, 129}, {9, 9}}, {112, 129}, {121, 138});
  upperLight.lineTo({202, 138});
  arc(upperLight, kLight, {202, 138}, {180.3F, 72.2F});
  arc(upperLight, kFruit, {180.3F, 72.2F}, {121, 52.4F});
  arc(upperLight, {{121, 61.4F}, {9, 9}}, {121, 52.4F}, {112, 61.4F});
  add({.path = upperLight.close(), .fill = rgb(0x9a4fd8)});
  Path lowerLight;
  lowerLight.moveTo({112, 238.6F}).lineTo({112, 159});
  arc(lowerLight, {{121, 159}, {9, 9}}, {112, 159}, {121, 150});
  lowerLight.lineTo({201.4F, 150});
  arc(lowerLight, kLight, {201.4F, 150}, {112.1F, 240});
  add({.path = lowerLight.close(), .fill = rgb(0xc08df0)});

  Path shine;
  line(shine.moveTo({60, 142}).cubicTo({62, 116}, {72, 96}, {86, 84}), 11, 0xbea0db);
  Path spot;
  add({.path = spot.addCircle({60, 164}, 5.5F), .fill = rgb(0xbea0db)});

  Path stem;
  line(stem.moveTo({127, 48}).cubicTo({127, 34}, {130, 24}, {138, 14}), 12, 0x6b3f22);
  Path stemLight;
  line(stemLight.moveTo({125, 44}).cubicTo({125, 34}, {128, 25}, {135, 16}), 4, 0xa56a3c);
  Path leaf;
  leaf.moveTo({139, 42}).cubicTo({146, 12}, {178, 2}, {216, 8}).cubicTo({212, 40}, {182, 58}, {139, 42});
  add({.path = leaf.close(), .fill = rgb(0x7cc75c)});
  Path leafShade;
  leafShade.moveTo({139, 42}).quadTo({176, 32}, {216, 8}).cubicTo({212, 40}, {182, 58}, {139, 42});
  add({.path = leafShade.close(), .fill = rgb(0x4a9a3a)});
  Path vein;
  line(vein.moveTo({139, 42}).quadTo({176, 32}, {204, 15}), 4, 0xd6f3c4);
  return logo;
}

}  // namespace tutorial
