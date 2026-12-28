// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#include "plum/ecs/animation.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/text/font_face.hpp"
#include "plum/text/slug_font_data.hpp"
#include "ui_fixture.hpp"
#include "test_paths.hpp"

namespace {

using plum::LayoutContainer;
using plum::LayoutItem;
using plum::SizeRule;
using plum::Transform2D;
using ::testing::Return;

class UiSystemTest : public plum::testing_support::UiFixture {
 protected:
  // A column at `position` holding one fixed 40 x 20 box.
  flecs::entity window(flecs::entity parent, glm::vec2 position) {
    const flecs::entity w = world.entity().child_of(parent)
                                .set<Transform2D>({.position = position})
                                .set<LayoutContainer>({.padding = {5, 5, 5, 5}})
                                .set<LayoutItem>({});  // fit its content, as makeWindow does
    box(w);
    return w;
  }
  flecs::entity box(flecs::entity parent) {
    return world.entity().child_of(parent).set<plum::BoxVisual>({.color = {1, 1, 1, 1}})
        .set<LayoutItem>({SizeRule::fixed(40), SizeRule::fixed(20)});
  }
  static bool contains(const std::vector<flecs::entity>& list, flecs::entity e) {
    return std::ranges::find(list, e) != list.end();
  }
};

TEST_F(UiSystemTest, FindsLayoutRootsWithoutBeingTold) {
  const flecs::entity a = window(root, {10, 10});
  const flecs::entity b = window(root, {200, 10});
  // A container inside a plain (not laid out by anyone) entity is a root of its own.
  const flecs::entity holder = world.entity().child_of(root).set<Transform2D>({});
  const flecs::entity nested = window(holder, {0, 0});
  // A Floating container inside a window is laid out on its own too.
  const flecs::entity overlay = window(a, {0, 0}).add<plum::Floating>();
  const flecs::entity hidden = window(root, {0, 0}).add<plum::Hidden>();
  const flecs::entity elsewhere = window(world.entity().set<Transform2D>({}), {0, 0});

  const std::vector<flecs::entity> roots = plum::layoutRoots(root);
  EXPECT_TRUE(contains(roots, a));
  EXPECT_TRUE(contains(roots, b));
  EXPECT_TRUE(contains(roots, nested));
  EXPECT_TRUE(contains(roots, overlay));
  EXPECT_FALSE(contains(roots, hidden));
  EXPECT_FALSE(contains(roots, elsewhere));  // not under the root
  EXPECT_EQ(roots.size(), 4U);
}

TEST_F(UiSystemTest, UpdateLaysOutEveryWindowAndPlacesItInTheWorld) {
  const flecs::entity a = window(root, {10, 10});
  const flecs::entity b = window(root, {200, 10});
  ui.update(root, {}, renderer);
  for (const flecs::entity w : {a, b}) {
    ASSERT_TRUE(w.has<plum::LayoutRect>());
    EXPECT_EQ(w.get<plum::LayoutRect>().size, glm::vec2(50, 30));
  }
  // World transforms are up to date in the same frame: the box sits inside the padding.
  flecs::entity inside;
  b.children([&](flecs::entity c) { inside = c; });
  EXPECT_EQ(glm::vec2(inside.get<plum::WorldTransform2D>().matrix[2]), glm::vec2(205, 15));
}

TEST_F(UiSystemTest, GrowingRootsAndRootsWithoutRulesFillTheViewport) {
  const flecs::entity screen = window(root, {0, 0}).set<LayoutItem>({SizeRule::grow(), SizeRule::grow()});
  const flecs::entity bare = window(root, {0, 0}).remove<LayoutItem>();
  ui.update(root, {}, renderer);
  EXPECT_EQ(screen.get<plum::LayoutRect>().size, glm::vec2(800, 600));
  EXPECT_EQ(bare.get<plum::LayoutRect>().size, glm::vec2(800, 600));
}

TEST_F(UiSystemTest, AClickReachesAButtonThroughTheWholeFrame) {
  const flecs::entity w = window(root, {10, 10});
  const flecs::entity button = box(w).add<plum::Interactive>().add<plum::Focusable>();
  int clicks = 0;
  button.observe<plum::Click>([&](plum::Click&) { ++clicks; });
  ui.update(root, {}, renderer);  // first layout
  // The button is the second item: y = 5 + 20 + gap 0, so (30, 45) in the world.
  const glm::vec2 at{30, 45};
  ui.update(root, {.pointer = {.position = at, .primaryDown = true, .inside = true}}, renderer);
  EXPECT_TRUE(button.has<plum::Pressed>());
  EXPECT_EQ(ui.focus().focused(), button);
  ui.update(root, {.pointer = {.position = at, .inside = true}}, renderer);
  EXPECT_EQ(clicks, 1);
  // Keyboard activation goes through the same frame: Enter on the focused button.
  const plum::InputEvent enter = plum::KeyEvent{.key = plum::Key::Enter, .action = plum::KeyAction::Press};
  ui.update(root, {.pointer = {.position = at, .inside = true}, .events = {&enter, 1}}, renderer);
  EXPECT_EQ(clicks, 2);
}

TEST_F(UiSystemTest, AnimationsRunWithTheFrameTime) {
  float seen = -1.0F;
  world.entity().child_of(root).set<plum::Animated>(
      {.update = [&](flecs::entity, const plum::AnimationTime& time) { seen = static_cast<float>(time.seconds); }});
  ui.update(root, {.seconds = 2.5F}, renderer);
  EXPECT_EQ(seen, 2.5F);
}

TEST_F(UiSystemTest, AFieldAClickSetsMovesThereWithoutShowingTheNewValueFirst) {
  const flecs::entity w = window(root, {10, 10});
  const flecs::entity button = box(w).add<plum::Interactive>();
  // A free-standing marker that slides to wherever the click handler puts it.
  const flecs::entity marker = world.entity().child_of(root).set<Transform2D>({.position = {0, 0}});
  const plum::AnimatedField position = plum::field(&Transform2D::position);
  plum::animate(marker, plum::Transition{.field = position, .seconds = 1.0F, .ease = plum::ease::linear});
  button.observe<plum::Click>([marker](plum::Click&) { marker.ensure<Transform2D>().position = {100, 0}; });
  ui.update(root, {.seconds = 0.0F}, renderer);
  const glm::vec2 at{30, 45};
  ui.update(root, {.pointer = {.position = at, .primaryDown = true, .inside = true}, .seconds = 1.0F}, renderer);
  ui.update(root, {.pointer = {.position = at, .inside = true}, .seconds = 2.0F}, renderer);  // the click
  // This frame draws the marker where it was, and the world transform agrees.
  EXPECT_EQ(marker.get<Transform2D>().position, glm::vec2(0, 0));
  EXPECT_EQ(glm::vec2(marker.get<plum::WorldTransform2D>().matrix[2]), glm::vec2(0, 0));
  EXPECT_EQ(plum::UiSystem::nextFrameIn(world), 0.0F);
  ui.update(root, {.pointer = {.position = at, .inside = true}, .seconds = 2.5F}, renderer);
  EXPECT_EQ(marker.get<Transform2D>().position, glm::vec2(50, 0));
  EXPECT_EQ(glm::vec2(marker.get<plum::WorldTransform2D>().matrix[2]), glm::vec2(50, 0));
}

TEST_F(UiSystemTest, DrawSubmitsTheScene) {
  window(root, {10, 10});
  int boxes = 0;
  ON_CALL(renderer, drawBox(::testing::_)).WillByDefault([&](const plum::Box&) { ++boxes; });
  ui.update(root, {}, renderer);
  ui.draw(root, renderer);
  EXPECT_EQ(boxes, 1);
}

}  // namespace

namespace {

// On-demand frames: what asks for the next frame.
class FrameDemandTest : public UiSystemTest {
 protected:
  float next(float seconds = 0.0F) {
    ui.update(root, {.seconds = seconds}, renderer);
    return plum::UiSystem::nextFrameIn(world);
  }
};

TEST_F(FrameDemandTest, NothingMovingAsksForNothing) {
  window(root, {10, 10});
  EXPECT_TRUE(std::isinf(next()));
}

TEST_F(FrameDemandTest, AnimationsAskForFramesUnlessPausedOrHidden) {
  const flecs::entity moving = world.entity().child_of(root).set<plum::Animated>({[](flecs::entity, const plum::AnimationTime&) {}});
  EXPECT_EQ(next(), 0.0F);
  moving.ensure<plum::Animated>().paused = true;
  EXPECT_TRUE(std::isinf(next()));
  moving.ensure<plum::Animated>().paused = false;
  moving.add<plum::Hidden>();
  EXPECT_TRUE(std::isinf(next()));
}

TEST_F(FrameDemandTest, AnIndeterminateProgressBarAsksForFramesWhileShown) {
  const flecs::entity w = window(root, {10, 10});
  const flecs::entity bar = world.entity().child_of(w).set<plum::ProgressBar>({.indeterminate = true});
  (void)next();
  EXPECT_EQ(next(), 0.0F);
  bar.ensure<plum::ProgressBar>().indeterminate = false;
  EXPECT_TRUE(std::isinf(next()));
}

TEST_F(FrameDemandTest, AFocusedTextFieldAsksForItsNextBlink) {
  const flecs::entity w = window(root, {10, 10});
  // Text fields need font data to update (a real app always has a font).
  const auto font = std::make_shared<plum::SlugFont>(plum::FontFace{plum::testing_support::testAssets() / "fonts/Inter-Regular.ttf"});
  ON_CALL(renderer, font(::testing::_)).WillByDefault(Return(font));
  const flecs::entity field = world.entity().child_of(w).set<plum::TextField>({});
  (void)next(1.0F);
  EXPECT_TRUE(std::isinf(next(1.0F)));
  ui.focus().focus(field);
  const float in = next(1.2F);
  EXPECT_GT(in, 0.0F);
  EXPECT_LE(in, 0.5F);
}

TEST_F(FrameDemandTest, AToolTipAsksForTheEndOfItsDelay) {
  const flecs::entity w = window(root, {10, 10});
  flecs::entity box;
  w.children([&](flecs::entity c) { box = c.has<plum::BoxVisual>() ? c : box; });
  box.add<plum::Interactive>().set<plum::Tooltip>({.text = "hi", .delay = 0.5F});
  ui.update(root, {.pointer = {.position = {35, 25}, .inside = true}, .seconds = 0.0F}, renderer);
  ui.update(root, {.pointer = {.position = {35, 25}, .inside = true}, .seconds = 0.1F}, renderer);
  (void)plum::UiSystem::nextFrameIn(world);
  ui.update(root, {.pointer = {.position = {35, 25}, .inside = true}, .seconds = 0.2F}, renderer);
  EXPECT_NEAR(plum::UiSystem::nextFrameIn(world), 0.4F, 1e-4F);  // shown at 0.6
}

TEST_F(FrameDemandTest, CodeCanAskForAFrame) {
  plum::requestFrame(world, 2.0F);
  plum::requestFrame(world, 0.5F);
  EXPECT_EQ(plum::UiSystem::nextFrameIn(world), 0.5F);
  EXPECT_TRUE(std::isinf(plum::UiSystem::nextFrameIn(world)));  // taken
}

}  // namespace

namespace {

// Reusing layouts: roots are laid out again only when something they read changed.
class LayoutReuseTest : public UiSystemTest {
 protected:
  void SetUp() override {
    UiSystemTest::SetUp();
    a = window(root, {10, 10});
    b = window(root, {300, 10});
    label = world.entity().child_of(a).set<plum::TextVisual>({.text = "hi"});
    frame();
  }
  void frame() { ui.update(root, {}, renderer); }
  plum::LayoutCacheStats stats() { return world.get<plum::LayoutCacheStats>(); }
  // Roots laid out by the next frame.
  std::uint64_t laidOutByAFrame() {
    const std::uint64_t before = stats().laidOut;
    frame();
    return stats().laidOut - before;
  }
  flecs::entity firstBox(flecs::entity w) {
    flecs::entity found;
    w.children([&](flecs::entity c) { found = !found.is_valid() && c.has<plum::BoxVisual>() ? c : found; });
    return found;
  }

  flecs::entity a, b, label;
};

TEST_F(LayoutReuseTest, NothingChangedNothingIsLaidOut) {
  EXPECT_EQ(laidOutByAFrame(), 0U);
  EXPECT_EQ(laidOutByAFrame(), 0U);
  EXPECT_GE(stats().reused, 4U);
}

TEST_F(LayoutReuseTest, AValueChangedInPlaceLaysOutOnlyItsRoot) {
  firstBox(a).ensure<LayoutItem>().width = SizeRule::fixed(80);  // no modified(): still seen
  EXPECT_EQ(laidOutByAFrame(), 1U);
  EXPECT_EQ(a.get<plum::LayoutRect>().size.x, 90.0F);
  EXPECT_EQ(laidOutByAFrame(), 0U);
  label.ensure<plum::TextVisual>().text = "hello";
  EXPECT_EQ(laidOutByAFrame(), 1U);
}

TEST_F(LayoutReuseTest, ChildrenAddedHiddenRemovedOrReorderedLayOutAgain) {
  const flecs::entity extra = box(b);
  EXPECT_EQ(laidOutByAFrame(), 1U);
  EXPECT_EQ(b.get<plum::LayoutRect>().size.y, 50.0F);
  extra.add<plum::Hidden>();
  EXPECT_EQ(laidOutByAFrame(), 1U);
  EXPECT_EQ(b.get<plum::LayoutRect>().size.y, 30.0F);
  extra.remove<plum::Hidden>();
  EXPECT_EQ(laidOutByAFrame(), 1U);
  plum::placeBefore(extra, firstBox(b));
  EXPECT_EQ(laidOutByAFrame(), 1U);
  EXPECT_EQ(extra.get<Transform2D>().position.y, 5.0F);
  extra.destruct();
  EXPECT_EQ(laidOutByAFrame(), 1U);
  EXPECT_EQ(b.get<plum::LayoutRect>().size.y, 30.0F);
}

TEST_F(LayoutReuseTest, TheViewportAndScrollingLayOutAgain) {
  const flecs::entity screen = window(root, {0, 0}).set<LayoutItem>({SizeRule::grow(), SizeRule::grow()});
  frame();
  ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{640, 480}));
  EXPECT_EQ(laidOutByAFrame(), 3U);  // every root gets the new available size
  EXPECT_EQ(screen.get<plum::LayoutRect>().size, glm::vec2(640, 480));
  a.set<plum::ScrollContainer>({});
  a.ensure<LayoutItem>().height = SizeRule::fixed(20);
  frame();
  a.ensure<plum::ScrollState>().offset.y = 5;
  EXPECT_EQ(laidOutByAFrame(), 1U);
}

TEST_F(LayoutReuseTest, VerifyReportsAReusedLayoutThatIsWrong) {
  world.ensure<plum::LayoutCacheStats>().verify = true;
  world.ensure<plum::LayoutCacheStats>().quiet = true;  // provoked on purpose below
  frame();
  EXPECT_EQ(stats().mismatches, 0U);
  // Something layout owns, changed behind its back: a fresh layout differs.
  firstBox(a).ensure<Transform2D>().position = {99, 99};
  frame();
  EXPECT_EQ(stats().mismatches, 1U);
  EXPECT_EQ(firstBox(a).get<Transform2D>().position, glm::vec2(5, 5));  // and put right
}

// A popup opened or closed by a click or a key shows the change in that frame's drawing.
TEST_F(UiSystemTest, AResizeHandleAClickChangesShowsItInThatFrame) {
  const flecs::entity panel = window(root, {200, 200});
  const flecs::entity grip = world.entity().child_of(panel).set<plum::ResizeHandle>({.size = 12.0F});
  const flecs::entity button = plum::makeButton(root, "Larger grip");
  button.observe<plum::Click>([grip](plum::Click&) {
    grip.ensure<plum::ResizeHandle>().size = 20.0F;
    grip.modified<plum::ResizeHandle>();
  });
  frame();
  frame();
  ASSERT_EQ(grip.get<plum::BoxVisual>().size, glm::vec2{12.0F});
  click(center(button));
  EXPECT_EQ(grip.get<plum::BoxVisual>().size, glm::vec2{20.0F});
}

TEST_F(UiSystemTest, PopupsOpenAndCloseInTheFrameOfTheClickOrKey) {
  const flecs::entity w = window(root, {10, 10});
  const flecs::entity dropdown = world.entity().child_of(w)
                                     .set<LayoutItem>({SizeRule::fixed(120), SizeRule::fixed(24)})
                                     .set<plum::Dropdown>({.options = {"A", "B"}});
  const flecs::entity row = box(w).add<plum::Interactive>()
                                .set<plum::ContextMenu>({.items = {{.label = "Open"}, {.label = "Close"}}});
  const auto frame = [&](plum::PointerState pointer, std::vector<plum::InputEvent> events = {}) {
    pointer.inside = true;
    ui.update(root, {.pointer = pointer, .events = events}, renderer);
  };
  const auto placed = [](flecs::entity popup) {
    return popup.is_valid() && popup.is_alive() && popup.has<plum::LayoutRect>() &&
           popup.has<plum::WorldTransform2D>();
  };
  frame({});
  frame({});
  const glm::vec2 onDropdown = glm::vec2{dropdown.get<plum::WorldTransform2D>().matrix[2]} + glm::vec2{20, 12};
  frame({.position = onDropdown, .primaryDown = true});
  frame({.position = onDropdown});  // the click
  const flecs::entity list = dropdown.get<plum::DropdownState>().popup;
  EXPECT_TRUE(placed(list));  // laid out and placed for this frame's drawing
  const plum::KeyEvent escape{.key = plum::Key::Escape, .action = plum::KeyAction::Press};
  frame({.position = onDropdown}, {escape});
  EXPECT_FALSE(list.is_alive());  // gone in the same frame

  const glm::vec2 onRow = glm::vec2{row.get<plum::WorldTransform2D>().matrix[2]} + glm::vec2{10, 10};
  frame({.position = onRow, .secondaryPresses = {onRow}});
  const flecs::entity menu = row.get<plum::ContextMenuState>().popup;
  EXPECT_TRUE(placed(menu));
  frame({.position = onRow}, {escape});
  EXPECT_FALSE(menu.is_alive());
}

}  // namespace
