#include <gtest/gtest.h>

#include <memory>
#include <vector>

#include "engine/ecs/components.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/scroll.hpp"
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

TEST_F(ScrollTest, ContentIsClippedToTheContainer) {
  std::vector<engine::Box> boxes;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const engine::Box& b) { boxes.push_back(b); });
  frame();
  engine::submitDrawables(root, renderer);
  ASSERT_GE(boxes.size(), 10U);
  for (std::size_t i = 0; i < 10; ++i) {
    ASSERT_TRUE(boxes[i].clip.has_value());
    EXPECT_EQ(*boxes[i].clip, (engine::ClipRect{{50, 50}, {250, 150}}));
  }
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

}  // namespace
