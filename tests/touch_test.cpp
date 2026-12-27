// SPDX-License-Identifier: MPL-2.0
// Fingers (PointerState::touch): what is a tap, a drag or a swipe that scrolls.
#include <cmath>
#include <vector>

#include "plum/ecs/interaction.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/widgets.hpp"
#include "ui_fixture.hpp"

namespace {

using namespace plum;  // NOLINT(google-build-using-namespace)

// A list of 200 x 200 at (100, 100) with 20 rows of 50 in it, in frames of 1/60 s.
class TouchTest : public plum::testing_support::UiFixture {
 protected:
  static constexpr double kFrame = 1.0 / 60.0;

  TouchTest() {
    list = spawn(root, Transform2D{.position = {100, 100}},
                 LayoutContainer{.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch},
                 LayoutItem{SizeRule::fixed(200), SizeRule::fixed(200)}, ScrollContainer{});
    for (int i = 0; i < 20; ++i) {
      rows.push_back(spawn(list, LayoutItem{.width = SizeRule::grow(), .height = SizeRule::fixed(50), .shrink = 0}, BoxVisual{}, Interactive{}));
      rows.back().observe<Click>([this](Click&) { ++clicks; });
    }
    touch({0, 0}, false);
  }

  void touch(glm::vec2 at, bool down) {
    ui.update(root, {.pointer = {.position = at, .primaryDown = down, .inside = true, .touch = true}, .seconds = now}, renderer);
    now += kFrame;
  }
  void cancel(glm::vec2 at) {
    ui.update(root, {.pointer = {.position = at, .inside = true, .touch = true, .buttonEvents = {{.down = false, .position = at, .cancelled = true}}}, .seconds = now}, renderer);
    now += kFrame;
  }
  void two(glm::vec2 first, glm::vec2 second) {
    ui.update(root, {.pointer = {.position = first, .primaryDown = true, .inside = true, .touch = true, .secondFinger = second}, .seconds = now}, renderer);
    now += kFrame;
  }
  // 300 x 200 at `at`, zooming and panning by 1:1 as the guide says.
  flecs::entity makeCanvas(glm::vec2 at) {
    const flecs::entity canvas = spawn(root, Transform2D{.position = at}, BoxVisual{.size = {300, 200}, .pivot = {0, 0}}, Interactive{}, TakesWheel{});
    canvas.observe<WheelTurned>([this](WheelTurned& wheel) {
      (wheel.modifiers.control ? zoomed : panned).push_back(wheel);
    });
    canvas.observe<Click>([this](Click&) { ++clicks; });
    touch({0, 0}, false);
    return canvas;
  }
  void rest(glm::vec2 at, bool down, double seconds) {
    for (double t = 0.0; t < seconds; t += kFrame) {
      touch(at, down);
    }
  }
  // From `from` by `step` a frame.
  glm::vec2 swipe(glm::vec2 from, glm::vec2 step, int frames) {
    touch(from, true);
    for (int i = 1; i <= frames; ++i) {
      touch(from + (step * static_cast<float>(i)), true);
    }
    return from + (step * static_cast<float>(frames));
  }
  static glm::vec2 offset(flecs::entity e) { return e.get<ScrollState>().offset; }

  double now{1.0};
  int clicks{0};
  std::vector<WheelTurned> zoomed;
  std::vector<WheelTurned> panned;
  flecs::entity list;
  std::vector<flecs::entity> rows;
};

TEST_F(TouchTest, ATapClicksAndLeavesNothingHovered) {
  touch({150, 120}, true);
  EXPECT_FALSE(rows[0].has<Pressed>());  // it may still become a swipe
  EXPECT_TRUE(rows[0].has<Hovered>());
  touch({152, 123}, true);
  touch({152, 123}, false);
  EXPECT_EQ(clicks, 1);
  touch({152, 123}, false);
  EXPECT_FALSE(rows[0].has<Hovered>());
  EXPECT_EQ(offset(list).y, 0.0F);
}

TEST_F(TouchTest, ATapShorterThanAFrameClicks) {
  const glm::vec2 at{150, 120};
  ui.update(root, {.pointer = {.position = at, .inside = true, .touch = true, .buttonEvents = {{true, at}, {false, at}}}, .seconds = now}, renderer);
  EXPECT_EQ(clicks, 1);
}

TEST_F(TouchTest, ASlowSwipeMovesTheContentWithTheFinger) {
  touch({150, 250}, true);
  for (int i = 1; i <= 40; ++i) {
    touch({150, 250.0F - static_cast<float>(i)}, true);
    EXPECT_NEAR(offset(list).y, std::max(0.0F, static_cast<float>(i) - 8.0F), 0.01F) << i;
    EXPECT_FALSE(rows[2].has<Pressed>());
  }
  rest({150, 210}, true, 0.2);
  rest({150, 210}, false, 0.5);
  EXPECT_NEAR(offset(list).y, 32.0F, 0.01F);  // it rested before it left: no glide
  EXPECT_EQ(clicks, 0);
}

TEST_F(TouchTest, ASwipeLetGoGlidesOnAndSlowsDown) {
  const glm::vec2 end = swipe({150, 280}, {0, -10}, 8);  // 600 px/s
  const float before = offset(list).y;
  touch(end, false);
  touch(end, false);
  const float first = offset(list).y - before;
  EXPECT_GT(first, 5.0F);
  EXPECT_LT(first, 11.0F);
  rest(end, false, 0.5);
  const float there = offset(list).y;
  touch(end, false);
  EXPECT_LT(offset(list).y - there, first * 0.5F);
  rest(end, false, 3.0);
  EXPECT_FALSE(ui.scrolling().draggingBar().is_valid());
  const float stopped = offset(list).y;
  touch(end, false);
  EXPECT_EQ(offset(list).y, stopped);
  EXPECT_GT(stopped - before, 120.0F);
  EXPECT_LT(stopped - before, 210.0F);
  EXPECT_EQ(clicks, 0);
}

TEST_F(TouchTest, TheGlideAsksForFramesAndEndsAtTheEnd) {
  const glm::vec2 end = swipe({150, 280}, {0, -20}, 8);
  touch(end, false);
  (void)UiSystem::nextFrameIn(world);
  touch(end, false);
  EXPECT_EQ(UiSystem::nextFrameIn(world), 0.0F);
  for (int i = 0; i < 6; ++i) {
    touch(swipe({150, 280}, {0, -20}, 8), false);
  }
  rest(end, false, 1.0);
  EXPECT_EQ(offset(list).y, 800.0F);
  (void)UiSystem::nextFrameIn(world);
  touch(end, false);
  EXPECT_GT(UiSystem::nextFrameIn(world), 0.0F);
}

TEST_F(TouchTest, AFingerThatStopsAGlideDoesNotClick) {
  touch(swipe({150, 280}, {0, -10}, 8), false);
  touch({150, 200}, false);
  touch({150, 200}, true);
  const float caught = offset(list).y;
  touch({150, 200}, true);
  touch({150, 200}, false);
  rest({150, 200}, false, 0.2);
  EXPECT_EQ(offset(list).y, caught);
  EXPECT_EQ(clicks, 0);
  touch({150, 200}, true);  // the next tap does
  touch({150, 200}, false);
  EXPECT_EQ(clicks, 1);
}

TEST_F(TouchTest, ACancelledTouchNeitherClicksNorGlides) {
  touch({150, 120}, true);
  cancel({150, 120});
  EXPECT_EQ(clicks, 0);
  cancel(swipe({150, 280}, {0, -10}, 8));
  const float there = offset(list).y;
  rest({150, 200}, false, 0.2);
  EXPECT_EQ(offset(list).y, there);
  // Where nothing scrolls it was pressed at once.
  const flecs::entity box = spawn(root, Transform2D{.position = {500, 100}}, BoxVisual{.size = {50, 50}, .pivot = {0, 0}}, Interactive{});
  box.observe<Click>([this](Click&) { ++clicks; });
  touch({510, 110}, true);
  EXPECT_TRUE(box.has<Pressed>());
  cancel({510, 110});
  EXPECT_FALSE(box.has<Pressed>());
  EXPECT_EQ(clicks, 0);
}

TEST_F(TouchTest, WhatFollowsThePointerIsDraggedAtOnce) {
  rows[1].add<TracksPointer>();
  std::vector<glm::vec2> held;
  rows[1].observe<PointerHeld>([&](PointerHeld& h) { held.push_back(h.position); });
  touch(swipe({150, 170}, {0, -5}, 4), false);
  ASSERT_GE(held.size(), 5U);
  EXPECT_EQ(held.front(), glm::vec2(150, 170));
  EXPECT_EQ(held.back(), glm::vec2(150, 150));
  EXPECT_EQ(offset(list).y, 0.0F);
}

// As the rows of trees do.
TEST_F(TouchTest, ARowThatDragsOnlyAfterRestingLetsASwipeScroll) {
  compose(rows[1], TracksPointer{}, detail::FingerDrags{.horizontal = false, .vertical = false});
  int held = 0;
  rows[1].observe<PointerHeld>([&](PointerHeld&) { ++held; });
  rest(swipe({150, 170}, {0, -4}, 5), true, 0.5);
  touch({150, 150}, false);
  EXPECT_EQ(held, 0);
  EXPECT_NEAR(offset(list).y, 12.0F, 0.01F);
  rest({150, 150}, true, 0.45);
  EXPECT_GT(held, 0);
}

TEST_F(TouchTest, ADraggableIsDraggedSidewaysOrAfterResting) {
  const flecs::entity knob = spawn(rows[1], Floating{}, Transform2D{}, BoxVisual{.size = {40, 40}, .pivot = {0, 0}}, Interactive{}, Draggable{});
  touch({0, 0}, false);
  touch(swipe({110, 170}, {0, -5}, 4), false);
  EXPECT_EQ(knob.get<Transform2D>().position, glm::vec2(0, 0));
  EXPECT_GT(offset(list).y, 0.0F);
  rest({0, 0}, false, 3.0);
  list.ensure<ScrollState>().offset.y = 0.0F;
  touch({0, 0}, false);

  touch(swipe({110, 170}, {5, 0}, 4), false);  // the list does not scroll that way
  EXPECT_EQ(knob.get<Transform2D>().position, glm::vec2(20, 0));
  EXPECT_EQ(offset(list).y, 0.0F);

  rest({130, 170}, true, 0.45);
  EXPECT_TRUE(knob.has<Pressed>());
  touch({130, 160}, true);
  touch({130, 160}, false);
  EXPECT_EQ(knob.get<Transform2D>().position, glm::vec2(20, -10));
  EXPECT_EQ(offset(list).y, 0.0F);
}

TEST_F(TouchTest, ATurnedListScrollsAlongItsOwnAxis) {
  list.ensure<Transform2D>().rotation = glm::radians(90.0F);  // its rows go to the left
  list.modified<Transform2D>();
  touch({0, 0}, false);
  touch(swipe({50, 200}, {4, 0}, 7), true);  // 28 to the right: towards its start
  const glm::vec2 end = {78, 200};
  touch(end, false);
  rest(end, false, 3.0);
  EXPECT_GT(offset(list).y, 20.0F);
  const float there = offset(list).y;
  rest(swipe({50, 200}, {0, 4}, 7), false, 1.0);  // across it
  EXPECT_EQ(offset(list).y, there);
}

TEST_F(TouchTest, OneInsideAnotherScrollsUntilItsEndAndThenTheOuterOne) {
  const flecs::entity inner = spawn(rows[0], Floating{}, Transform2D{}, LayoutContainer{.direction = LayoutDirection::Column},
                                    LayoutItem{SizeRule::fixed(200), SizeRule::fixed(100)}, ScrollContainer{});
  spawn(inner, LayoutItem{.width = SizeRule::fixed(10), .height = SizeRule::fixed(130), .shrink = 0});
  touch({0, 0}, false);
  rest(swipe({150, 190}, {0, -4}, 15), true, 0.2);
  EXPECT_EQ(offset(inner).y, 30.0F);
  EXPECT_EQ(offset(list).y, 0.0F);  // one swipe scrolls one thing
  touch({150, 130}, false);
  rest(swipe({150, 190}, {0, -4}, 5), true, 0.2);
  EXPECT_EQ(offset(inner).y, 30.0F);
  EXPECT_NEAR(offset(list).y, 12.0F, 0.01F);
}

TEST_F(TouchTest, TheScrollbarsThumbIsDraggedAndBesideItASwipeScrolls) {
  touch({294, 110}, true);  // on the thumb
  touch({294, 130}, true);
  EXPECT_EQ(ui.scrolling().draggingBar(), list);
  EXPECT_GT(offset(list).y, 50.0F);
  touch({294, 110}, true);
  touch({294, 110}, false);
  ASSERT_NEAR(offset(list).y, 0.0F, 0.01F);
  rest(swipe({294, 270}, {0, -4}, 5), true, 0.2);
  EXPECT_NEAR(offset(list).y, 12.0F, 0.01F);
}

TEST_F(TouchTest, NothingBehindAModalScrolls) {
  spawn(root, Transform2D{.position = {500, 400}}, BoxVisual{.size = {100, 100}, .pivot = {0, 0}}, Interactive{}, Modal{});
  touch({0, 0}, false);
  touch(swipe({150, 280}, {0, -10}, 8), false);
  rest({150, 200}, false, 0.2);
  EXPECT_EQ(offset(list).y, 0.0F);
}

TEST_F(TouchTest, ASwipeOverASliderScrollsUpAndDownAndSlidesSideways) {
  rows[1].set<LayoutContainer>({.align = LayoutAlign::Center});
  const flecs::entity slider = spawn(rows[1], LayoutItem{SizeRule::fixed(150), SizeRule::fixed(6)}, Slider{});
  touch({0, 0}, false);
  touch({0, 0}, false);
  const glm::vec2 knob = center(slider);  // 0.5
  touch(swipe(knob, {0, -5}, 4), true);
  EXPECT_EQ(slider.get<Slider>().value, 0.5F);
  EXPECT_GT(offset(list).y, 0.0F);
  rest(knob, false, 3.0);
  list.ensure<ScrollState>().offset.y = 0.0F;
  touch({0, 0}, false);
  ASSERT_EQ(center(slider), knob);
  touch(swipe(knob, {15, 0}, 4), false);
  EXPECT_GT(slider.get<Slider>().value, 0.7F);
}

TEST_F(TouchTest, TwoFingersZoomACanvasAboutThePointBetweenThem) {
  const flecs::entity canvas = makeCanvas({400, 100});
  canvas.ensure<Transform2D>().rotation = glm::radians(90.0F);  // from x 200 to 400
  canvas.modified<Transform2D>();
  touch({0, 0}, false);
  touch({260, 200}, true);
  two({260, 200}, {340, 200});  // 80 apart
  two({258, 200}, {342, 200});  // no more than fingers that rest
  EXPECT_TRUE(zoomed.empty());
  float steps = 0.0F;
  for (int i = 1; i <= 10; ++i) {
    two({260.0F - (5.0F * static_cast<float>(i)), 200}, {340.0F + (5.0F * static_cast<float>(i)), 200});
  }
  ASSERT_FALSE(zoomed.empty());
  for (const WheelTurned& wheel : zoomed) {
    steps += wheel.steps.y;
  }
  EXPECT_NEAR(std::pow(1.25F, steps), 180.0F / 88.0F, 0.01F);  // from where they began to spread
  EXPECT_EQ(zoomed.back().position, glm::vec2(300, 200));
  EXPECT_NEAR(zoomed.back().local.x, 100.0F, 0.01F);  // along the turned canvas
  EXPECT_NEAR(zoomed.back().local.y, 100.0F, 0.01F);
  EXPECT_TRUE(panned.empty());
  EXPECT_FALSE(canvas.has<Hovered>());

  zoomed.clear();
  two({250, 200}, {350, 200});
  EXPECT_LT(zoomed.at(0).steps.y, 0.0F);
  touch({250, 200}, true);  // one lifts: the other does nothing more
  touch({300, 200}, true);
  touch({300, 200}, false);
  EXPECT_EQ(clicks, 0);
  EXPECT_EQ(zoomed.size(), 1U);
}

TEST_F(TouchTest, TwoFingersPanACanvasOrScrollAList) {
  makeCanvas({400, 100});
  touch({450, 150}, true);
  float moved = 0.0F;
  for (int i = 0; i <= 10; ++i) {
    const glm::vec2 by{0, 5.0F * static_cast<float>(i)};
    two(glm::vec2{450, 150} + by, glm::vec2{500, 150} + by);
  }
  for (const WheelTurned& wheel : panned) {
    moved += wheel.steps.y * 48.0F;
  }
  EXPECT_NEAR(moved, 42.0F, 0.01F);  // 50, less the 8 that decided it
  EXPECT_TRUE(zoomed.empty());
  touch({450, 200}, false);

  touch({150, 280}, true);
  for (int i = 0; i <= 10; ++i) {
    const glm::vec2 by{0, -5.0F * static_cast<float>(i)};
    two(glm::vec2{150, 280} + by, glm::vec2{200, 280} + by);
  }
  touch({150, 230}, false);
  rest({150, 230}, false, 1.0);
  EXPECT_NEAR(offset(list).y, 42.0F, 0.5F);
  const float there = offset(list).y;
  touch({150, 200}, true);
  for (int i = 0; i <= 10; ++i) {  // spreading over what does not zoom
    two({150, 200}, {200.0F + (5.0F * static_cast<float>(i)), 200});
  }
  EXPECT_LT(std::abs(offset(list).x), 0.01F);
  EXPECT_EQ(offset(list).y, there);
  EXPECT_EQ(clicks, 0);
}

TEST_F(TouchTest, ASecondFingerEndsThePressOfTheFirst) {
  const flecs::entity canvas = makeCanvas({400, 100});
  const flecs::entity node = spawn(canvas, Transform2D{.position = {50, 50}}, BoxVisual{.size = {40, 40}, .pivot = {0, 0}}, Interactive{}, Draggable{});
  touch({0, 0}, false);
  touch({460, 160}, true);
  touch({480, 160}, true);
  ASSERT_TRUE(node.has<Dragging>());
  two({480, 160}, {560, 160});
  EXPECT_FALSE(node.has<Dragging>());
  EXPECT_FALSE(node.has<Pressed>());
  const glm::vec2 there = node.get<Transform2D>().position;
  two({450, 160}, {590, 160});
  EXPECT_EQ(node.get<Transform2D>().position, there);
  // Both at once: nobody hears of a press.
  touch({450, 160}, false);
  int presses = 0;
  root.observe<UserAction>([&presses] { ++presses; });
  two({480, 160}, {560, 160});
  touch({480, 160}, false);
  EXPECT_EQ(presses, 0);
  EXPECT_EQ(clicks, 0);
  // While a list scrolls: it does not glide on.
  two(swipe({150, 280}, {0, -10}, 5), {200, 280});
  const float scrolled = offset(list).y;
  EXPECT_GT(scrolled, 0.0F);
  touch({150, 230}, false);
  rest({150, 230}, false, 0.3);
  EXPECT_EQ(offset(list).y, scrolled);
}

TEST_F(TouchTest, RestingOpensAContextMenuAndLiftingChoosesNothing) {
  list.ensure<Transform2D>().rotation = glm::radians(90.0F);  // its rows go to the left, from x 100
  list.modified<Transform2D>();
  rows[1].set<ContextMenu>({.items = {{"Open"}, {"Delete"}}});
  int chosen = 0;
  rows[1].observe<MenuChosen>([&chosen](MenuChosen&) { ++chosen; });
  touch({0, 0}, false);
  const glm::vec2 at = center(rows[1]);
  ASSERT_NEAR(at.x, 25.0F, 0.01F);
  rest(at, true, 0.3);
  EXPECT_FALSE(rows[1].get<ContextMenuState>().open);
  rest(at, true, 0.1);
  ASSERT_TRUE(rows[1].get<ContextMenuState>().open);
  EXPECT_EQ(rows[1].get<ContextMenuState>().at, at);
  EXPECT_FALSE(rows[1].has<Pressed>());
  touch(at + glm::vec2(30, 20), true);  // onto the menu
  touch(at + glm::vec2(30, 20), false);
  touch({0, 0}, false);
  EXPECT_TRUE(rows[1].get<ContextMenuState>().open);
  EXPECT_EQ(chosen, 0);
  EXPECT_EQ(clicks, 0);
  // The next tap chooses.
  const flecs::entity popup = rows[1].get<ContextMenuState>().popup;
  flecs::entity item;
  popup.children([&item](flecs::entity e) {
    if (const auto* found = e.try_get<ContextMenuItem>(); found != nullptr && found->index == 1) {
      item = e;
    }
  });
  touch(center(item), true);
  touch(center(item), false);
  EXPECT_EQ(chosen, 1);
}

TEST_F(TouchTest, MovingBeforeTheTimeIsUpScrollsInsteadOfOpeningAMenu) {
  rows[1].set<ContextMenu>({.items = {{"Open"}}});
  touch({0, 0}, false);
  rest(swipe({150, 170}, {0, -4}, 5), true, 0.6);
  EXPECT_FALSE(rows[1].get<ContextMenuState>().open);
  EXPECT_NEAR(offset(list).y, 12.0F, 0.01F);
}

// Where nothing scrolls the press comes at once.
TEST_F(TouchTest, RestingWhereNothingScrollsCancelsThePressForAMenu) {
  const flecs::entity card = spawn(root, Transform2D{.position = {500, 100}}, BoxVisual{.size = {100, 100}, .pivot = {0, 0}}, Interactive{}, Draggable{});
  card.observe<Click>([this](Click&) { ++clicks; });
  int asked = 0;
  bool handles = true;
  card.observe<ContextRequested>([&](ContextRequested& request) {
    ++asked;
    request.handled = handles;
  });
  touch({0, 0}, false);
  rest({550, 150}, true, 0.3);
  EXPECT_TRUE(card.has<Pressed>());
  rest({550, 150}, true, 0.3);
  EXPECT_EQ(asked, 1);
  EXPECT_FALSE(card.has<Pressed>());
  touch({580, 150}, true);
  touch({580, 150}, false);
  EXPECT_EQ(card.get<Transform2D>().position, glm::vec2(500, 100));
  EXPECT_EQ(clicks, 0);
  // Asked, but nothing opens: the press goes on.
  handles = false;
  rest({550, 150}, true, 0.6);
  EXPECT_EQ(asked, 2);
  EXPECT_TRUE(card.has<Pressed>());
  touch({570, 150}, true);
  touch({570, 150}, false);
  EXPECT_EQ(card.get<Transform2D>().position, glm::vec2(520, 100));
  // Dragged, then held still: no menu.
  touch({570, 150}, true);
  rest({590, 150}, true, 0.6);
  touch({590, 150}, false);
  EXPECT_EQ(asked, 2);
}

// Holding a slider's knob is part of sliding.
TEST_F(TouchTest, RestingOnWhatFollowsThePointerAsksForNoMenu) {
  int asked = 0;
  root.observe<ContextRequested>([&asked](ContextRequested&) { ++asked; });
  const flecs::entity slider = spawn(root, Transform2D{.position = {500, 100}}, BoxVisual{.size = {100, 20}, .pivot = {0, 0}}, Interactive{}, TracksPointer{});
  touch({0, 0}, false);
  rest({550, 110}, true, 0.6);
  EXPECT_TRUE(slider.has<Pressed>());
  EXPECT_EQ(asked, 0);
}

TEST_F(TouchTest, TheMouseIsLeftAlone) {
  frame({.position = {150, 250}, .primaryDown = true}, {}, 1.0F);
  EXPECT_TRUE(rows[2].has<Pressed>() || rows[3].has<Pressed>());
  frame({.position = {150, 200}, .primaryDown = true}, {}, 1.1F);
  EXPECT_EQ(offset(list).y, 0.0F);
}

}  // namespace
