// SPDX-License-Identifier: MPL-2.0
// Gamepads: what is made of their states (GamepadTracker), how they work the UI, and how input
// collected by the program passes them on. No real one is involved.
#include <gtest/gtest.h>

#include <GLFW/glfw3.h>

#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

#include "gamepads.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/platform/gamepad.hpp"
#include "plum/platform/host_input.hpp"

namespace {

using plum::Gamepad;
using plum::GamepadAction;
using plum::GamepadButton;
using plum::GamepadEvent;
using plum::GamepadInput;
using plum::GamepadTracker;
using plum::Key;
using plum::KeyInput;

Gamepad holding(std::initializer_list<GamepadButton> buttons) {
  Gamepad pad;
  for (const GamepadButton button : buttons) {
    pad.buttons |= Gamepad::bit(button);
  }
  return pad;
}

Gamepad pushing(glm::vec2 stick) { return {.leftStick = stick}; }

TEST(GamepadTrackerTest, ComparesStatesIntoEvents) {
  GamepadTracker tracker;
  tracker.update({}, true);
  EXPECT_FALSE(tracker.changed());
  tracker.update(std::vector{holding({})}, true);
  EXPECT_TRUE(tracker.changed());
  EXPECT_EQ(tracker.takeEvents(), (std::vector<GamepadEvent>{{.action = GamepadAction::Connected}}));
  tracker.update(std::vector{holding({GamepadButton::A, GamepadButton::Up})}, true);
  EXPECT_EQ(tracker.takeEvents(), (std::vector<GamepadEvent>{{.button = GamepadButton::A}, {.button = GamepadButton::Up}}));
  EXPECT_TRUE(tracker.gamepads()[0].down(GamepadButton::A));
  tracker.update(std::vector{holding({GamepadButton::A, GamepadButton::Up})}, true);
  EXPECT_FALSE(tracker.changed());
  tracker.update({}, true);  // pulled out with buttons down
  EXPECT_EQ(tracker.takeEvents(),
            (std::vector<GamepadEvent>{{.action = GamepadAction::Released, .button = GamepadButton::A},
                                       {.action = GamepadAction::Released, .button = GamepadButton::Up},
                                       {.action = GamepadAction::Disconnected}}));
  EXPECT_TRUE(tracker.gamepads().empty());
}

TEST(GamepadTrackerTest, SticksAndTriggersHaveADeadZone) {
  GamepadTracker tracker;
  tracker.update(std::vector{Gamepad{.leftStick = {0.1F, -0.1F}, .rightStick = {1, 0}, .leftTrigger = 0.03F, .rightTrigger = 1}}, true);
  const Gamepad& pad = tracker.gamepads()[0];
  EXPECT_EQ(pad.leftStick, glm::vec2(0));
  EXPECT_FLOAT_EQ(pad.rightStick.x, 1.0F);
  EXPECT_EQ(pad.leftTrigger, 0.0F);
  EXPECT_FLOAT_EQ(pad.rightTrigger, 1.0F);
  // Nothing jumps at its edge, and a corner no round stick reaches is no more than all the way.
  EXPECT_NEAR(plum::withDeadZone(glm::vec2{0.21F, 0}).x, 0.0125F, 1e-5F);
  EXPECT_NEAR(glm::length(plum::withDeadZone(glm::vec2{1, 1})), 1.0F, 1e-5F);
  tracker.update(std::vector{Gamepad{.leftStick = {0.12F, -0.1F}, .rightStick = {1, 0}, .rightTrigger = 1}}, true);
  EXPECT_FALSE(tracker.changed());  // a stick at rest that trembles is no input
}

TEST(GamepadTrackerTest, AWindowWithoutTheFocusSeesThemAtRest) {
  GamepadTracker tracker;
  Gamepad pad = holding({GamepadButton::A});
  pad.leftStick = {1, 0};
  tracker.update(std::vector{pad}, true);
  (void)tracker.takeEvents();
  tracker.update(std::vector{pad}, false);
  EXPECT_EQ(tracker.takeEvents(), (std::vector<GamepadEvent>{{.action = GamepadAction::Released}}));
  EXPECT_EQ(tracker.gamepads()[0], Gamepad{});
  // Back with the button still down: that press was for another program.
  tracker.update(std::vector{pad}, true);
  EXPECT_EQ(tracker.gamepads()[0], Gamepad{});
  tracker.update(std::vector{Gamepad{}}, true);
  tracker.update(std::vector{pad}, true);
  EXPECT_EQ(tracker.takeEvents(), (std::vector<GamepadEvent>{{.button = GamepadButton::A}}));
  EXPECT_FLOAT_EQ(tracker.gamepads()[0].leftStick.x, 1.0F);
}

TEST(GamepadTrackerTest, GlfwsStateIsTakenOver) {
  GLFWgamepadstate state{};
  state.buttons[GLFW_GAMEPAD_BUTTON_CROSS] = GLFW_PRESS;
  state.buttons[GLFW_GAMEPAD_BUTTON_DPAD_LEFT] = GLFW_PRESS;
  state.axes[GLFW_GAMEPAD_AXIS_LEFT_Y] = 1.0F;  // down
  state.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] = -1.0F;
  state.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = 1.0F;
  const Gamepad pad = plum::detail::gamepadOf(state);
  EXPECT_EQ(pad.buttons, holding({GamepadButton::A, GamepadButton::Left}).buttons);
  EXPECT_EQ(pad.leftStick, glm::vec2(0, 1));
  EXPECT_EQ(pad.leftTrigger, 0.0F);
  EXPECT_EQ(pad.rightTrigger, 1.0F);
  EXPECT_EQ(plum::gamepadButtonName(GamepadButton::Left), "D-pad left");
}

TEST(HostInputGamepadTest, PassesThemOn) {
  plum::HostInput input;
  input.updateGamepads(std::vector{holding({GamepadButton::X})});
  ASSERT_EQ(input.events().size(), 2U);
  EXPECT_EQ(input.events()[1], plum::InputEvent{GamepadEvent{.button = GamepadButton::X}});
  input.nextFrame();
  EXPECT_TRUE(input.events().empty());
  EXPECT_TRUE(input.gamepads()[0].down(GamepadButton::X));  // still held
  input.updateGamepads(std::vector{holding({GamepadButton::X})}, false);
  EXPECT_FALSE(input.gamepads()[0].down(GamepadButton::X));
}

class GamepadFocusTest : public ::testing::Test {
 protected:
  void SetUp() override {
    plum::registerSceneComponents(world);
    plum::registerInteractionComponents(world);
    plum::registerLayoutComponents(world);
    plum::registerFocusComponents(world);
    plum::registerScrollComponents(world);
    root = world.entity().set<plum::Transform2D>({}).set<plum::LayoutRect>({{800, 600}});
    for (int i = 0; i < 9; ++i) {  // a column
      items.push_back(world.entity().child_of(root).set<plum::Transform2D>({.position = {0, 40.0F * static_cast<float>(i)}}).set<plum::LayoutRect>({{80, 20}}).add<plum::Interactive>().add<plum::Focusable>());
    }
    focus.focus(items[0]);
  }

  // A frame at `seconds` with the gamepad as given.
  void frame(const Gamepad& pad, float seconds = 0.0F) {
    plum::updateWorldTransforms(root);
    input.updateGamepads(std::vector{pad});
    focus.update(root, input.events(), nullptr, {.gamepads = input.gamepads(), .seconds = seconds});
    input.nextFrame();
  }
  void press(GamepadButton button) {
    frame(holding({button}));
    frame({});
  }

  // The number of the focused item, -1 without any.
  int at() const {
    for (std::size_t i = 0; i < items.size(); ++i) {
      if (items[i] == focus.focused()) {
        return static_cast<int>(i);
      }
    }
    return -1;
  }

  flecs::world world;
  flecs::entity root;
  std::vector<flecs::entity> items;
  plum::HostInput input;
  plum::FocusManager focus;
};

TEST_F(GamepadFocusTest, TheDPadMovesTheFocusAndRepeatsWhileHeld) {
  const Gamepad down = holding({GamepadButton::Down});
  frame(down, 1.0F);
  EXPECT_EQ(at(), 1);
  EXPECT_FALSE(focus.movedByHeldGamepad());  // by an event
  frame(down, 1.3F);
  EXPECT_EQ(at(), 1);
  frame(down, 1.41F);
  EXPECT_EQ(at(), 2);
  EXPECT_TRUE(focus.movedByHeldGamepad());
  frame(down, 1.45F);
  EXPECT_EQ(at(), 2);
  frame(down, 1.53F);
  EXPECT_EQ(at(), 3);
  frame({}, 1.54F);
  frame({}, 3.0F);
  EXPECT_EQ(at(), 3);
  EXPECT_FALSE(focus.movedByHeldGamepad());
}

TEST_F(GamepadFocusTest, TheLeftStickMovesTheFocusLikeTheDPad) {
  frame(pushing({0.1F, 0.4F}), 1.0F);
  EXPECT_EQ(at(), 0);  // not far enough
  frame(pushing({0.2F, 0.9F}), 1.1F);
  EXPECT_EQ(at(), 1);
  EXPECT_TRUE(focus.movedByHeldGamepad());
  frame(pushing({0.0F, 0.55F}), 1.2F);  // a little back is not another push
  frame(pushing({0.2F, 0.9F}), 1.3F);
  EXPECT_EQ(at(), 1);
  frame(pushing({0.2F, 0.9F}), 1.6F);
  EXPECT_EQ(at(), 2);
  frame({}, 1.7F);
  frame(pushing({0.0F, -1.0F}), 1.8F);
  EXPECT_EQ(at(), 1);
}

TEST_F(GamepadFocusTest, AClicksBGoesBackAndTheBumpersAreTab) {
  int clicks = 0;
  items[1].observe<plum::Click>([&clicks](plum::Click&) { ++clicks; });
  press(GamepadButton::RightBumper);
  EXPECT_EQ(at(), 1);
  press(GamepadButton::A);
  EXPECT_EQ(clicks, 1);
  press(GamepadButton::LeftBumper);
  EXPECT_EQ(at(), 0);
  const flecs::entity dialog = world.entity().child_of(root).set<plum::Transform2D>({}).add<plum::StackingContext>().set<plum::Modal>({.closeOnEscape = true});
  int closing = 0;
  dialog.observe<plum::CloseRequested>([&closing](plum::CloseRequested&) { ++closing; });
  press(GamepadButton::B);
  EXPECT_EQ(closing, 1);
}

TEST_F(GamepadFocusTest, AControlWithArrowKeysOfItsOwnGetsThemATextFieldDoesNot) {
  int ups = 0;
  items[1].observe<KeyInput>([&ups](KeyInput& key) {
    ups += key.event.key == Key::Up && key.event.action == plum::KeyAction::Press ? 1 : 0;
    key.handled = key.event.key == Key::Up;
  });
  focus.focus(items[1]);
  press(GamepadButton::Up);
  EXPECT_EQ(ups, 1);
  EXPECT_EQ(at(), 1);
  items[1].add<plum::AcceptsText>();
  press(GamepadButton::A);  // no line break
  press(GamepadButton::Up);
  EXPECT_EQ(ups, 1);
  EXPECT_EQ(at(), 0);
}

TEST_F(GamepadFocusTest, AProgramCanTakeButtonsOrAll) {
  std::vector<std::string> heard;
  root.observe<GamepadInput>([&heard](GamepadInput& pad) {
    if (pad.event.action == GamepadAction::Pressed) {
      heard.emplace_back(plum::gamepadButtonName(pad.event.button));
      pad.handled = pad.event.button == GamepadButton::Down;
    }
  });
  press(GamepadButton::Down);  // taken
  press(GamepadButton::X);
  EXPECT_EQ(at(), 0);
  world.set<plum::FocusNavigation>({.gamepad = false});
  press(GamepadButton::RightBumper);
  const Gamepad down = pushing({0, 1});
  frame(down, 5.0F);
  EXPECT_EQ(at(), 0);
  EXPECT_EQ(heard, (std::vector<std::string>{"D-pad down", "X", "RB"}));
  // A menu opens with the stick still pushed from walking: it has to be let go first.
  world.set<plum::FocusNavigation>({});
  frame(down, 6.0F);
  frame(down, 7.0F);
  EXPECT_EQ(at(), 0);
  frame({}, 7.1F);
  frame(down, 7.2F);
  EXPECT_EQ(at(), 1);
}

}  // namespace
