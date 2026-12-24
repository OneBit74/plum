// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <glm/gtc/constants.hpp>

#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "plum/core/ids.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/render/affine2d.hpp"
#include "mocks.hpp"

namespace {

using plum::LayoutContainer;
using plum::LayoutDirection;
using plum::LayoutItem;
using plum::ScrollContainer;
using plum::SizeRule;
using plum::Transform2D;
using ::testing::_;
using ::testing::NiceMock;

// A 200 x 100 vertical scroll list at (50, 50) with ten 40 px rows and 10 px gaps:
// content 10 * 40 + 9 * 10 = 490, so it scrolls 390 px.
class ScrollTest : public ::testing::Test {
 protected:
  void SetUp() override {
    plum::registerSceneComponents(world);
    plum::registerInteractionComponents(world);
    plum::registerLayoutComponents(world);
    plum::registerFocusComponents(world);
    plum::registerScrollComponents(world);
    root = world.entity().set<Transform2D>({}).set<LayoutContainer>({});
    list = world.entity()
               .child_of(root)
               .set<Transform2D>({})
               .set<LayoutContainer>({.direction = LayoutDirection::Column, .gap = 10})
               .set<LayoutItem>({SizeRule::fixed(200), SizeRule::fixed(100)})
               .set<ScrollContainer>({});
    root.set<LayoutContainer>({.padding = {50, 50, 0, 0}});
    for (int i = 0; i < 10; ++i) {
      rows.push_back(world.entity()
                         .child_of(list)
                         .set<Transform2D>({})
                         .set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(40)})
                         .set<plum::BoxVisual>({})
                         .add<plum::Interactive>()
                         .add<plum::Focusable>());
    }
  }

  // Records the clips the scene registers; ids count from 1 in registration order.
  std::vector<plum::Clip>& recordClips() {
    ON_CALL(renderer, addClip(_)).WillByDefault([this](const plum::Clip& clip) {
      clips.push_back(clip);
      return static_cast<plum::ClipId>(clips.size());
    });
    return clips;
  }
  [[nodiscard]] std::optional<plum::ClipShape> shapeOf(plum::ClipId id) const {
    return id == plum::kNoClipId ? std::nullopt : clips[plum::indexOf(id) - 1].shape;
  }
  std::vector<plum::Clip> clips;

  // One frame in the order the sandbox uses: scrolling first, then layout and transforms.
  void frame(glm::vec2 wheel = {0, 0}, glm::vec2 at = {150, 100}) {
    scroll.update(root, {.position = at, .inside = true, .wheel = wheel}, focus.focused());
    plum::updateLayout(root, {800, 600}, renderer);
    plum::updateWorldTransforms(root);
  }

  const plum::ScrollState& state() { return list.get<plum::ScrollState>(); }
  float rowY(int i) { return rows[static_cast<std::size_t>(i)].get<Transform2D>().position.y; }

  flecs::world world;
  NiceMock<plum::testing_support::MockRenderer> renderer;
  plum::ScrollInteraction scroll;
  plum::FocusManager focus;
  flecs::entity root;
  flecs::entity list;
  std::vector<flecs::entity> rows;
};

TEST_F(ScrollTest, LayoutRecordsContentAndShiftsChildrenByTheOffset) {
  frame();
  EXPECT_EQ(state().content, glm::vec2(200, 490));
  EXPECT_EQ(state().viewport, glm::vec2(200, 100));
  EXPECT_EQ(state().maxOffset(), glm::vec2(0, 390));
  EXPECT_EQ(rowY(1), 50.0F);

  list.ensure<plum::ScrollState>().offset.y = 30;
  frame();
  EXPECT_EQ(rowY(0), -30.0F);
  EXPECT_EQ(rowY(1), 20.0F);

  list.ensure<plum::ScrollState>().offset.y = 1000;  // clamped to the end
  frame();
  EXPECT_EQ(state().offset.y, 390.0F);
}

TEST_F(ScrollTest, ScrollIntoViewWaitsForTheLayoutThenRevealsTheEntityOnce) {
  plum::scrollIntoView(rows[7]);  // not laid out yet: asked again next frame
  frame();
  EXPECT_EQ(state().offset.y, 0.0F);
  EXPECT_TRUE(rows[7].has<plum::ScrollIntoView>());
  frame();
  EXPECT_EQ(state().offset.y, 290.0F);  // its bottom (7 * 50 + 40) at the view's bottom
  EXPECT_FALSE(rows[7].has<plum::ScrollIntoView>());
  plum::scrollIntoView(rows[1]);  // above the view: its top at the view's top
  frame();
  EXPECT_EQ(state().offset.y, 50.0F);
  plum::scrollIntoView(rows[2]);  // already in view: nothing moves
  frame();
  EXPECT_EQ(state().offset.y, 50.0F);
}

TEST_F(ScrollTest, WheelScrollsTheContainerUnderThePointer) {
  frame();
  frame({0, -1});  // one step down
  EXPECT_EQ(state().offset.y, 48.0F);
  frame({0, 2});   // two steps up: clamped at the top
  EXPECT_EQ(state().offset.y, 0.0F);
  frame({0, -1}, {600, 500});  // outside the list: nothing scrolls
  EXPECT_EQ(state().offset.y, 0.0F);
}

TEST_F(ScrollTest, TheWheelMeetsATurnedListWhereItIsDrawn) {
  list.ensure<Transform2D>().rotation = 0.5F;
  frame();
  const glm::mat3 toWorld = list.get<plum::WorldTransform2D>().matrix;
  const plum::ClipRect bounds = plum::transformedBounds(toWorld, {0, 0}, {200, 100});
  // A corner of the upright bounding box lies beside the turned list: no scrolling there.
  const glm::vec2 beside = bounds.min + glm::vec2{3.0F};
  const glm::vec2 local{glm::inverse(toWorld) * glm::vec3{beside, 1.0F}};
  EXPECT_TRUE(local.x < 0.0F || local.y < 0.0F || local.x > 200.0F || local.y > 100.0F);
  frame({0, -1}, beside);
  EXPECT_EQ(state().offset.y, 0.0F);
  frame({0, -1}, glm::vec2{toWorld * glm::vec3{100.0F, 50.0F, 1.0F}});  // on the list
  EXPECT_EQ(state().offset.y, 48.0F);
}

TEST_F(ScrollTest, WheelChainsToTheOuterContainerAtTheLimit) {
  // Put the list inside an outer scrolling column that is shorter than its content.
  root.set<ScrollContainer>({});
  root.set<LayoutItem>({SizeRule::fixed(400), SizeRule::fixed(120)});
  world.entity().child_of(root).set<Transform2D>({}).set<LayoutItem>({SizeRule::fixed(10), SizeRule::fixed(200)});
  frame();
  frame({0, -100});  // far down: the list hits its end first...
  EXPECT_EQ(state().offset.y, 390.0F);
  EXPECT_EQ(root.get<plum::ScrollState>().offset.y, 0.0F);
  frame({0, -1});    // ...then the outer one scrolls
  EXPECT_GT(root.get<plum::ScrollState>().offset.y, 0.0F);
}

TEST_F(ScrollTest, ANestedWindowOverTheListKeepsTheWheelFromIt) {
  // The outer window holds the list and, floating over it, a nested window.
  root.set<plum::StackingContext>({});
  world.entity()
      .child_of(root)
      .add<plum::Floating>()
      .set<Transform2D>({.position = {150, 100}})
      .set<plum::BoxVisual>({.size = {100, 60}})
      .set<plum::StackingContext>({});
  frame();
  frame({0, -1});  // over the nested window, which covers the list
  EXPECT_EQ(state().offset.y, 0.0F);
  frame({0, -1}, {60, 60});  // over the list beside it
  EXPECT_EQ(state().offset.y, 48.0F);
}

TEST_F(ScrollTest, ANestedWindowInsideTheListChainsTheWheelToIt) {
  root.set<plum::StackingContext>({});
  frame();
  // Row 1 spans (50..250, 100..140); the window covers (120..180, 105..135) inside it.
  world.entity()
      .child_of(rows[1])
      .set<Transform2D>({.position = {100, 20}})
      .set<plum::BoxVisual>({.size = {60, 30}})
      .set<plum::StackingContext>({});
  frame();
  frame({0, -1}, {150, 120});
  EXPECT_EQ(state().offset.y, 48.0F);
}

TEST_F(ScrollTest, ContentIsClippedToTheContainer) {
  std::vector<plum::Box> boxes;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const plum::Box& b) { boxes.push_back(b); });
  frame();
  plum::submitDrawables(root, renderer);
  ASSERT_GE(boxes.size(), 10U);
  for (std::size_t i = 0; i < 10; ++i) {
    ASSERT_TRUE(boxes[i].clip.has_value());
    EXPECT_EQ(*boxes[i].clip, (plum::ClipRect{{50, 50}, {250, 150}}));
    EXPECT_EQ(boxes[i].clipId, plum::kNoClipId);  // square and upright: the rect is exact
  }
}

TEST_F(ScrollTest, RoundedContainersClipToTheirShape) {
  list.set<plum::BoxVisual>({.cornerRadii = glm::vec4{12.0F}});
  recordClips();
  std::vector<plum::Box> boxes;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const plum::Box& b) { boxes.push_back(b); });
  frame();
  plum::submitDrawables(root, renderer);
  ASSERT_GE(boxes.size(), 11U);  // the list's own box, then the rows
  const std::optional<plum::ClipShape> shape = shapeOf(boxes[1].clipId);
  ASSERT_TRUE(shape.has_value());
  EXPECT_EQ(shape->halfSize, glm::vec2(100.0F, 50.0F));
  EXPECT_EQ(shape->radii, glm::vec4{12.0F});
  const glm::vec3 center = shape->toLocal * glm::vec3{150.0F, 100.0F, 1.0F};
  EXPECT_NEAR(center.x, 0.0F, 1e-4F);
  EXPECT_NEAR(center.y, 0.0F, 1e-4F);
  EXPECT_EQ(clips.size(), 1U);  // one clip for all rows
  EXPECT_EQ(boxes[0].clipId, plum::kNoClipId);  // the container itself is not clipped by it
  // Picking follows: row 0's top-left corner is cut off by the rounded corner.
  EXPECT_EQ(plum::pick(root, {60, 60}), rows[0]);
  EXPECT_FALSE(plum::pick(root, {52, 52}).is_valid());
}

TEST_F(ScrollTest, RotatedContainersClipToTheirShape) {
  list.ensure<Transform2D>().rotation = 0.3F;
  recordClips();
  std::vector<plum::Box> boxes;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const plum::Box& b) { boxes.push_back(b); });
  frame();
  plum::submitDrawables(root, renderer);
  ASSERT_GE(boxes.size(), 10U);
  const std::optional<plum::ClipShape> shape = shapeOf(boxes[0].clipId);
  ASSERT_TRUE(shape.has_value());
  const glm::mat3 toWorld = list.get<plum::WorldTransform2D>().matrix;
  // The container's corners lie on the shape's edge; its center at the shape's center.
  const glm::vec3 corner = shape->toLocal * (toWorld * glm::vec3{200.0F, 100.0F, 1.0F});
  EXPECT_NEAR(corner.x, 100.0F, 1e-3F);
  EXPECT_NEAR(corner.y, 50.0F, 1e-3F);
  // The window rect is the rotated container's bounding box, which contains the shape.
  const plum::ClipRect bounds = plum::transformedBounds(toWorld, {0, 0}, {200, 100});
  EXPECT_EQ(*boxes[0].clip, bounds);
  // Row 2 (y 100..140) lies below the turned viewport but inside its bounding box: not
  // picked there; row 1 inside the viewport is.
  const glm::vec2 below = glm::vec2{toWorld * glm::vec3{100.0F, 105.0F, 1.0F}};
  EXPECT_TRUE(bounds.min.y <= below.y && below.y <= bounds.max.y && bounds.min.x <= below.x && below.x <= bounds.max.x);
  EXPECT_FALSE(plum::pick(root, below).is_valid());
  EXPECT_EQ(plum::pick(root, glm::vec2{toWorld * glm::vec3{100.0F, 60.0F, 1.0F}}), rows[1]);
}

TEST_F(ScrollTest, NestedContainersIntersectTheirClips) {
  const flecs::entity inner = world.entity()
                                  .child_of(rows[0])
                                  .set<Transform2D>({.position = {150, 0}})
                                  .set<LayoutContainer>({})
                                  .set<ScrollContainer>({});
  rows[0].set<LayoutContainer>({});
  inner.set<LayoutItem>({SizeRule::fixed(100), SizeRule::fixed(40)});
  world.entity().child_of(inner).set<Transform2D>({}).set<LayoutItem>({SizeRule::fixed(10), SizeRule::fixed(10)})
      .set<plum::BoxVisual>({.color = {1, 0, 0, 1}});
  std::vector<plum::Box> red;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const plum::Box& b) {
    if (b.color == glm::vec4(1, 0, 0, 1)) {
      red.push_back(b);
    }
  });
  frame();
  plum::submitDrawables(root, renderer);
  ASSERT_EQ(red.size(), 1U);
  // The inner container sits at x 50..150 inside the row; the list ends at x 250.
  EXPECT_EQ(*red[0].clip, (plum::ClipRect{{50, 50}, {150, 90}}));
}

// A rounded container inside a turned one: both clip exactly, the inner one chained to the
// outer one, and picking applies both.
TEST_F(ScrollTest, NestedShapedContainersChainTheirClips) {
  // The list: turned, with 30 px corners; the inner container: row 0's left 100 px, 8 px corners.
  list.ensure<Transform2D>().rotation = 0.3F;
  list.set<plum::BoxVisual>({.color = glm::vec4{0.0F}, .cornerRadii = glm::vec4{30.0F}});
  const flecs::entity inner = world.entity()
                                  .child_of(rows[0])
                                  .set<Transform2D>({})
                                  .set<LayoutContainer>({})
                                  .set<ScrollContainer>({})
                                  .set<plum::BoxVisual>({.color = glm::vec4{0.0F}, .cornerRadii = glm::vec4{8.0F}});
  rows[0].set<LayoutContainer>({});
  inner.set<LayoutItem>({SizeRule::fixed(100), SizeRule::fixed(40)});
  const flecs::entity dot = world.entity()
                                .child_of(inner)
                                .set<Transform2D>({})
                                .set<LayoutItem>({SizeRule::fixed(100), SizeRule::fixed(10)})
                                .set<plum::BoxVisual>({.color = {1, 0, 0, 1}})
                                .add<plum::Interactive>();
  recordClips();
  std::vector<plum::Box> red;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const plum::Box& b) {
    if (b.color == glm::vec4(1, 0, 0, 1)) {
      red.push_back(b);
    }
  });
  frame();
  ASSERT_EQ(inner.get<plum::LayoutRect>().size, glm::vec2(100.0F, 40.0F));
  plum::submitDrawables(root, renderer);
  ASSERT_EQ(red.size(), 1U);
  ASSERT_NE(red[0].clipId, plum::kNoClipId);
  const plum::Clip& innerClip = clips[plum::indexOf(red[0].clipId) - 1];
  ASSERT_TRUE(innerClip.shape.has_value());
  EXPECT_EQ(innerClip.shape->radii, glm::vec4{8.0F});
  ASSERT_NE(innerClip.parent, plum::kNoClipId);  // chained to the list's (turned) clip
  EXPECT_TRUE(clips[plum::indexOf(innerClip.parent) - 1].shape.has_value());
  EXPECT_EQ(clips[plum::indexOf(innerClip.parent) - 1].parent, plum::kNoClipId);
  // Both corners count: (6, 6) is inside the inner container's 8 px corner but outside the
  // list's 30 px one (nothing there); (98, 1) is inside the list but outside the inner
  // container's corner (row 0 behind it, not the bar).
  const glm::mat3 innerWorld = inner.get<plum::WorldTransform2D>().matrix;
  const auto at = [&](float x, float y) { return glm::vec2{innerWorld * glm::vec3{x, y, 1.0F}}; };
  EXPECT_EQ(plum::pick(root, at(20.0F, 5.0F)), dot);
  EXPECT_FALSE(plum::pick(root, at(6.0F, 6.0F)).is_valid());
  EXPECT_EQ(plum::pick(root, at(98.0F, 1.0F)), rows[0]);
  EXPECT_EQ(plum::pick(root, at(90.0F, 5.0F)), dot);
}

TEST_F(ScrollTest, HiddenRowsCannotBePickedOutsideTheViewport) {
  frame();
  // Row 2 is laid out at y 50 + 100 = 150..190: below the viewport (50..150).
  EXPECT_FALSE(plum::pick(root, {150, 160}).is_valid());
  EXPECT_EQ(plum::pick(root, {150, 60}), rows[0]);
  list.ensure<plum::ScrollState>().offset.y = 100;
  frame();
  EXPECT_EQ(plum::pick(root, {150, 60}), rows[2]);
}

TEST_F(ScrollTest, FocusingAnItemOutOfViewScrollsItIn) {
  frame();
  focus.focus(rows[5]);  // y 250..290 in content space, viewport 0..100
  frame();
  frame();
  EXPECT_EQ(state().offset.y, 290.0F - 100.0F);
  EXPECT_EQ(rowY(5) + 40.0F, 100.0F);  // bottom edge at the viewport's bottom

  focus.focus(rows[1]);  // above the view now: its top comes to the top
  frame();
  frame();
  EXPECT_EQ(state().offset.y, 50.0F);
}

// Overlays such as focus rings are drawn outside the scene pass and need the same clip.
TEST_F(ScrollTest, ClipsChildrenClipsLikeAScrollContainerWithoutScrolling) {
  recordClips();
  // An unlaid-out 100 x 20 strip at (300, 300) with rounded corners and a child twice as wide.
  const flecs::entity strip = world.entity()
                                  .child_of(root)
                                  .add<plum::Floating>()
                                  .set<Transform2D>({.position = {300, 300}})
                                  .set<plum::ClipsChildren>({.size = {100, 20}})
                                  .set<plum::BoxVisual>({.size = {100, 20}, .pivot = {0, 0}, .cornerRadii = glm::vec4{10.0F}});
  const flecs::entity inside = world.entity()
                                   .child_of(strip)
                                   .set<Transform2D>({})
                                   .set<plum::BoxVisual>({.size = {200, 20}, .pivot = {0, 0}})
                                   .add<plum::Interactive>();
  std::vector<plum::Box> boxes;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const plum::Box& b) { boxes.push_back(b); });
  frame();
  boxes.clear();
  clips.clear();
  plum::submitDrawables(strip, renderer);
  ASSERT_EQ(boxes.size(), 2U);
  EXPECT_FALSE(boxes[0].clip.has_value());  // the strip itself
  ASSERT_TRUE(boxes[1].clip.has_value());
  EXPECT_EQ(*boxes[1].clip, (plum::ClipRect{{300, 300}, {400, 320}}));
  const std::optional<plum::ClipShape> shape = shapeOf(boxes[1].clipId);
  ASSERT_TRUE(shape.has_value());  // rounded: an exact shape
  EXPECT_EQ(shape->radii, glm::vec4{10.0F});
  // Picking: inside the strip yes, past its end or in a cut-off corner no.
  EXPECT_EQ(plum::pick(root, {350, 310}), inside);
  EXPECT_FALSE(plum::pick(root, {450, 310}).is_valid());
  EXPECT_FALSE(plum::pick(root, {301, 301}).is_valid());
  // Overlays find it too.
  ASSERT_TRUE(plum::visibleClip(inside).has_value());
  EXPECT_EQ(*plum::visibleClip(inside), (plum::ClipRect{{300, 300}, {400, 320}}));
  // Laid out, its LayoutRect counts instead of `size`.
  const flecs::entity laidOut = world.entity()
                                    .child_of(root)
                                    .set<LayoutItem>({SizeRule::fixed(50), SizeRule::fixed(30)})
                                    .set<plum::ClipsChildren>({.size = {999, 999}});
  world.entity().child_of(laidOut).add<plum::Floating>().set<Transform2D>({}).set<plum::BoxVisual>(
      {.size = {200, 200}, .pivot = {0, 0}});
  frame();
  boxes.clear();
  plum::submitDrawables(laidOut, renderer);
  ASSERT_EQ(boxes.size(), 1U);
  ASSERT_TRUE(boxes[0].clip.has_value());
  EXPECT_EQ(boxes[0].clip->max - boxes[0].clip->min, glm::vec2(50, 30));
}

TEST_F(ScrollTest, VisibleClipMatchesWhatTheSceneUses) {
  std::vector<plum::Box> boxes;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const plum::Box& b) { boxes.push_back(b); });
  list.ensure<plum::ScrollState>().offset.y = 120;
  frame();
  plum::submitDrawables(root, renderer);
  ASSERT_TRUE(plum::visibleClip(rows[3]).has_value());
  EXPECT_EQ(*plum::visibleClip(rows[3]), *boxes[3].clip);
  EXPECT_FALSE(plum::visibleClip(list).has_value());  // nothing scrolls around the list
}

TEST_F(ScrollTest, ScrollbarThumbShowsOnlyWhenContentOverflows) {
  frame();
  const glm::vec4 thumb = plum::scrollbarThumb(list.get<ScrollContainer>(), state(), 1);
  EXPECT_GT(thumb.w, 0.0F);
  EXPECT_NEAR(thumb.w, (100.0F - 4.0F) * 100.0F / 490.0F, 0.01F);
  EXPECT_EQ(plum::scrollbarThumb(list.get<ScrollContainer>(), state(), 0), glm::vec4(0.0F));  // not horizontal

  list.ensure<plum::ScrollState>().offset.y = 390;
  frame();
  const glm::vec4 atEnd = plum::scrollbarThumb(list.get<ScrollContainer>(), state(), 1);
  EXPECT_NEAR(atEnd.y + atEnd.w, 98.0F, 0.01F);  // at the bottom of the track
}

// The whole frame loop (scrolling, layout, transforms, pointer, focus) with a full
// pointer state, keys and an optional clock.
class ScrollInteractionTest : public ScrollTest {
 protected:
  void step(plum::PointerState p, std::vector<plum::InputEvent> events = {},
            float seconds = std::numeric_limits<float>::quiet_NaN()) {
    p.inside = true;
    scroll.update(root, p, focus.focused(), events, seconds);
    plum::updateLayout(root, {800, 600}, renderer);
    plum::updateWorldTransforms(root);
    pointer.update(root, p);
    focus.update(root, events, &pointer);
  }
  void hover(glm::vec2 at) { step({.position = at}); }
  void press(glm::vec2 at) { step({.position = at, .primaryDown = true}); }
  void hold(glm::vec2 at) { step({.position = at, .primaryDown = true}); }
  void release(glm::vec2 at) { step({.position = at}); }
  static plum::InputEvent key(plum::Key k) {
    return plum::KeyEvent{k, plum::KeyAction::Press, {}};
  }
  flecs::entity track(int axis) {
    flecs::entity found;
    list.children([&](flecs::entity c) {
      if (const auto* t = c.try_get<plum::ScrollbarTrack>(); t != nullptr && t->axis == axis) {
        found = c;
      }
    });
    return found;
  }

  plum::PointerInteraction pointer;
};

// The list is 200 x 100 at (50, 50): its vertical track is the strip x 238..250. The thumb
// is 96 * 100 / 490 = 19.6 px long and travels 76.4 px for 390 px of content.

TEST_F(ScrollInteractionTest, EachContainerGetsTracksThatShowOnlyWhenNeeded) {
  hover({0, 0});
  ASSERT_TRUE(track(0).is_valid());
  ASSERT_TRUE(track(1).is_valid());
  EXPECT_FALSE(track(1).has<plum::Hidden>());  // vertical: content overflows
  EXPECT_TRUE(track(0).has<plum::Hidden>());   // horizontal scrolling is off
  EXPECT_EQ(track(1).get<Transform2D>().position, glm::vec2(188, 0));
  // Tracks are not laid out and do not count as content.
  EXPECT_EQ(state().content, glm::vec2(200, 490));
}

TEST_F(ScrollInteractionTest, DraggingTheThumbScrollsAndDoesNotClickTheRows) {
  int clicks = 0;
  for (const flecs::entity row : rows) {
    row.observe<plum::Click>([&](plum::Click&) { ++clicks; });
  }
  hover({245, 60});
  press({245, 60});               // on the thumb (y 52..71.6)
  hold({245, 60 + 38.2F});        // half its travel
  EXPECT_NEAR(state().offset.y, 195.0F, 0.5F);
  EXPECT_EQ(scroll.draggingBar(), list);
  hold({245, 400});               // far below: clamped
  EXPECT_EQ(state().offset.y, 390.0F);
  release({245, 400});
  EXPECT_EQ(clicks, 0);
  EXPECT_FALSE(scroll.draggingBar().is_valid());
  EXPECT_EQ(state().offset.y, 390.0F);
}

TEST_F(ScrollInteractionTest, PressingTheTrackPagesTowardsThePointer) {
  hover({245, 140});
  press({245, 140});  // below the thumb
  EXPECT_EQ(state().offset.y, 87.5F);  // 7/8 of the viewport
  release({245, 140});
  press({245, 55});   // above the thumb, which has moved down
  EXPECT_EQ(state().offset.y, 0.0F);
  release({245, 55});
}

TEST_F(ScrollInteractionTest, ATapOnTheTrackShorterThanAFramePages) {
  hover({245, 140});
  step({.position = {245, 140}, .buttonEvents = {{true, {245, 140}}, {false, {245, 140}}}});
  EXPECT_EQ(state().offset.y, 87.5F);
  EXPECT_FALSE(scroll.draggingBar().is_valid());
}

TEST_F(ScrollInteractionTest, PressingTheScrollbarKeepsFocus) {
  hover({0, 0});
  step({}, {key(plum::Key::Tab)});
  ASSERT_EQ(focus.focused(), rows[0]);
  press({245, 140});
  release({245, 140});
  EXPECT_EQ(focus.focused(), rows[0]);
}

TEST_F(ScrollInteractionTest, HoveringTheTrackWidensTheThumb) {
  hover({0, 0});
  EXPECT_EQ(plum::scrollbarThumb(list.get<ScrollContainer>(), state(), 1).z, 4.0F);
  hover({245, 100});
  hover({245, 100});  // the highlight follows last frame's hover
  EXPECT_EQ(plum::scrollbarThumb(list.get<ScrollContainer>(), state(), 1).z, 8.0F);
}

TEST_F(ScrollInteractionTest, KeysScrollTheContainerAroundTheFocusedEntity) {
  hover({0, 0});
  step({}, {key(plum::Key::Tab)});
  step({}, {key(plum::Key::Down)});
  EXPECT_EQ(state().offset.y, 48.0F);
  step({}, {key(plum::Key::PageDown)});
  EXPECT_EQ(state().offset.y, 48.0F + 87.5F);
  step({}, {key(plum::Key::End)});
  EXPECT_EQ(state().offset.y, 390.0F);
  step({}, {key(plum::Key::Home)});
  EXPECT_EQ(state().offset.y, 0.0F);
  step({}, {plum::KeyEvent{plum::Key::Down, plum::KeyAction::Release, {}}});
  EXPECT_EQ(state().offset.y, 0.0F);  // releases do nothing

  // A focused text input keeps its keys.
  rows[0].add<plum::AcceptsText>();
  step({}, {key(plum::Key::Down)});
  EXPECT_EQ(state().offset.y, 0.0F);
}

TEST_F(ScrollInteractionTest, AHeldArrowKeyScrollsFasterTheLongerItIsHeld) {
  const auto repeat = [](plum::Key k) { return plum::KeyEvent{k, plum::KeyAction::Repeat, {}}; };
  list.ensure<plum::ScrollContainer>().smooth = false;
  list.ensure<plum::ScrollContainer>().wheelStep = 10.0F;
  hover({0, 0});
  step({}, {key(plum::Key::Tab)}, 0.0F);
  const auto moved = [&](plum::InputEvent event, float seconds) {
    const float before = state().offset.y;
    step({}, {std::move(event)}, seconds);
    return state().offset.y - before;
  };
  EXPECT_FLOAT_EQ(moved(key(plum::Key::Down), 1.0F), 10.0F);
  EXPECT_FLOAT_EQ(moved(repeat(plum::Key::Down), 1.5F), 10.0F);  // a short hold: precise
  EXPECT_FLOAT_EQ(moved(repeat(plum::Key::Down), 2.6F), 25.0F);  // halfway to full speed
  EXPECT_FLOAT_EQ(moved(repeat(plum::Key::Down), 9.0F), 40.0F);  // four times, no more
  EXPECT_FLOAT_EQ(moved(repeat(plum::Key::Up), 9.1F), -10.0F);   // another key starts over
  EXPECT_FLOAT_EQ(moved(repeat(plum::Key::Up), 20.0F), -40.0F);
  EXPECT_FLOAT_EQ(moved(key(plum::Key::Up), 20.1F), -10.0F);     // and so does a new press
}

TEST_F(ScrollInteractionTest, CmdUpAndDownJumpOnAMacAndOtherCommandKeysDoNothing) {
  const plum::KeyEvent cmdDown{plum::Key::Down, plum::KeyAction::Press, {.super = true}};
  const plum::KeyEvent cmdUp{plum::Key::Up, plum::KeyAction::Press, {.super = true}};
  hover({0, 0});
  step({}, {key(plum::Key::Tab)});
  plum::setShortcutStyle(world, plum::ShortcutStyle::Standard);
  step({}, {cmdDown});
  EXPECT_EQ(state().offset.y, 0.0F);  // Super+Down is nobody's scroll key there
  plum::setShortcutStyle(world, plum::ShortcutStyle::Mac);
  step({}, {cmdDown});
  EXPECT_EQ(state().offset.y, 390.0F);
  step({}, {plum::KeyEvent{plum::Key::PageUp, plum::KeyAction::Press, {.super = true}}});
  EXPECT_EQ(state().offset.y, 390.0F);
  step({}, {cmdUp});
  EXPECT_EQ(state().offset.y, 0.0F);
}

TEST_F(ScrollInteractionTest, WithoutFocusKeysScrollTheContainerUnderThePointer) {
  hover({150, 100});
  step({.position = {150, 100}}, {key(plum::Key::PageDown)});
  EXPECT_EQ(state().offset.y, 87.5F);
}

TEST_F(ScrollInteractionTest, SmoothScrollingEasesTowardsTheTarget) {
  step({.position = {150, 100}}, {}, 0.0F);
  step({.position = {150, 100}, .wheel = {0, -1}}, {}, 1.0F / 60.0F);
  const float first = state().offset.y;
  EXPECT_GT(first, 0.0F);
  EXPECT_LT(first, 48.0F);
  EXPECT_TRUE(state().animating);
  for (int i = 2; i < 40; ++i) {
    step({.position = {150, 100}}, {}, static_cast<float>(i) / 60.0F);
  }
  EXPECT_EQ(state().offset.y, 48.0F);
  EXPECT_FALSE(state().animating);
  // A second wheel step during an animation adds to where it is heading.
  step({.position = {150, 100}, .wheel = {0, -1}}, {}, 41.0F / 60.0F);
  step({.position = {150, 100}, .wheel = {0, -1}}, {}, 42.0F / 60.0F);
  EXPECT_EQ(state().target.y, 144.0F);
}

TEST_F(ScrollInteractionTest, DraggingPastTheEdgeAutoScrolls) {
  // A free-standing draggable inside the first row (not laid out, so the drag moves it).
  const flecs::entity knob = world.entity()
                                 .child_of(rows[0])
                                 .set<Transform2D>({.position = {100, 20}})
                                 .set<plum::BoxVisual>({.size = {20, 20}})
                                 .set<plum::Draggable>({});
  hover({150, 70});
  press({150, 70});
  EXPECT_TRUE(knob.has<plum::Pressed>());
  hold({150, 200});  // 66 px past the auto-scroll line (16 px inside the bottom edge)
  EXPECT_TRUE(knob.has<plum::Dragging>());
  hold({150, 200});
  const float first = state().offset.y;
  EXPECT_NEAR(first, 66.0F * 12.0F / 60.0F, 0.01F);
  hold({150, 200});
  EXPECT_GT(state().offset.y, first);
  release({150, 200});
  const float stopped = state().offset.y;
  hover({150, 200});
  EXPECT_EQ(state().offset.y, stopped);
}

TEST_F(ScrollInteractionTest, RemovingScrollContainerRemovesItsTracks) {
  hover({0, 0});
  const flecs::entity vertical = track(1);
  list.remove<ScrollContainer>();
  EXPECT_FALSE(vertical.is_alive());
  hover({0, 0});
  list.destruct();  // and deleting a container with tracks is fine
  hover({0, 0});
}

// A TakesWheel entity under the pointer gets the wheel as WheelTurned instead of the list
// around it scrolling; a list inside a TakesWheel entity still scrolls itself. The canvas is
// turned: `local` is the pointer in its own coordinates.
TEST_F(ScrollTest, TakesWheelGetsTheWheelInsteadOfTheListAroundIt) {
  const flecs::entity canvas = world.entity()
                                   .child_of(rows[1])
                                   .set<Transform2D>({.position = {100, 20}, .rotation = glm::half_pi<float>()})
                                   .set<plum::BoxVisual>({.size = {60, 20}})
                                   .add<plum::Interactive>()
                                   .add<plum::TakesWheel>();
  std::vector<plum::WheelTurned> turned;
  canvas.observe<plum::WheelTurned>([&turned](plum::WheelTurned& wheel) { turned.push_back(wheel); });
  frame();
  // The canvas's middle is at (150, 120); 20 px further down is 20 px along its x axis.
  frame({0.5F, -2.0F}, {150, 140});
  ASSERT_EQ(turned.size(), 1U);
  EXPECT_EQ(turned[0].steps, glm::vec2(0.5F, -2.0F));
  EXPECT_EQ(turned[0].position, glm::vec2(150, 140));
  EXPECT_NEAR(turned[0].local.x, 20.0F, 1e-3F);
  EXPECT_NEAR(turned[0].local.y, 0.0F, 1e-3F);
  EXPECT_EQ(state().offset.y, 0.0F) << "the canvas took the wheel";
  frame({0, -1}, {150, 60});  // beside the canvas: the list scrolls
  EXPECT_EQ(turned.size(), 1U);
  EXPECT_GT(state().offset.y, 0.0F);
  // Around the list: the list comes first and scrolls.
  root.add<plum::TakesWheel>();
  std::vector<plum::WheelTurned> atRoot;
  root.observe<plum::WheelTurned>([&atRoot](plum::WheelTurned& wheel) { atRoot.push_back(wheel); });
  const float before = state().offset.y;
  frame({0, -1}, {80, 60});  // left of the canvas, which has moved up with the rows
  EXPECT_TRUE(atRoot.empty());
  EXPECT_GT(state().offset.y, before);
}

}  // namespace
