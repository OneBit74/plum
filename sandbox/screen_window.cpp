// SPDX-License-Identifier: MIT-0
// The Screen window (Settings > Screen...): a UI drawn into a texture and shown as an image, as
// on a screen in a game's world. It is turned by the slider, tinted and mirrored below, and
// takes the pointer, the wheel and (after a click on it) the keys where it is shown.
#include "sandbox.hpp"

#include <algorithm>
#include <iterator>
#include <string>
#include <variant>
#include <vector>

#include "plum/core/state.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/ui_texture.hpp"
#include "plum/ecs/widgets.hpp"

namespace sandbox {

namespace {

// The world's Screen window, once one was opened.
struct OpenScreen {
  flecs::entity window;
  flecs::entity texture;  // the UI on the screen, a root of its own
  flecs::entity shown;    // the image it is operated on
};

constexpr glm::vec2 kScreen{220.0F, 130.0F};

// What the screen shows: a scene like any window's.
flecs::entity makeScreen(const flecs::world& world) {
  const flecs::entity screen = world.entity();
  // Twice the pixels: it stays sharp turned, and on fine displays.
  compose(screen, UiTexture{.size = kScreen, .contentScale = 2.0F},
          LayoutContainer{.padding = glm::vec4{10}, .gap = 6, .align = LayoutAlign::Stretch},
          BoxVisual{}, BorderVisual{.width = 2.0F},
          Themed{.box = ThemeColor::Window, .border = ThemeColor::Accent, .radius = ThemeRadius::Window});
  const flecs::entity row = spawn(screen, LayoutContainer{.direction = LayoutDirection::Row, .gap = 8, .align = LayoutAlign::Center});
  const State<int> presses{0};
  makeButton(row, "Press").set<Anchor>({"ScreenButton"}).observe<Click>([presses](Click&) {
    presses.set(presses.get() + 1);
    report("screen pressed %d", presses.get());
  });
  bindText(makeLabel(row, ""), [presses] { return std::to_string(presses.get()) + " times"; });
  spawn(screen, TextField{.textSize = 13.0F, .placeholder = "Type here"}, Anchor{"ScreenField"})
      .observe<TextSubmitted>([](flecs::entity self) { report("screen says \"%s\"", self.get<TextField>().text.c_str()); });
  const flecs::entity list = spawn(screen, LayoutContainer{.padding = {6, 2, 6, 2}, .gap = 2},
                                   LayoutItem{SizeRule::grow(), SizeRule::grow()}, ScrollContainer{},
                                   surface(ThemeColor::Field, ThemeRadius::Control), Anchor{"ScreenList"});
  for (int i = 1; i <= 12; ++i) {
    makeLabel(list, "Line " + std::to_string(i) + ", scrolled by the wheel", 12.0F, ThemeColor::TextDim);
  }
  return screen;
}

void makeScreenWindow(flecs::entity root) {
  const flecs::entity window = makeWindow(root, {.position = {470.0F, 200.0F}, .width = SizeRule::fixed(340.0F), .layer = 3, .title = "Screen"});
  const flecs::entity texture = makeScreen(root.world());
  makeLabel(window, "A UI in a texture: use it where it is shown.", 13.0F, ThemeColor::TextDim);
  const flecs::entity stage = spawn(window, LayoutItem{SizeRule::grow(), SizeRule::fixed(270)},
                                    surface(ThemeColor::Field, ThemeRadius::Control), ClipsChildren{});
  // Placed by hand around the middle, so they turn around it.
  const flecs::entity shown = spawn(stage, Transform2D{.position = {158, 110}}, ShowsUiTexture{texture}, Interactive{},
                                    TakesWheel{}, Focusable{}, NoFocusRing{}, Anchor{"Screen"});
  spawn(stage, Transform2D{.position = {158, 232}, .scale = {1, 0.4F}}, ShowsUiTexture{texture},  // upside down
        ImageVisual{.tint = {1, 1, 1, 0.25F}, .uv = {0, 1, 1, 0}});
  const State<float> turn{-8.0F};
  const flecs::entity slider = spawn(captioned(window, "Turn"), LayoutItem{SizeRule::grow(), SizeRule::fixed(6)},
                                     Slider{.min = -45.0F, .max = 45.0F}, Anchor{"ScreenTurn"});
  bind(slider, &Slider::value, turn);
  bindWith<Transform2D>(shown, [turn](Transform2D& transform) { transform.rotation = glm::radians(turn.get()); });
  const flecs::entity buttons =
      spawn(window, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6, .justify = LayoutJustify::End});
  makeButton(buttons, "Close").set<Anchor>({"ScreenClose"}).observe<Click>([window, texture](Click&) {
    report("screen window closed");
    afterEvents(window.world(), [window, texture] {
      window.destruct();
      texture.destruct();  // no child of the window: a root of its own
    });
  });
  root.world().set<OpenScreen>({.window = window, .texture = texture, .shown = shown});
  remembered(window, "screen");
  logAnchorsWhenLaidOut(window);
}

}  // namespace

void openScreen(flecs::entity root) {
  if (const OpenScreen* open = root.world().try_get<OpenScreen>(); open != nullptr && open->window.is_alive()) {
    return;
  }
  report("screen window opened");
  makeScreenWindow(root);
}

void sendScreenInput(UiSystem& ui, flecs::entity root, const UiInput& input) {
  const OpenScreen* open = root.world().try_get<OpenScreen>();
  if (open == nullptr || !open->window.is_alive()) {
    return;
  }
  // The keys are the screen's while its image has the window's focus (a click on it); Tab still
  // leaves it.
  std::vector<InputEvent> events;
  if (ui.focus().focused() == open->shown) {
    std::ranges::copy_if(input.events, std::back_inserter(events), [](const InputEvent& event) {
      const auto* key = std::get_if<KeyEvent>(&event);
      return key == nullptr || key->key != Key::Tab;
    });
  }
  ui.sendInput(open->texture, ui.pointerOn(open->shown, input.pointer), events);
}

}  // namespace sandbox
