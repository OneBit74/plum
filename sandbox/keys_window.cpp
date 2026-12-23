// SPDX-License-Identifier: MIT-0
// The Keys window (Settings > Keys...): what a pressed key is in the keyboard layout and where
// it lies.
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
  }
  const flecs::entity window = makeWindow(root, {.position = {470.0F, 90.0F}, .width = SizeRule::fixed(330.0F), .layer = 3, .title = "Keys"});
  const OpenKeys open{.window = window};
  world.set<OpenKeys>(open);
  keyLine(window, open);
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
