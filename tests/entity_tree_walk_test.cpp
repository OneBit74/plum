// SPDX-License-Identifier: MPL-2.0
// The internal helpers for walking up the tree and taking points into an entity's coordinates.
#include "entity_tree_walk.hpp"

#include <numbers>

#include <gtest/gtest.h>

#include "plum/ecs/advanced.hpp"

namespace plum::detail {
namespace {

class EntityTreeWalkTest : public ::testing::Test {
 protected:
  EntityTreeWalkTest() { registerSceneComponents(world); }

  flecs::world world;
  flecs::entity root = world.entity().set<Transform2D>({.position = {100, 50}});
  flecs::entity between = world.entity().child_of(root);  // no transform of its own
  flecs::entity leaf = world.entity().child_of(between).set<Transform2D>({.position = {10, 20}});
};

TEST_F(EntityTreeWalkTest, AnEntityIsWithinItselfAndItsAncestorsOnly) {
  EXPECT_TRUE(isWithin(leaf, leaf));
  EXPECT_TRUE(isWithin(leaf, root));
  EXPECT_FALSE(isWithin(root, leaf));
  EXPECT_FALSE(isWithin(leaf, world.entity()));
  EXPECT_FALSE(isWithin(leaf, flecs::entity{}));
  EXPECT_FALSE(isWithin(flecs::entity{}, root));
}

TEST_F(EntityTreeWalkTest, HiddenAnywhereAboveCounts) {
  EXPECT_FALSE(hiddenInTree(leaf));
  root.add<Hidden>();
  EXPECT_TRUE(hiddenInTree(leaf));
  root.remove<Hidden>();
  leaf.add<Hidden>();
  EXPECT_TRUE(hiddenInTree(leaf));
  EXPECT_FALSE(hiddenInTree(between));
  EXPECT_FALSE(hiddenInTree(flecs::entity{}));
}

TEST_F(EntityTreeWalkTest, DeletedEntitiesAreNowhere) {
  leaf.destruct();
  EXPECT_FALSE(isWithin(leaf, root));
  EXPECT_FALSE(hiddenInTree(leaf));
}

TEST_F(EntityTreeWalkTest, TheParentsWorldIsTheNearestAncestorsThatHasOne) {
  updateWorldTransforms(root);
  EXPECT_EQ(parentWorld(leaf), root.get<WorldTransform2D>().matrix);
  EXPECT_EQ(nearestWorld(leaf), leaf.get<WorldTransform2D>().matrix);
  EXPECT_EQ(parentWorld(root), glm::mat3{1.0F});
}

TEST_F(EntityTreeWalkTest, PointsGoThroughTurnAndScale) {
  EXPECT_FALSE(toLocal(leaf, {0, 0})) << "no world transform yet";
  leaf.set<Transform2D>({.position = {10, 20}, .rotation = std::numbers::pi_v<float> / 2.0F, .scale = {2, 2}});
  leaf.set<LayoutRect>({.size = {40, 10}});
  updateWorldTransforms(root);
  // A quarter turn: the entity's x axis points down the window, twice as long.
  const std::optional<glm::vec2> local = localInRect(leaf, {100, 130});
  ASSERT_TRUE(local);
  EXPECT_NEAR(local->x, 30.0F, 1e-3F);
  EXPECT_NEAR(local->y, 5.0F, 1e-3F);
  // Inside the upright bounds of the unturned rectangle, but not on the turned one.
  EXPECT_FALSE(localInRect(leaf, {130, 75}));
  EXPECT_TRUE(toLocal(leaf, {130, 75}));
}

TEST_F(EntityTreeWalkTest, ScaleZeroHasNoCoordinates) {
  leaf.set<LayoutRect>({.size = {40, 10}});
  root.set<Transform2D>({.position = {100, 50}, .scale = {0, 0}});
  updateWorldTransforms(root);
  EXPECT_FALSE(toLocal(leaf, {100, 50}));
  EXPECT_FALSE(localInRect(leaf, {100, 50}));
}

TEST_F(EntityTreeWalkTest, TheNearestAncestorCountsTheEntityItself) {
  root.add<Hidden>();
  between.add<Hidden>();
  EXPECT_EQ(detail::ancestorWith<Hidden>(leaf), between);
  EXPECT_EQ(detail::ancestorWith<Hidden>(between), between);
  EXPECT_EQ(detail::findAncestor(leaf, [&](flecs::entity e) { return e == root; }), root);
  EXPECT_FALSE(detail::ancestorWith<StackingContext>(leaf).is_valid());
  EXPECT_FALSE(detail::ancestorWith<Hidden>(flecs::entity{}).is_valid());
}

TEST_F(EntityTreeWalkTest, BoundsAreThoseOfTheLayoutElseOfTheBox) {
  updateWorldTransforms(root);
  EXPECT_FALSE(windowBounds(leaf)) << "it covers nothing";
  leaf.set<BoxVisual>({.size = {20, 10}, .pivot = {0.5F, 1.0F}});  // leaf is at 110, 70
  EXPECT_EQ(windowBounds(leaf), (ClipRect{{100, 60}, {120, 70}}));
  EXPECT_FALSE(laidOutBounds(leaf)) << "a menu's popup before its first layout";
  leaf.set<LayoutRect>({.size = {40, 30}});
  EXPECT_EQ(windowBounds(leaf), (ClipRect{{110, 70}, {150, 100}}));
  EXPECT_EQ(laidOutBounds(leaf), windowBounds(leaf));
}

}  // namespace
}  // namespace plum::detail
