// SPDX-License-Identifier: MIT-0
// Ordinary PLUM windows. What makes them fall is one more component, Body; Weight makes what is
// in them heavy.
#include "dial.hpp"
#include "gravity.hpp"

#include <cstdio>
#include <string>

#include "plum/core/state.hpp"
#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/render/affine2d.hpp"

namespace gravity {

namespace {

using namespace plum;

constexpr float kEarth = 2000;  // pixels per second squared

// A window whose place the physics decides, with a dot on its center of mass. Without a shadow,
// which would fall on its neighbors, so that they had to be drawn again with it.
flecs::entity makeFallingWindow(flecs::entity root, std::string title, glm::vec2 position, float width, float turned = 0) {
  const flecs::entity window = makeWindow(root, {.width = SizeRule::fixed(width),
                                                 .padding = glm::vec4{14},
                                                 .gap = 10,
                                                 .title = std::move(title),
                                                 .draggable = false,
                                                 .border = true,
                                                 .shadow = false});
  compose(window,
          Transform2D{.position = position, .rotation = turned},
          StackingContext{.keepInView = false},
          Body{});
  spawn(window,
        floatingAt({}),
        MarksCenter{},
        DrawOrder{.z = 10},
        BoxVisual{.size = {10, 10}, .cornerRadii = CornerRadii{5}},
        BorderVisual{.width = 2},
        Themed{.box = ThemeColor::Text, .border = ThemeColor::Window});
  return window;
}

void buildBalance(flecs::entity root) {
  const flecs::entity window = makeFallingWindow(root, "Balance", {198, -330}, 280);
  makeLabel(window, "This knob is heavy. Slide it.");
  spawn(window,
        Slider{.value = 0.5F, .knobSize = 24},
        LayoutItem{.width = SizeRule::grow(), .height = SizeRule::fixed(6)},
        Accessible{.name = "Balance"});
}

void buildGravity(flecs::entity root) {
  const flecs::entity window = makeFallingWindow(root, "Gravity", {223, -190}, 230);
  const flecs::entity row = spawn(window, LayoutContainer{.direction = LayoutDirection::Row, .gap = 14, .align = LayoutAlign::Center});
  const flecs::entity dial = makeVectorDial(row, {.value = {0, 1}, .max = 2}, "Gravity");
  const flecs::entity label = makeLabel(row, "1.0 g");
  dial.observe<VectorChanged>([label](VectorChanged& changed) {
    label.world().get_mut<Physics>().gravity = changed.value * kEarth;
    char text[16];
    std::snprintf(text, sizeof text, "%.1f g", glm::length(changed.value));
    label.ensure<TextVisual>().text = text;
  });
  // While the arrow is dragged the pointer holds the window too, by the middle of the dial.
  // Otherwise the window would fall away from under the pointer, which would turn the arrow again.
  dial.observe<PointerHeld>([window, dial](PointerHeld& held) {
    if (held.released) {
      window.remove<Grabbed>();
    } else if (!window.has<Grabbed>()) {
      const glm::vec2 middle = transformPoint(dial.get<WorldTransform2D>().matrix, dial.get<LayoutRect>().size * 0.5F);
      const glm::mat3 toWindow = glm::inverse(window.get<WorldTransform2D>().matrix);
      window.set<Grabbed>({.point = transformPoint(toWindow, middle), .target = middle});
    }
  });
}

void buildLopsided(flecs::entity root) {
  const flecs::entity window = makeFallingWindow(root, "Lopsided", {505, -250}, 200, 0.3F);
  const flecs::entity row = spawn(window, LayoutContainer{.direction = LayoutDirection::Row, .gap = 10, .align = LayoutAlign::Center});
  const flecs::entity lead = spawn(row,
                                   LayoutContainer{.padding = glm::vec4{14, 18, 14, 18}},
                                   surface(ThemeColor::Accent, ThemeRadius::Control),
                                   Weight{.mass = 15});
  makeLabel(lead, "Lead", 0, ThemeColor::TextOnAccent);
  makeLabel(row, "Feathers");
}

void buildCrates(flecs::entity root) {
  const flecs::entity window = makeFallingWindow(root, "Crates", {253, -470}, 170);
  const flecs::entity button = makeButton(window, "Drop another");
  button.observe<Click>([root, number = State<int>{3}](Click&) {
    // Not in the handler: flecs cannot add handlers (the crate's button has one) during an event.
    afterEvents(root.world(), [root, now = number.peek()] {
      // From above, or from the floor when things fall up.
      const Physics& physics = root.world().get<Physics>();
      dropCrate(root, now, {20 + now * 211 % 500, physics.gravity.y < 0 ? physics.room.y - 100 : -160});
    });
    number.set(number.peek() + 1);
  });
}

}  // namespace

flecs::entity dropCrate(flecs::entity root, int number, glm::vec2 position) {
  const float width = 110.0F + static_cast<float>(number * 37 % 80);
  const flecs::entity window = makeFallingWindow(root, "Crate " + std::to_string(number), position, width, 0.1F);
  const flecs::entity remove = makeButton(window, "Remove");
  remove.observe<Click>([window](Click&) {
    afterEvents(window.world(), [window] { window.destruct(); });
  });
  return window;
}

void buildWindows(flecs::entity root) {
  // The engine makes the knobs of sliders; a component of ours makes them heavy all the same.
  root.world().observer().with<SliderKnob>().event(flecs::OnAdd).each([](flecs::entity knob) {
    knob.set<Weight>({.mass = 8});
  });
  buildGravity(root);
  buildBalance(root);
  buildLopsided(root);
  buildCrates(root);
  dropCrate(root, 1, {14, -160});
  dropCrate(root, 2, {10, -320});
}

}  // namespace gravity
