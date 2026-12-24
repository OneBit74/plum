// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <numbers>
#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/ui.hpp"
#include "mocks.hpp"

namespace {

using plum::PathThrough;
using plum::PathVisual;
using plum::Transform2D;

class PathThroughTest : public ::testing::Test {
 protected:
  void SetUp() override {
    plum::registerSceneComponents(world);
    root = world.entity().set<Transform2D>({});
  }

  flecs::entity at(flecs::entity parent, Transform2D transform) {
    return world.entity().child_of(parent).set<Transform2D>(transform);
  }
  // A path through `points` whose build records what it got.
  flecs::entity through(flecs::entity parent, std::vector<flecs::entity> points) {
    return world.entity().child_of(parent).set<PathThrough>(
        {.points = std::move(points), .build = [this](std::span<const glm::vec2> p) {
           built.emplace_back(p.begin(), p.end());
           plum::Path path;
           path.moveTo(p[0]).lineTo(p[1]);
           return PathVisual{.path = path};
         }});
  }
  void frame() {
    plum::updateWorldTransforms(root);
    plum::updatePathsThrough(world);
  }
  static void expectNear(glm::vec2 actual, glm::vec2 expected) {
    EXPECT_NEAR(actual.x, expected.x, 1e-3F);
    EXPECT_NEAR(actual.y, expected.y, 1e-3F);
  }

  flecs::world world;
  flecs::entity root;
  std::vector<std::vector<glm::vec2>> built;
};

TEST_F(PathThroughTest, BuildsFromThePointsAndAgainOnlyWhenOneMoves) {
  const flecs::entity a = at(root, {.position = {10, 20}});
  const flecs::entity b = at(root, {.position = {50, 60}});
  const flecs::entity wire = through(root, {a, b});
  frame();
  ASSERT_EQ(built.size(), 1U);
  EXPECT_EQ(built[0], (std::vector<glm::vec2>{{10, 20}, {50, 60}}));
  EXPECT_TRUE(wire.has<PathVisual>());
  frame();
  EXPECT_EQ(built.size(), 1U);  // nothing moved: nothing built
  // Set by code, without any event.
  b.set<Transform2D>({.position = {70, 60}});
  frame();
  ASSERT_EQ(built.size(), 2U);
  EXPECT_EQ(built[1][1], glm::vec2(70, 60));
  EXPECT_EQ(wire.get<PathVisual>().path.subpaths().front().segments.back().end(), glm::vec2(70, 60));
}

// A moved ancestor changes where a point is without writing to the point itself.
TEST_F(PathThroughTest, FollowsPointsWhoseAncestorMoved) {
  const flecs::entity node = at(root, {.position = {100, 0}});
  const flecs::entity socket = at(node, {.position = {20, 10}});
  const flecs::entity loose = at(root, {.position = {0, 0}});
  through(root, {loose, socket});
  frame();
  node.set<Transform2D>({.position = {100, 50}, .rotation = std::numbers::pi_v<float> * 0.5F});
  frame();
  ASSERT_EQ(built.size(), 2U);
  expectNear(built[1][1], {90, 70});  // (20, 10) turned a quarter: (-10, 20)
}

// The points arrive in the path entity's own coordinates, wherever it sits and however it
// is turned, so the path meets them on screen.
TEST_F(PathThroughTest, PointsAreInThePathEntitysOwnCoordinates) {
  const flecs::entity a = at(root, {.position = {110, 20}});
  const flecs::entity b = at(root, {.position = {100, 40}});
  const flecs::entity layer = at(root, {.position = {100, 20}, .rotation = std::numbers::pi_v<float> * 0.5F});
  through(layer, {a, b});
  frame();
  ASSERT_EQ(built.size(), 1U);
  expectNear(built[0][0], {0, -10});
  expectNear(built[0][1], {20, 0});
}

TEST_F(PathThroughTest, WithoutAllItsPointsTheEntityHasNoPath) {
  const flecs::entity a = at(root, {.position = {10, 20}});
  const flecs::entity b = at(root, {.position = {50, 60}});
  const flecs::entity wire = through(root, {a, b});
  frame();
  b.destruct();
  frame();
  EXPECT_FALSE(wire.has<PathVisual>());
  EXPECT_TRUE(wire.get<PathThrough>().last.empty());
  EXPECT_EQ(built.size(), 1U);  // build never sees a missing point
  wire.ensure<PathThrough>().points = {a, at(root, {.position = {5, 5}})};
  frame();
  EXPECT_TRUE(wire.has<PathVisual>());
  EXPECT_EQ(built.size(), 2U);
}

TEST_F(PathThroughTest, ClearingLastRebuildsAndAReplacedPathVisualIsNotKept) {
  const flecs::entity a = at(root, {.position = {10, 20}});
  const flecs::entity b = at(root, {.position = {50, 60}});
  const flecs::entity wire = through(root, {a, b});
  frame();
  wire.ensure<PathThrough>().last.clear();  // build reads something else that changed
  frame();
  EXPECT_EQ(built.size(), 2U);
  wire.remove<PathVisual>();
  frame();
  EXPECT_EQ(built.size(), 3U);
}

// Through UiSystem: a wire end snapped to a socket on a dragged node, and the wire through
// both ends, all follow within the frame of the drag.
TEST(PathThroughUiTest, AWireFollowsASnappedEndInTheFrameOfTheDrag) {
  flecs::world world;
  plum::UiSystem ui{world};
  ::testing::NiceMock<plum::testing_support::MockRenderer> renderer;
  ON_CALL(renderer, viewportSize()).WillByDefault(::testing::Return(glm::vec2{800, 600}));
  const flecs::entity root = world.entity().set<Transform2D>({});
  const flecs::entity node = world.entity()
                                 .child_of(root)
                                 .set<Transform2D>({.position = {100, 100}})
                                 .set<plum::BoxVisual>({.size = {40, 40}})
                                 .set<plum::Draggable>({});
  const flecs::entity socket = world.entity().child_of(node).set<Transform2D>({.position = {20, 0}});
  const flecs::entity end = world.entity().child_of(root).set<Transform2D>({});
  const flecs::entity start = world.entity().child_of(root).set<Transform2D>({.position = {10, 10}});
  end.add<plum::SnappedTo>(socket);
  const flecs::entity wire = world.entity().child_of(root).set<PathThrough>(
      {.points = {start, end}, .build = [](std::span<const glm::vec2> p) {
         plum::Path path;
         path.moveTo(p[0]).lineTo(p[1]);
         return PathVisual{.path = path};
       }});
  const auto wireEnd = [&] { return wire.get<PathVisual>().path.subpaths().front().segments.back().end(); };
  ui.update(root, {.pointer = {.inside = true}}, renderer);
  EXPECT_EQ(wireEnd(), glm::vec2(120, 100));
  ui.update(root, {.pointer = {.position = {95, 100}, .primaryDown = true, .inside = true}}, renderer);
  ui.update(root, {.pointer = {.position = {145, 130}, .primaryDown = true, .inside = true}}, renderer);
  EXPECT_EQ(wireEnd(), glm::vec2(170, 130));
}

}  // namespace
