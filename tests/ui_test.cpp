#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

#include "engine/ecs/animation.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/ui.hpp"
#include "engine/ecs/widgets.hpp"
#include "mocks.hpp"

namespace {

using engine::LayoutContainer;
using engine::LayoutItem;
using engine::SizeRule;
using engine::Transform2D;
using ::testing::NiceMock;
using ::testing::Return;

class UiSystemTest : public ::testing::Test {
 protected:
  void SetUp() override { ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600})); }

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
    return world.entity().child_of(parent).set<engine::BoxVisual>({.color = {1, 1, 1, 1}})
        .set<LayoutItem>({SizeRule::fixed(40), SizeRule::fixed(20)});
  }
  static bool contains(const std::vector<flecs::entity>& list, flecs::entity e) {
    return std::ranges::find(list, e) != list.end();
  }

  flecs::world world;
  engine::UiSystem ui{world};
  NiceMock<engine::testing_support::MockRenderer> renderer;
  flecs::entity root = world.entity().set<Transform2D>({});
};

TEST_F(UiSystemTest, FindsLayoutRootsWithoutBeingTold) {
  const flecs::entity a = window(root, {10, 10});
  const flecs::entity b = window(root, {200, 10});
  // A container inside a plain (not laid out by anyone) entity is a root of its own.
  const flecs::entity holder = world.entity().child_of(root).set<Transform2D>({});
  const flecs::entity nested = window(holder, {0, 0});
  // A Floating container inside a window is laid out on its own too.
  const flecs::entity overlay = window(a, {0, 0}).add<engine::Floating>();
  const flecs::entity hidden = window(root, {0, 0}).add<engine::Hidden>();
  const flecs::entity elsewhere = window(world.entity().set<Transform2D>({}), {0, 0});

  const std::vector<flecs::entity> roots = engine::layoutRoots(root);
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
    ASSERT_TRUE(w.has<engine::LayoutRect>());
    EXPECT_EQ(w.get<engine::LayoutRect>().size, glm::vec2(50, 30));
  }
  // World transforms are up to date in the same frame: the box sits inside the padding.
  flecs::entity inside;
  b.children([&](flecs::entity c) { inside = c; });
  EXPECT_EQ(glm::vec2(inside.get<engine::WorldTransform2D>().matrix[2]), glm::vec2(205, 15));
}

TEST_F(UiSystemTest, GrowingRootsAndRootsWithoutRulesFillTheViewport) {
  const flecs::entity screen = window(root, {0, 0}).set<LayoutItem>({SizeRule::grow(), SizeRule::grow()});
  const flecs::entity bare = window(root, {0, 0}).remove<LayoutItem>();
  ui.update(root, {}, renderer);
  EXPECT_EQ(screen.get<engine::LayoutRect>().size, glm::vec2(800, 600));
  EXPECT_EQ(bare.get<engine::LayoutRect>().size, glm::vec2(800, 600));
}

TEST_F(UiSystemTest, AClickReachesAButtonThroughTheWholeFrame) {
  const flecs::entity w = window(root, {10, 10});
  const flecs::entity button = box(w).add<engine::Interactive>().add<engine::Focusable>();
  int clicks = 0;
  button.observe<engine::Click>([&](engine::Click&) { ++clicks; });
  ui.update(root, {}, renderer);  // first layout
  // The button is the second item: y = 5 + 20 + gap 0, so (30, 45) in the world.
  const glm::vec2 at{30, 45};
  ui.update(root, {.pointer = {.position = at, .primaryDown = true, .inside = true}}, renderer);
  EXPECT_TRUE(button.has<engine::Pressed>());
  EXPECT_EQ(ui.focus().focused(), button);
  ui.update(root, {.pointer = {.position = at, .inside = true}}, renderer);
  EXPECT_EQ(clicks, 1);
  // Keyboard activation goes through the same frame: Enter on the focused button.
  const engine::InputEvent enter = engine::KeyEvent{.key = engine::Key::Enter, .action = engine::KeyAction::Press};
  ui.update(root, {.pointer = {.position = at, .inside = true}, .events = {&enter, 1}}, renderer);
  EXPECT_EQ(clicks, 2);
}

TEST_F(UiSystemTest, AnimationsRunWithTheFrameTime) {
  float seen = -1.0F;
  world.entity().child_of(root).set<engine::Animated>(
      {.update = [&](flecs::entity, const engine::AnimationTime& time) { seen = time.seconds; }});
  ui.update(root, {.seconds = 2.5F}, renderer);
  EXPECT_EQ(seen, 2.5F);
}

TEST_F(UiSystemTest, DrawSubmitsTheScene) {
  window(root, {10, 10});
  int boxes = 0;
  ON_CALL(renderer, drawBox(::testing::_)).WillByDefault([&](const engine::Box&) { ++boxes; });
  ui.update(root, {}, renderer);
  ui.draw(root, renderer);
  EXPECT_EQ(boxes, 1);
}

}  // namespace
