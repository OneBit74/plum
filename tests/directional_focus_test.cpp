// SPDX-License-Identifier: MPL-2.0
// Moving the focus to the control next to it in a direction (FocusNavigation, moveFocus).
#include <gtest/gtest.h>

#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"

namespace {

using plum::BoxVisual;
using plum::Focusable;
using plum::FocusDirection;
using plum::Key;
using plum::KeyAction;
using plum::KeyEvent;
using plum::LayoutRect;
using plum::ScrollContainer;
using plum::Transform2D;

class DirectionalFocusTest : public ::testing::Test {
 protected:
  void SetUp() override {
    plum::registerSceneComponents(world);
    plum::registerInteractionComponents(world);
    plum::registerLayoutComponents(world);
    plum::registerFocusComponents(world);
    plum::registerScrollComponents(world);
    root = world.entity().set<Transform2D>({}).set<LayoutRect>({{800, 600}});
    world.set<plum::FocusNavigation>({.arrowKeys = true});
  }

  flecs::entity control(flecs::entity parent, glm::vec2 position, glm::vec2 size = {40, 20}) {
    return world.entity()
        .child_of(parent)
        .set<Transform2D>({.position = position})
        .set<LayoutRect>({size})
        .add<Focusable>();
  }

  // Three by three, 60 pixels apart across and 40 down.
  std::vector<flecs::entity> grid(flecs::entity parent) {
    std::vector<flecs::entity> made;
    for (const float y : {0.0F, 40.0F, 80.0F}) {
      for (const float x : {0.0F, 60.0F, 120.0F}) {
        made.push_back(control(parent, {x, y}));
      }
    }
    return made;
  }

  flecs::entity list(glm::vec2 position, glm::vec2 viewport, glm::vec2 content) {
    return world.entity().child_of(root).set<Transform2D>({.position = position}).set<LayoutRect>({viewport}).set<ScrollContainer>({.smooth = false}).set<plum::ScrollState>({.content = content, .viewport = viewport});
  }

  void press(Key key, plum::KeyModifiers modifiers = {}, KeyAction action = KeyAction::Press) {
    plum::updateWorldTransforms(root);
    const std::vector<plum::InputEvent> events{KeyEvent{key, action, modifiers}};
    scrolling.update(root, {}, focus.focused(), events);
    focus.update(root, events, nullptr);
  }

  flecs::world world;
  flecs::entity root;
  plum::FocusManager focus;
  plum::ScrollInteraction scrolling;
};

TEST_F(DirectionalFocusTest, ArrowsGoThroughAGridWithoutWrapping) {
  const std::vector<flecs::entity> cells = grid(root);
  focus.focus(cells[4]);
  press(Key::Right);
  EXPECT_EQ(focus.focused(), cells[5]);
  press(Key::Right);
  EXPECT_EQ(focus.focused(), cells[5]);  // the edge
  press(Key::Down);
  EXPECT_EQ(focus.focused(), cells[8]);
  press(Key::Left);
  EXPECT_EQ(focus.focused(), cells[7]);
  press(Key::Up, {}, KeyAction::Repeat);
  EXPECT_EQ(focus.focused(), cells[4]);
}

TEST_F(DirectionalFocusTest, IsOffUnlessAskedForAndLeavesShortcutsAlone) {
  const std::vector<flecs::entity> cells = grid(root);
  focus.focus(cells[4]);
  press(Key::Right, {.shift = true});
  press(Key::Right, {.alt = true});
  EXPECT_EQ(focus.focused(), cells[4]);
  world.set<plum::FocusNavigation>({});
  press(Key::Right);
  EXPECT_EQ(focus.focused(), cells[4]);
  EXPECT_TRUE(focus.moveFocus(root, FocusDirection::Right));  // from code all the same
  EXPECT_EQ(focus.focused(), cells[5]);
}

TEST_F(DirectionalFocusTest, WithNothingFocusedTheFirstVisibleControlTakesIt) {
  const std::vector<flecs::entity> cells = grid(root);
  cells[0].add<plum::Hidden>();
  press(Key::Down);
  EXPECT_EQ(focus.focused(), cells[1]);
}

TEST_F(DirectionalFocusTest, HiddenAndOutOfTabOrderControlsAreSkipped) {
  const std::vector<flecs::entity> cells = grid(root);
  cells[1].add<plum::Hidden>();
  cells[4].add<plum::OutOfTabOrder>();
  cells[5].remove<Focusable>();  // what a disabled control loses
  focus.focus(cells[0]);
  press(Key::Right);
  EXPECT_EQ(focus.focused(), cells[2]);
  focus.focus(cells[3]);
  press(Key::Right);
  EXPECT_EQ(focus.focused(), cells[7]);  // none left level with it: the nearest that way
}

TEST_F(DirectionalFocusTest, TurnedAndScaledControlsGoByWhereTheyAreDrawn) {
  // A quarter turn clockwise: the grid's rows run down the window, its columns to the left.
  const flecs::entity turned = world.entity().child_of(root).set<Transform2D>(
      {.position = {400, 100}, .rotation = glm::radians(90.0F), .scale = glm::vec2{2.0F}});
  const std::vector<flecs::entity> cells = grid(turned);
  focus.focus(cells[4]);
  press(Key::Down);
  EXPECT_EQ(focus.focused(), cells[5]);
  press(Key::Left);
  EXPECT_EQ(focus.focused(), cells[8]);
  press(Key::Up);
  EXPECT_EQ(focus.focused(), cells[7]);
  press(Key::Right);
  EXPECT_EQ(focus.focused(), cells[4]);
}

TEST_F(DirectionalFocusTest, AControlThatUsesTheArrowKeepsIt) {
  const std::vector<flecs::entity> cells = grid(root);
  cells[4].observe<plum::KeyInput>([](plum::KeyInput& input) { input.handled = input.event.key == Key::Right; });
  focus.focus(cells[4]);
  press(Key::Right);
  EXPECT_EQ(focus.focused(), cells[4]);
  press(Key::Down);
  EXPECT_EQ(focus.focused(), cells[7]);
  cells[7].add<plum::AcceptsText>();  // its caret goes by them
  press(Key::Up);
  EXPECT_EQ(focus.focused(), cells[7]);
}

TEST_F(DirectionalFocusTest, AModalKeepsTheFocusInside) {
  const std::vector<flecs::entity> cells = grid(root);
  const flecs::entity dialog = world.entity().child_of(root).set<Transform2D>({.position = {0, 200}}).add<plum::StackingContext>().add<plum::Modal>();
  const flecs::entity upper = control(dialog, {0, 0});
  const flecs::entity lower = control(dialog, {0, 40});
  press(Key::Down);
  EXPECT_EQ(focus.focused(), lower);  // it opened with the focus on the first
  press(Key::Up);
  press(Key::Up);
  EXPECT_EQ(focus.focused(), upper);
}

TEST_F(DirectionalFocusTest, AListShowsTheControlItGoesToAndIsLeftAtItsEnd) {
  const flecs::entity rows = list({0, 0}, {100, 60}, {100, 160});
  const flecs::entity first = control(rows, {0, 0});
  const flecs::entity second = control(rows, {0, 40});
  const flecs::entity last = control(rows, {0, 120});
  const flecs::entity below = control(root, {0, 70});  // nearer than the last row, but outside
  focus.focus(first);
  press(Key::Down);
  EXPECT_EQ(focus.focused(), second);
  press(Key::Down);
  EXPECT_EQ(focus.focused(), last);
  scrolling.update(root, {}, focus.focused());
  EXPECT_FLOAT_EQ(rows.get<plum::ScrollState>().offset.y, 80.0F);  // its bottom edge at 140
  press(Key::Down);  // no row left: the list goes to its end
  EXPECT_EQ(focus.focused(), last);
  EXPECT_FLOAT_EQ(rows.get<plum::ScrollState>().offset.y, 100.0F);
  for (const flecs::entity row : {first, second, last}) {  // where layout puts them then
    row.ensure<Transform2D>().position.y -= 100.0F;
  }
  press(Key::Down);
  EXPECT_EQ(focus.focused(), below);
}

TEST_F(DirectionalFocusTest, ControlsScrolledAwayInAnotherListAreNotNextToAnything) {
  const flecs::entity rows = list({100, 0}, {100, 60}, {100, 500});
  const flecs::entity shown = control(rows, {0, 0});
  control(rows, {0, 400});
  const flecs::entity beside = control(root, {0, 400});
  focus.focus(beside);
  press(Key::Right);  // level with it lies only a row nobody can see
  EXPECT_EQ(focus.focused(), beside);
  press(Key::Up);
  EXPECT_EQ(focus.focused(), shown);
}

TEST_F(DirectionalFocusTest, WithoutAnyControlTheArrowsScrollWhatIsUnderThePointer) {
  const flecs::entity text = list({0, 0}, {100, 60}, {100, 400});
  plum::updateWorldTransforms(root);
  const std::vector<plum::InputEvent> down{KeyEvent{Key::Down}};
  scrolling.update(root, {.position = {10, 10}, .inside = true}, focus.focused(), down);
  EXPECT_FLOAT_EQ(text.get<plum::ScrollState>().offset.y, 48.0F);
}

TEST_F(DirectionalFocusTest, ArrowsScrollOnlyOnceInAContainer) {
  const flecs::entity rows = list({0, 0}, {100, 60}, {100, 400});
  focus.focus(control(rows, {0, 0}));
  press(Key::Down);
  EXPECT_FLOAT_EQ(rows.get<plum::ScrollState>().offset.y, 48.0F);
}

}  // namespace
