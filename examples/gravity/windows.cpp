// SPDX-License-Identifier: MIT-0
// Ordinary PLUM windows. What makes them fall is one more component, Body; Weight makes what is
// in them heavy.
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

flecs::entity makeSlider(flecs::entity parent, const Slider& slider, const char* name) {
  return spawn(parent, slider,
               LayoutItem{.width = SizeRule::grow(), .height = SizeRule::fixed(6)},
               Accessible{.name = name});
}

void buildBalance(flecs::entity root) {
  const flecs::entity window = makeFallingWindow(root, "Balance", {195, -260}, 320);
  makeLabel(window, "This knob is heavy. Slide it.");
  makeSlider(window, {.value = 0.5F, .knobSize = 24}, "Balance");
}

void buildGravity(flecs::entity root) {
  const flecs::entity window = makeFallingWindow(root, "Gravity", {240, -120}, 230);
  const flecs::entity label = makeLabel(window, "1.0 g");
  const flecs::entity slider = makeSlider(window, {.value = 1, .min = 0.1F, .max = 2, .step = 0.1F}, "Gravity");
  slider.observe<ValueChanged>([label](ValueChanged& changed) {
    label.world().get_mut<Physics>().gravity = static_cast<float>(changed.value) * kEarth;
    char text[16];
    std::snprintf(text, sizeof text, "%.1f g", changed.value);
    label.ensure<TextVisual>().text = text;
  });
}

void buildLopsided(flecs::entity root) {
  const flecs::entity window = makeFallingWindow(root, "Lopsided", {500, -250}, 200, 0.3F);
  const flecs::entity row = spawn(window, LayoutContainer{.direction = LayoutDirection::Row, .gap = 10, .align = LayoutAlign::Center});
  const flecs::entity lead = spawn(row,
                                   LayoutContainer{.padding = glm::vec4{14, 18, 14, 18}},
                                   surface(ThemeColor::Accent, ThemeRadius::Control),
                                   Weight{.mass = 15});
  makeLabel(lead, "Lead", 0, ThemeColor::TextOnAccent);
  makeLabel(row, "Feathers");
}

void buildCrates(flecs::entity root) {
  const flecs::entity window = makeFallingWindow(root, "Crates", {270, -400}, 170);
  const flecs::entity button = makeButton(window, "Drop another");
  button.observe<Click>([root, number = State<int>{3}](Click&) {
    // Not in the handler: flecs cannot add handlers (the crate's button has one) during an event.
    afterEvents(root.world(), [root, now = number.peek()] {
      dropCrate(root, now, {20 + now * 211 % 500, -160});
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
  dropCrate(root, 1, {20, -160});
  dropCrate(root, 2, {35, -320});
}

}  // namespace gravity
