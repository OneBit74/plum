// SPDX-License-Identifier: MPL-2.0
// What a program with windows and events of its own uses to run a UI: HostInput, and whose the
// pointer and the keys are.

#include <optional>
#include <vector>

#include <gtest/gtest.h>

#include "plum/ecs/components.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/platform/host_input.hpp"
#include "ui_fixture.hpp"

namespace {

using namespace plum;

class HostInputTest : public testing_support::UiFixture {
 protected:
  // A frame of the program's, with what `input` collected.
  void step() {
    ui.update(root, uiInput(input, 0.0F), renderer);
    input.nextFrame();
  }

  HostInput input;
};

TEST_F(HostInputTest, KeepsWhatIsHeldAndForgetsWhatHappened) {
  input.movePointer({10, 20});
  input.setModifiers({.shift = true});
  input.primaryButton(true);
  input.primaryButton(true);  // a repeated report is no second press
  input.movePointer({30, 20});
  input.middleButton(true);
  input.secondaryPress();
  input.wheel({0, 1});
  input.wheel({0, 0.5F});
  input.key(Key::A, KeyAction::Press);
  input.text(U'A');
  input.dropFiles({.paths = {"/x/a.png"}, .position = {1, 2}});
  const PointerState& pointer = input.pointer();
  EXPECT_TRUE(pointer.inside);
  EXPECT_TRUE(pointer.primaryDown);
  ASSERT_EQ(pointer.buttonEvents.size(), 1U);
  EXPECT_EQ(pointer.buttonEvents[0].position, glm::vec2(10, 20));
  EXPECT_TRUE(pointer.buttonEvents[0].modifiers.shift);
  EXPECT_EQ(pointer.pressPoint(), glm::vec2(10, 20));
  EXPECT_EQ(pointer.middleEvents.size(), 1U);
  EXPECT_EQ(pointer.secondaryPresses, (std::vector<glm::vec2>{{30, 20}}));
  EXPECT_EQ(pointer.wheel, glm::vec2(0, 1.5F));
  EXPECT_EQ(pointer.fileDrops.size(), 1U);
  ASSERT_EQ(input.events().size(), 2U);
  EXPECT_EQ(input.events()[0], InputEvent{(KeyEvent{Key::A, KeyAction::Press, {.shift = true}, Key::A})});
  EXPECT_EQ(input.events()[1], InputEvent{TextEvent{U'A'}});

  input.nextFrame();
  EXPECT_TRUE(input.events().empty());
  EXPECT_TRUE(pointer.buttonEvents.empty());
  EXPECT_TRUE(pointer.secondaryPresses.empty());
  EXPECT_TRUE(pointer.middleEvents.empty());
  EXPECT_TRUE(pointer.fileDrops.empty());
  EXPECT_FALSE(pointer.pressPosition);
  EXPECT_EQ(pointer.wheel, glm::vec2(0, 0));
  EXPECT_TRUE(pointer.primaryDown);
  EXPECT_TRUE(pointer.middleDown);
  EXPECT_EQ(pointer.position, glm::vec2(30, 20));

  input.releaseAll();
  EXPECT_FALSE(pointer.primaryDown);
  EXPECT_FALSE(pointer.middleDown);
  EXPECT_FALSE(pointer.modifiers.shift);
  ASSERT_EQ(pointer.buttonEvents.size(), 1U);
  EXPECT_FALSE(pointer.buttonEvents[0].down);
  input.leavePointer();
  EXPECT_FALSE(pointer.inside);
}

TEST_F(HostInputTest, TheSecondFingerStaysUntilItLiftsOrTheFirstIsTakenAway) {
  input.setTouch(true);
  input.movePointer({10, 10});
  input.primaryButton(true);
  input.setSecondFinger(glm::vec2{50, 10});
  input.pinch(0.5F);
  input.pinch(0.25F);
  EXPECT_EQ(input.pointer().pinch, 0.75F);
  input.nextFrame();
  EXPECT_EQ(input.pointer().pinch, 0.0F);
  EXPECT_EQ(input.pointer().secondFinger, glm::vec2(50, 10));
  input.setSecondFinger(std::nullopt);
  EXPECT_FALSE(input.pointer().secondFinger.has_value());
  input.setSecondFinger(glm::vec2{50, 10});
  input.cancelPrimary();
  EXPECT_FALSE(input.pointer().secondFinger.has_value());
}

TEST_F(HostInputTest, ClicksAndTypesWithoutAWindow) {
  int clicks = 0;
  const flecs::entity column = spawn(root, LayoutContainer{.gap = 10}, LayoutItem{});
  const flecs::entity button = makeButton(column, "Go");
  button.observe<Click>([&](Click&) { ++clicks; });
  const flecs::entity field = spawn(column, TextField{});
  step();
  input.movePointer(center(button));
  input.primaryButton(true);
  input.primaryButton(false);  // within a frame
  step();
  EXPECT_EQ(clicks, 1);
  EXPECT_FALSE(ui.wantsText());
  input.movePointer(center(field));
  input.primaryButton(true);
  step();
  input.primaryButton(false);
  step();
  EXPECT_TRUE(ui.wantsText());
  input.text(U'h');
  input.text(U'i');
  step();
  EXPECT_EQ(field.get<TextField>().text, "hi");
}

TEST_F(HostInputTest, ThePointerIsTheUisOverItAndWhileAPressBegunThereIsHeld) {
  // A turned window, at its middle and beside it.
  const flecs::entity window = makeWindow(root, {.position = {300, 200}, .width = SizeRule::fixed(200), .title = "Turned"});
  window.ensure<Transform2D>().rotation = 0.8F;
  step();
  glm::vec2 on = center(window);
  const glm::vec2 beside{700, 500};
  // A corner of the upright box around it.
  const glm::vec2 inBoundsOnly =
      transformedBounds(window.get<WorldTransform2D>().matrix, glm::vec2{0.0F}, window.get<LayoutRect>().size).min + 3.0F;
  input.leavePointer();
  EXPECT_FALSE(ui.wantsPointer(root, input.pointer()));
  input.movePointer(on);
  EXPECT_TRUE(ui.wantsPointer(root, input.pointer()));
  input.movePointer(inBoundsOnly);
  EXPECT_FALSE(ui.wantsPointer(root, input.pointer()));
  // Begun on it and held, faster than the window follows.
  input.movePointer(on);
  input.primaryButton(true);
  step();
  input.movePointer({100, 500});
  EXPECT_TRUE(ui.wantsPointer(root, input.pointer()));
  step();
  input.primaryButton(false);
  step();
  on = center(window);
  input.movePointer(beside);
  EXPECT_FALSE(ui.wantsPointer(root, input.pointer()));
  // Begun beside it, dragged over it: the program's.
  input.primaryButton(true);
  EXPECT_FALSE(ui.wantsPointer(root, input.pointer()));
  step();
  input.movePointer(on);
  EXPECT_FALSE(ui.wantsPointer(root, input.pointer()));
  input.primaryButton(false);
  step();
  // Behind a modal nothing is the program's.
  window.add<Modal>();
  step();
  input.movePointer(beside);
  EXPECT_TRUE(ui.wantsPointer(root, input.pointer()));
}

}  // namespace
