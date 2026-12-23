// SPDX-License-Identifier: MIT-0
// The Keys window (Settings > Keys...): what a pressed key is in the keyboard layout and where
// it lies, and the arrow keys and gamepads moving the focus and sliders.
#include "sandbox.hpp"

#include <string>

#include "plum/core/state.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/widgets.hpp"

namespace sandbox {

namespace {

// The world's Keys window, once one was opened.
struct OpenKeys {
  flecs::entity window;
  State<std::string> pressed{std::string{"Press a key"}};
  State<std::string> gamepad{std::string{"No gamepad used yet"}};
};

std::string nameOf(Key key) {
  const std::string name = shortcutText({.key = key, .primary = false}, ShortcutStyle::Standard);
  return name.empty() ? "none" : name;
}

// A key by what it types, which shortcuts go by, and by its place, for keys such as W, A, S, D
// in a game. They differ on a German keyboard for Z and Y.
void keyLine(flecs::entity window, const OpenKeys& open) {
  bindText(makeLabel(window, "", 13.0F).set<Anchor>({"KeysPressed"}), [pressed = open.pressed] { return pressed.get(); });
}

// Every key nobody used arrives at the root.
void watchKeys(flecs::entity root) {
  root.observe<KeyInput>([](flecs::entity self, KeyInput& input) {
    const OpenKeys* open = self.world().try_get<OpenKeys>();
    if (open == nullptr || !open->window.is_alive() || input.event.action != KeyAction::Press) {
      return;
    }
    const std::string key = nameOf(input.event.key);
    const std::string place = nameOf(input.event.place);
    open->pressed.set("Key " + key + ", where a US keyboard has " + place);
    report("key %s at the place of %s", key.c_str(), place.c_str());
  });
}

// Gamepad buttons that no control in between took.
void watchGamepads(flecs::entity root) {
  root.observe<GamepadInput>([](flecs::entity self, GamepadInput& input) {
    const OpenKeys* open = self.world().try_get<OpenKeys>();
    if (open == nullptr || !open->window.is_alive() || input.event.action == GamepadAction::Released) {
      return;
    }
    const std::string number = std::to_string(input.event.gamepad + 1);
    const std::string what = input.event.action == GamepadAction::Connected      ? "connected"
                             : input.event.action == GamepadAction::Disconnected ? "disconnected"
                                                                                 : std::string{gamepadButtonName(input.event.button)};
    open->gamepad.set("Gamepad " + number + ": " + what);
    report("gamepad %s: %s", number.c_str(), what.c_str());
  });
}

// Sliders are worked by the keys too: the arrows along them (an upright one by Up and Down),
// PageUp and PageDown, Home and End. The arrows across them move the focus on, or scroll.
void sliders(flecs::entity row) {
  const auto told = [](const char* name) {
    return [name](ValueChanged& changed) { report("keys %s %.0f", name, changed.value); };
  };
  const flecs::entity column = spawn(row, LayoutContainer{.gap = 8});
  makeLabel(column, "Sliders", 13.0F, ThemeColor::TextDim);
  spawn(column, LayoutItem{SizeRule::fixed(90), SizeRule::fixed(6)}, Slider{.value = 5, .max = 10, .step = 1},
        Anchor{"KeysSlider"})
      .observe<ValueChanged>(told("slider"));
  // Upright: a slider turned to the left, so that it grows upwards from the bottom of its place.
  const flecs::entity place = spawn(row, LayoutContainer{.justify = LayoutJustify::End},
                                    LayoutItem{SizeRule::fixed(14), SizeRule::fixed(96)});
  spawn(place, Transform2D{.rotation = glm::radians(-90.0F)}, LayoutItem{SizeRule::fixed(90), SizeRule::fixed(6)},
        Slider{.value = 5, .max = 10, .step = 1}, Anchor{"KeysUpright"})
      .observe<ValueChanged>(told("upright slider"));
}

// Arrow keys as another way than Tab, tried on a field of buttons. The setting is the whole
// world's: it works in every window.
void arrowFocus(flecs::entity window) {
  const flecs::world world = window.world();
  const FocusNavigation* now = world.try_get<FocusNavigation>();
  spawn(window, ToggleSwitch{.on = now != nullptr && now->arrowKeys, .label = "Arrow keys move the focus"},
        Anchor{"KeysArrows"})
      .observe<Toggled>([](flecs::entity self, Toggled& t) {
        self.world().get_world().ensure<FocusNavigation>().arrowKeys = t.on;
        report("arrow keys %s", t.on ? "move the focus" : "scroll");
      });
  const flecs::entity controls = spawn(window, LayoutContainer{.direction = LayoutDirection::Row, .gap = 24});
  const flecs::entity field = spawn(controls, LayoutContainer{.gap = 6});
  for (int row = 0; row < 3; ++row) {
    const flecs::entity line = spawn(field, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6});
    for (int column = 0; column < 3; ++column) {
      const int number = (row * 3) + column + 1;
      compose(makeButton(line, std::to_string(number)), LayoutItem{SizeRule::fixed(50.0F), SizeRule::fit()},
              Anchor{"KeysPad" + std::to_string(number)})
          .observe<Click>([number](Click&) { report("pad %d", number); });
    }
  }
  sliders(controls);
}

}  // namespace

void openKeys(flecs::entity root) {
  const flecs::world world = root.world();
  const OpenKeys* before = world.try_get<OpenKeys>();
  if (before != nullptr && before->window.is_alive()) {
    bringToFront(before->window);
    return;
  }
  if (before == nullptr) {
    watchKeys(root);
    watchGamepads(root);
  }
  const flecs::entity window = makeWindow(root, {.position = {470.0F, 90.0F}, .width = SizeRule::fixed(330.0F), .layer = 3, .title = "Keys"});
  const OpenKeys open{.window = window};
  world.set<OpenKeys>(open);
  keyLine(window, open);
  bindText(makeLabel(window, "", 13.0F), [gamepad = open.gamepad] { return gamepad.get(); });
  spawn(window, ToggleSwitch{.on = !world.has<FocusNavigation>() || world.get<FocusNavigation>().gamepad, .label = "Gamepads move the focus"},
        Anchor{"KeysGamepad"})
      .observe<Toggled>([](flecs::entity self, Toggled& t) {
        self.world().get_world().ensure<FocusNavigation>().gamepad = t.on;
        report("gamepads %s", t.on ? "move the focus" : "are the program's");
      });
  arrowFocus(window);
  const flecs::entity buttons =
      spawn(window, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6, .justify = LayoutJustify::End});
  makeButton(buttons, "Close").set<Anchor>({"KeysClose"}).observe<Click>([window](Click&) {
    report("keys window closed");
    afterEvents(window.world(), [window] { window.destruct(); });
  });
  remembered(window, "keys");
  logAnchorsWhenLaidOut(window);
  report("keys window opened");
}

}  // namespace sandbox
