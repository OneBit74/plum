#include <gtest/gtest.h>

#include <limits>
#include <memory>
#include <optional>
#include <vector>

#include "engine/ecs/components.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/render/affine2d.hpp"
#include "mocks.hpp"

namespace {

using engine::LayoutContainer;
using engine::LayoutDirection;
using engine::LayoutItem;
using engine::ScrollContainer;
using engine::SizeRule;
using engine::Transform2D;
using ::testing::_;
using ::testing::NiceMock;

// A 200 x 100 vertical scroll list at (50, 50) with ten 40 px rows and 10 px gaps:
// content 10 * 40 + 9 * 10 = 490, so it scrolls 390 px.
class ScrollTest : public ::testing::Test {
 protected:
  void SetUp() override {
    engine::registerSceneComponents(world);
    engine::registerInteractionComponents(world);
    engine::registerLayoutComponents(world);
    engine::registerFocusComponents(world);
    engine::registerScrollComponents(world);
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
                         .set<engine::BoxVisual>({})
                         .add<engine::Interactive>()
                         .add<engine::Focusable>());
    }
  }

  // Records the clips the scene registers; ids count from 1 in registration order.
  std::vector<engine::Clip>& recordClips() {
    ON_CALL(renderer, addClip(_)).WillByDefault([this](const engine::Clip& clip) {
      clips.push_back(clip);
      return static_cast<engine::ClipId>(clips.size());
    });
    return clips;
  }
  [[nodiscard]] std::optional<engine::ClipShape> shapeOf(engine::ClipId id) const {
    return id == engine::kNoClipId ? std::nullopt : clips[id - 1].shape;
  }
  std::vector<engine::Clip> clips;

  // One frame in the order the sandbox uses: scrolling first, then layout and transforms.
  void frame(glm::vec2 wheel = {0, 0}, glm::vec2 at = {150, 100}) {
    scroll.update(root, {.position = at, .inside = true, .wheel = wheel}, focus.focused());
    engine::updateLayout(root, {800, 600}, renderer);
    engine::updateWorldTransforms(root);
  }

  const ScrollContainer& state() { return list.get<ScrollContainer>(); }
  float rowY(int i) { return rows[static_cast<std::size_t>(i)].get<Transform2D>().position.y; }

  flecs::world world;
  NiceMock<engine::testing_support::MockRenderer> renderer;
  engine::ScrollInteraction scroll;
  engine::FocusManager focus;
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

  list.ensure<ScrollContainer>().offset.y = 30;
  frame();
  EXPECT_EQ(rowY(0), -30.0F);
  EXPECT_EQ(rowY(1), 20.0F);

  list.ensure<ScrollContainer>().offset.y = 1000;  // clamped to the end
  frame();
  EXPECT_EQ(state().offset.y, 390.0F);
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
  const glm::mat3 world = list.get<engine::WorldTransform2D>().matrix;
  const engine::ClipRect bounds = engine::transformedBounds(world, {0, 0}, {200, 100});
  // A corner of the upright bounding box lies beside the turned list: no scrolling there.
  const glm::vec2 beside = bounds.min + glm::vec2{3.0F};
  const glm::vec2 local{glm::inverse(world) * glm::vec3{beside, 1.0F}};
  EXPECT_TRUE(local.x < 0.0F || local.y < 0.0F || local.x > 200.0F || local.y > 100.0F);
  frame({0, -1}, beside);
  EXPECT_EQ(state().offset.y, 0.0F);
  frame({0, -1}, glm::vec2{world * glm::vec3{100.0F, 50.0F, 1.0F}});  // on the list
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
  EXPECT_EQ(root.get<ScrollContainer>().offset.y, 0.0F);
  frame({0, -1});    // ...then the outer one scrolls
  EXPECT_GT(root.get<ScrollContainer>().offset.y, 0.0F);
}

TEST_F(ScrollTest, ANestedWindowOverTheListKeepsTheWheelFromIt) {
  // The outer window holds the list and, floating over it, a nested window.
  root.set<engine::StackingContext>({});
  world.entity()
      .child_of(root)
      .add<engine::Floating>()
      .set<Transform2D>({.position = {150, 100}})
      .set<engine::BoxVisual>({.size = {100, 60}})
      .set<engine::StackingContext>({});
  frame();
  frame({0, -1});  // over the nested window, which covers the list
  EXPECT_EQ(state().offset.y, 0.0F);
  frame({0, -1}, {60, 60});  // over the list beside it
  EXPECT_EQ(state().offset.y, 48.0F);
}

TEST_F(ScrollTest, ANestedWindowInsideTheListChainsTheWheelToIt) {
  root.set<engine::StackingContext>({});
  frame();
  // Row 1 spans (50..250, 100..140); the window covers (120..180, 105..135) inside it.
  world.entity()
      .child_of(rows[1])
      .set<Transform2D>({.position = {100, 20}})
      .set<engine::BoxVisual>({.size = {60, 30}})
      .set<engine::StackingContext>({});
  frame();
  frame({0, -1}, {150, 120});
  EXPECT_EQ(state().offset.y, 48.0F);
}

TEST_F(ScrollTest, ContentIsClippedToTheContainer) {
  std::vector<engine::Box> boxes;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const engine::Box& b) { boxes.push_back(b); });
  frame();
  engine::submitDrawables(root, renderer);
  ASSERT_GE(boxes.size(), 10U);
  for (std::size_t i = 0; i < 10; ++i) {
    ASSERT_TRUE(boxes[i].clip.has_value());
    EXPECT_EQ(*boxes[i].clip, (engine::ClipRect{{50, 50}, {250, 150}}));
    EXPECT_EQ(boxes[i].clipId, engine::kNoClipId);  // square and upright: the rect is exact
  }
}

TEST_F(ScrollTest, RoundedContainersClipToTheirShape) {
  list.set<engine::BoxVisual>({.cornerRadii = glm::vec4{12.0F}});
  recordClips();
  std::vector<engine::Box> boxes;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const engine::Box& b) { boxes.push_back(b); });
  frame();
  engine::submitDrawables(root, renderer);
  ASSERT_GE(boxes.size(), 11U);  // the list's own box, then the rows
  const std::optional<engine::ClipShape> shape = shapeOf(boxes[1].clipId);
  ASSERT_TRUE(shape.has_value());
  EXPECT_EQ(shape->halfSize, glm::vec2(100.0F, 50.0F));
  EXPECT_EQ(shape->radii, glm::vec4{12.0F});
  const glm::vec3 center = shape->toLocal * glm::vec3{150.0F, 100.0F, 1.0F};
  EXPECT_NEAR(center.x, 0.0F, 1e-4F);
  EXPECT_NEAR(center.y, 0.0F, 1e-4F);
  EXPECT_EQ(clips.size(), 1U);  // one clip for all rows
  EXPECT_EQ(boxes[0].clipId, engine::kNoClipId);  // the container itself is not clipped by it
  // Picking follows: row 0's top-left corner is cut off by the rounded corner.
  EXPECT_EQ(engine::pick(root, {60, 60}), rows[0]);
  EXPECT_FALSE(engine::pick(root, {52, 52}).is_valid());
}

TEST_F(ScrollTest, RotatedContainersClipToTheirShape) {
  list.ensure<Transform2D>().rotation = 0.3F;
  recordClips();
  std::vector<engine::Box> boxes;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const engine::Box& b) { boxes.push_back(b); });
  frame();
  engine::submitDrawables(root, renderer);
  ASSERT_GE(boxes.size(), 10U);
  const std::optional<engine::ClipShape> shape = shapeOf(boxes[0].clipId);
  ASSERT_TRUE(shape.has_value());
  const glm::mat3 world = list.get<engine::WorldTransform2D>().matrix;
  // The container's corners lie on the shape's edge; its center at the shape's center.
  const glm::vec3 corner = shape->toLocal * (world * glm::vec3{200.0F, 100.0F, 1.0F});
  EXPECT_NEAR(corner.x, 100.0F, 1e-3F);
  EXPECT_NEAR(corner.y, 50.0F, 1e-3F);
  // The window rect is the rotated container's bounding box, which contains the shape.
  const engine::ClipRect bounds = engine::transformedBounds(world, {0, 0}, {200, 100});
  EXPECT_EQ(*boxes[0].clip, bounds);
  // Row 2 (y 100..140) lies below the turned viewport but inside its bounding box: not
  // picked there; row 1 inside the viewport is.
  const glm::vec2 below = glm::vec2{world * glm::vec3{100.0F, 105.0F, 1.0F}};
  EXPECT_TRUE(bounds.min.y <= below.y && below.y <= bounds.max.y && bounds.min.x <= below.x && below.x <= bounds.max.x);
  EXPECT_FALSE(engine::pick(root, below).is_valid());
  EXPECT_EQ(engine::pick(root, glm::vec2{world * glm::vec3{100.0F, 60.0F, 1.0F}}), rows[1]);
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
      .set<engine::BoxVisual>({.color = {1, 0, 0, 1}});
  std::vector<engine::Box> red;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const engine::Box& b) {
    if (b.color == glm::vec4(1, 0, 0, 1)) {
      red.push_back(b);
    }
  });
  frame();
  engine::submitDrawables(root, renderer);
  ASSERT_EQ(red.size(), 1U);
  // The inner container sits at x 50..150 inside the row; the list ends at x 250.
  EXPECT_EQ(*red[0].clip, (engine::ClipRect{{50, 50}, {150, 90}}));
}

// A rounded container inside a turned one: both clip exactly, the inner one chained to the
// outer one, and picking applies both.
TEST_F(ScrollTest, NestedShapedContainersChainTheirClips) {
  // The list: turned, with 30 px corners; the inner container: row 0's left 100 px, 8 px corners.
  list.ensure<Transform2D>().rotation = 0.3F;
  list.set<engine::BoxVisual>({.color = glm::vec4{0.0F}, .cornerRadii = glm::vec4{30.0F}});
  const flecs::entity inner = world.entity()
                                  .child_of(rows[0])
                                  .set<Transform2D>({})
                                  .set<LayoutContainer>({})
                                  .set<ScrollContainer>({})
                                  .set<engine::BoxVisual>({.color = glm::vec4{0.0F}, .cornerRadii = glm::vec4{8.0F}});
  rows[0].set<LayoutContainer>({});
  inner.set<LayoutItem>({SizeRule::fixed(100), SizeRule::fixed(40)});
  const flecs::entity dot = world.entity()
                                .child_of(inner)
                                .set<Transform2D>({})
                                .set<LayoutItem>({SizeRule::fixed(100), SizeRule::fixed(10)})
                                .set<engine::BoxVisual>({.color = {1, 0, 0, 1}})
                                .add<engine::Interactive>();
  recordClips();
  std::vector<engine::Box> red;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const engine::Box& b) {
    if (b.color == glm::vec4(1, 0, 0, 1)) {
      red.push_back(b);
    }
  });
  frame();
  ASSERT_EQ(inner.get<engine::LayoutRect>().size, glm::vec2(100.0F, 40.0F));
  engine::submitDrawables(root, renderer);
  ASSERT_EQ(red.size(), 1U);
  ASSERT_NE(red[0].clipId, engine::kNoClipId);
  const engine::Clip& innerClip = clips[red[0].clipId - 1];
  ASSERT_TRUE(innerClip.shape.has_value());
  EXPECT_EQ(innerClip.shape->radii, glm::vec4{8.0F});
  ASSERT_NE(innerClip.parent, engine::kNoClipId);  // chained to the list's (turned) clip
  EXPECT_TRUE(clips[innerClip.parent - 1].shape.has_value());
  EXPECT_EQ(clips[innerClip.parent - 1].parent, engine::kNoClipId);
  // Both corners count: (6, 6) is inside the inner container's 8 px corner but outside the
  // list's 30 px one (nothing there); (98, 1) is inside the list but outside the inner
  // container's corner (row 0 behind it, not the bar).
  const glm::mat3 innerWorld = inner.get<engine::WorldTransform2D>().matrix;
  const auto at = [&](float x, float y) { return glm::vec2{innerWorld * glm::vec3{x, y, 1.0F}}; };
  EXPECT_EQ(engine::pick(root, at(20.0F, 5.0F)), dot);
  EXPECT_FALSE(engine::pick(root, at(6.0F, 6.0F)).is_valid());
  EXPECT_EQ(engine::pick(root, at(98.0F, 1.0F)), rows[0]);
  EXPECT_EQ(engine::pick(root, at(90.0F, 5.0F)), dot);
}

TEST_F(ScrollTest, HiddenRowsCannotBePickedOutsideTheViewport) {
  frame();
  // Row 2 is laid out at y 50 + 100 = 150..190: below the viewport (50..150).
  EXPECT_FALSE(engine::pick(root, {150, 160}).is_valid());
  EXPECT_EQ(engine::pick(root, {150, 60}), rows[0]);
  list.ensure<ScrollContainer>().offset.y = 100;
  frame();
  EXPECT_EQ(engine::pick(root, {150, 60}), rows[2]);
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
                                  .add<engine::Floating>()
                                  .set<Transform2D>({.position = {300, 300}})
                                  .set<engine::ClipsChildren>({.size = {100, 20}})
                                  .set<engine::BoxVisual>({.size = {100, 20}, .pivot = {0, 0}, .cornerRadii = glm::vec4{10.0F}});
  const flecs::entity inside = world.entity()
                                   .child_of(strip)
                                   .set<Transform2D>({})
                                   .set<engine::BoxVisual>({.size = {200, 20}, .pivot = {0, 0}})
                                   .add<engine::Interactive>();
  std::vector<engine::Box> boxes;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const engine::Box& b) { boxes.push_back(b); });
  frame();
  boxes.clear();
  clips.clear();
  engine::submitDrawables(strip, renderer);
  ASSERT_EQ(boxes.size(), 2U);
  EXPECT_FALSE(boxes[0].clip.has_value());  // the strip itself
  ASSERT_TRUE(boxes[1].clip.has_value());
  EXPECT_EQ(*boxes[1].clip, (engine::ClipRect{{300, 300}, {400, 320}}));
  const std::optional<engine::ClipShape> shape = shapeOf(boxes[1].clipId);
  ASSERT_TRUE(shape.has_value());  // rounded: an exact shape
  EXPECT_EQ(shape->radii, glm::vec4{10.0F});
  // Picking: inside the strip yes, past its end or in a cut-off corner no.
  EXPECT_EQ(engine::pick(root, {350, 310}), inside);
  EXPECT_FALSE(engine::pick(root, {450, 310}).is_valid());
  EXPECT_FALSE(engine::pick(root, {301, 301}).is_valid());
  // Overlays find it too.
  ASSERT_TRUE(engine::visibleClip(inside).has_value());
  EXPECT_EQ(*engine::visibleClip(inside), (engine::ClipRect{{300, 300}, {400, 320}}));
  // Laid out, its LayoutRect counts instead of `size`.
  const flecs::entity laidOut = world.entity()
                                    .child_of(root)
                                    .set<LayoutItem>({SizeRule::fixed(50), SizeRule::fixed(30)})
                                    .set<engine::ClipsChildren>({.size = {999, 999}});
  world.entity().child_of(laidOut).add<engine::Floating>().set<Transform2D>({}).set<engine::BoxVisual>(
      {.size = {200, 200}, .pivot = {0, 0}});
  frame();
  boxes.clear();
  engine::submitDrawables(laidOut, renderer);
  ASSERT_EQ(boxes.size(), 1U);
  ASSERT_TRUE(boxes[0].clip.has_value());
  EXPECT_EQ(boxes[0].clip->max - boxes[0].clip->min, glm::vec2(50, 30));
}

TEST_F(ScrollTest, VisibleClipMatchesWhatTheSceneUses) {
  std::vector<engine::Box> boxes;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const engine::Box& b) { boxes.push_back(b); });
  list.ensure<ScrollContainer>().offset.y = 120;
  frame();
  engine::submitDrawables(root, renderer);
  ASSERT_TRUE(engine::visibleClip(rows[3]).has_value());
  EXPECT_EQ(*engine::visibleClip(rows[3]), *boxes[3].clip);
  EXPECT_FALSE(engine::visibleClip(list).has_value());  // nothing scrolls around the list
}

TEST_F(ScrollTest, ScrollbarThumbShowsOnlyWhenContentOverflows) {
  frame();
  const glm::vec4 thumb = engine::scrollbarThumb(state(), 1);
  EXPECT_GT(thumb.w, 0.0F);
  EXPECT_NEAR(thumb.w, (100.0F - 4.0F) * 100.0F / 490.0F, 0.01F);
  EXPECT_EQ(engine::scrollbarThumb(state(), 0), glm::vec4(0.0F));  // not horizontal

  list.ensure<ScrollContainer>().offset.y = 390;
  frame();
  const glm::vec4 atEnd = engine::scrollbarThumb(state(), 1);
  EXPECT_NEAR(atEnd.y + atEnd.w, 98.0F, 0.01F);  // at the bottom of the track
}

// The whole frame loop (scrolling, layout, transforms, pointer, focus) with a full
// pointer state, keys and an optional clock.
class ScrollInteractionTest : public ScrollTest {
 protected:
  void step(engine::PointerState p, std::vector<engine::InputEvent> events = {},
            float seconds = std::numeric_limits<float>::quiet_NaN()) {
    p.inside = true;
    scroll.update(root, p, focus.focused(), events, seconds);
    engine::updateLayout(root, {800, 600}, renderer);
    engine::updateWorldTransforms(root);
    pointer.update(root, p);
    focus.update(root, events, &pointer);
  }
  void hover(glm::vec2 at) { step({.position = at}); }
  void press(glm::vec2 at) { step({.position = at, .primaryDown = true}); }
  void hold(glm::vec2 at) { step({.position = at, .primaryDown = true}); }
  void release(glm::vec2 at) { step({.position = at}); }
  static engine::InputEvent key(engine::Key k) {
    return engine::KeyEvent{k, engine::KeyAction::Press, {}};
  }
  flecs::entity track(int axis) {
    flecs::entity found;
    list.children([&](flecs::entity c) {
      if (const auto* t = c.try_get<engine::ScrollbarTrack>(); t != nullptr && t->axis == axis) {
        found = c;
      }
    });
    return found;
  }

  engine::PointerInteraction pointer;
};

// The list is 200 x 100 at (50, 50): its vertical track is the strip x 238..250. The thumb
// is 96 * 100 / 490 = 19.6 px long and travels 76.4 px for 390 px of content.

TEST_F(ScrollInteractionTest, EachContainerGetsTracksThatShowOnlyWhenNeeded) {
  hover({0, 0});
  ASSERT_TRUE(track(0).is_valid());
  ASSERT_TRUE(track(1).is_valid());
  EXPECT_FALSE(track(1).has<engine::Hidden>());  // vertical: content overflows
  EXPECT_TRUE(track(0).has<engine::Hidden>());   // horizontal scrolling is off
  EXPECT_EQ(track(1).get<Transform2D>().position, glm::vec2(188, 0));
  // Tracks are not laid out and do not count as content.
  EXPECT_EQ(state().content, glm::vec2(200, 490));
}

TEST_F(ScrollInteractionTest, DraggingTheThumbScrollsAndDoesNotClickTheRows) {
  int clicks = 0;
  for (const flecs::entity row : rows) {
    row.observe<engine::Click>([&](engine::Click&) { ++clicks; });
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
  step({}, {key(engine::Key::Tab)});
  ASSERT_EQ(focus.focused(), rows[0]);
  press({245, 140});
  release({245, 140});
  EXPECT_EQ(focus.focused(), rows[0]);
}

TEST_F(ScrollInteractionTest, HoveringTheTrackWidensTheThumb) {
  hover({0, 0});
  EXPECT_EQ(engine::scrollbarThumb(state(), 1).z, 4.0F);
  hover({245, 100});
  hover({245, 100});  // the highlight follows last frame's hover
  EXPECT_EQ(engine::scrollbarThumb(state(), 1).z, 8.0F);
}

TEST_F(ScrollInteractionTest, KeysScrollTheContainerAroundTheFocusedEntity) {
  hover({0, 0});
  step({}, {key(engine::Key::Tab)});
  step({}, {key(engine::Key::Down)});
  EXPECT_EQ(state().offset.y, 48.0F);
  step({}, {key(engine::Key::PageDown)});
  EXPECT_EQ(state().offset.y, 48.0F + 87.5F);
  step({}, {key(engine::Key::End)});
  EXPECT_EQ(state().offset.y, 390.0F);
  step({}, {key(engine::Key::Home)});
  EXPECT_EQ(state().offset.y, 0.0F);
  step({}, {engine::KeyEvent{engine::Key::Down, engine::KeyAction::Release, {}}});
  EXPECT_EQ(state().offset.y, 0.0F);  // releases do nothing

  // A focused text input keeps its keys.
  rows[0].add<engine::AcceptsText>();
  step({}, {key(engine::Key::Down)});
  EXPECT_EQ(state().offset.y, 0.0F);
}

TEST_F(ScrollInteractionTest, CmdUpAndDownJumpOnAMacAndOtherCommandKeysDoNothing) {
  const engine::KeyEvent cmdDown{engine::Key::Down, engine::KeyAction::Press, {.super = true}};
  const engine::KeyEvent cmdUp{engine::Key::Up, engine::KeyAction::Press, {.super = true}};
  hover({0, 0});
  step({}, {key(engine::Key::Tab)});
  engine::setShortcutStyle(world, engine::ShortcutStyle::Standard);
  step({}, {cmdDown});
  EXPECT_EQ(state().offset.y, 0.0F);  // Super+Down is nobody's scroll key there
  engine::setShortcutStyle(world, engine::ShortcutStyle::Mac);
  step({}, {cmdDown});
  EXPECT_EQ(state().offset.y, 390.0F);
  step({}, {engine::KeyEvent{engine::Key::PageUp, engine::KeyAction::Press, {.super = true}}});
  EXPECT_EQ(state().offset.y, 390.0F);
  step({}, {cmdUp});
  EXPECT_EQ(state().offset.y, 0.0F);
}

TEST_F(ScrollInteractionTest, WithoutFocusKeysScrollTheContainerUnderThePointer) {
  hover({150, 100});
  step({.position = {150, 100}}, {key(engine::Key::PageDown)});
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
                                 .set<engine::BoxVisual>({.size = {20, 20}})
                                 .set<engine::Draggable>({});
  hover({150, 70});
  press({150, 70});
  EXPECT_TRUE(knob.has<engine::Pressed>());
  hold({150, 200});  // 66 px past the auto-scroll line (16 px inside the bottom edge)
  EXPECT_TRUE(knob.has<engine::Dragging>());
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

}  // namespace
