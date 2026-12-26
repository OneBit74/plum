// SPDX-License-Identifier: MIT-0
#include "dial.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/render/affine2d.hpp"

namespace gravity {

namespace {

using namespace plum;

constexpr float kRadius = 48;
constexpr float kReach = kRadius - 6;  // the longest arrow
constexpr float kNothing = 0.1F;       // a shorter arrow, as a share of the longest, is none
constexpr float kKeySteps = 20;        // from zero to the longest with the arrow keys

struct DialArrow {};  // tag: the dial's arrow

float turnOf(flecs::entity dial) { return decomposeAffine2D(dial.get<WorldTransform2D>().matrix).rotation; }

// An arrow to the right, from the origin.
Path arrowPath(float length) {
  Path path;
  if (length > 0) {
    const float neck = std::max(length - 12, 0.0F);
    path.moveTo({0, -2}).lineTo({neck, -2}).lineTo({neck, -7}).lineTo({length, 0});
    path.lineTo({neck, 7}).lineTo({neck, 2}).lineTo({0, 2}).close();
  }
  return path;
}

// The arrow's length and what a screen reader says. Its direction: registerDials().
void showValue(flecs::entity dial, const VectorDial& shown) {
  const float length = glm::length(shown.value);
  dial.children([&](flecs::entity part) {
    if (part.has<DialArrow>()) {
      part.set<PathVisual>({.path = arrowPath(length / shown.max * kReach),
                            .fill = themeOf(dial.world())[ThemeColor::Accent]});
    }
  });
  char text[48];
  std::snprintf(text, sizeof text, "%.1f right, %.1f down", shown.value.x, shown.value.y);
  dial.ensure<Accessible>().value = text;
}

void onKey(flecs::entity dial, KeyInput& input) {
  if (input.event.action == KeyAction::Release) {
    return;
  }
  const VectorDial& now = dial.get<VectorDial>();
  const float step = now.max / kKeySteps;
  glm::vec2 value = now.value;
  switch (input.event.key) {
    case Key::Left:
      value.x -= step;
      break;
    case Key::Right:
      value.x += step;
      break;
    case Key::Up:
      value.y -= step;
      break;
    case Key::Down:
      value.y += step;
      break;
    case Key::Home:
      value = {};
      break;
    default:
      return;
  }
  input.handled = true;
  changeDial(dial, value);
}

}  // namespace

void registerDials(flecs::world& world) {
  // The dial may turn with what it is in; its arrow turns back by as much.
  world.system<const VectorDial, Transform2D>("Point arrows")
      .term_at(0)
      .parent()
      .with<DialArrow>()
      .each([](flecs::entity arrow, const VectorDial& dial, Transform2D& transform) {
        if (arrow.parent().has<WorldTransform2D>()) {
          transform.rotation = std::atan2(dial.value.y, dial.value.x) - turnOf(arrow.parent());
        }
      });
}

flecs::entity makeVectorDial(flecs::entity parent, const VectorDial& dial, std::string name) {
  const flecs::entity entity = spawn(parent,
                                     dial,
                                     LayoutItem{.width = SizeRule::fixed(2 * kRadius), .height = SizeRule::fixed(2 * kRadius)},
                                     BoxVisual{.cornerRadii = CornerRadii{kRadius}},  // round for the pointer too
                                     BorderVisual{.width = 1},
                                     Themed{.box = ThemeColor::Field, .border = ThemeColor::Border},
                                     Interactive{}, TracksPointer{}, Focusable{},
                                     Adjustable{.horizontal = true, .vertical = true},
                                     Accessible{.role = AccessRole::Slider, .name = std::move(name)});
  spawn(entity, floatingAt(glm::vec2{kRadius}), DrawOrder{.z = 1}, DialArrow{}, PathVisual{});
  spawn(entity,
        floatingAt(glm::vec2{kRadius}),
        BoxVisual{.size = {6, 6}, .cornerRadii = CornerRadii{3}},
        Themed{.box = ThemeColor::TextDim});
  showValue(entity, dial);
  entity.observe<PointerHeld>([entity](PointerHeld& held) {
    // Where the pointer is on the dial, turned as the dial is: the direction on the screen.
    const glm::vec2 offset = transformPoint(affine2D({}, turnOf(entity)), held.local - kRadius) / kReach;
    changeDial(entity, glm::length(offset) < kNothing ? glm::vec2{0} : offset * entity.get<VectorDial>().max);
  });
  entity.observe<KeyInput>([entity](KeyInput& input) { onKey(entity, input); });
  return entity;
}

void changeDial(flecs::entity dial, glm::vec2 value) {
  VectorDial changed = dial.get<VectorDial>();
  const float length = glm::length(value);
  value *= length > changed.max ? changed.max / length : 1.0F;
  if (value == changed.value) {
    return;
  }
  changed.value = value;
  dial.set<VectorDial>(changed);
  showValue(dial, changed);
  dial.emit<VectorChanged>({.value = value});
}

}  // namespace gravity
