#include <gtest/gtest.h>

#include <vector>

#include "engine/ecs/animation.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/scene.hpp"

namespace {

class AnimationTest : public ::testing::Test {
 protected:
  void SetUp() override {
    engine::registerSceneComponents(world);
    engine::registerAnimationComponents(world);
  }
  flecs::world world;
};

TEST_F(AnimationTest, CallbacksRunEveryUpdateWithTheClock) {
  std::vector<engine::AnimationTime> seen;
  const flecs::entity spinner =
      world.entity()
          .set<engine::Transform2D>({})
          .set<engine::Animated>({[&](flecs::entity e, const engine::AnimationTime& time) {
            e.ensure<engine::Transform2D>().rotation = time.seconds * 2.0F;
            seen.push_back(time);
          }});
  engine::updateAnimations(world, 1.0F);
  engine::updateAnimations(world, 1.25F);
  ASSERT_EQ(seen.size(), 2U);
  EXPECT_EQ(seen[0].frame, 0U);
  EXPECT_EQ(seen[0].delta, 0.0F);
  EXPECT_EQ(seen[1].frame, 1U);
  EXPECT_FLOAT_EQ(seen[1].delta, 0.25F);
  EXPECT_FLOAT_EQ(spinner.get<engine::Transform2D>().rotation, 2.5F);
}

TEST_F(AnimationTest, CallbacksMayChangeComponentsAndDeleteEntities) {
  int victimRuns = 0;
  const flecs::entity victim =
      world.entity().set<engine::Animated>({[&](flecs::entity, const engine::AnimationTime&) { ++victimRuns; }});
  // Whichever runs first: deleting the other entity, and adding components to itself.
  world.entity().set<engine::Animated>({[&, victim](flecs::entity self, const engine::AnimationTime&) {
    if (victim.is_alive()) {
      victim.destruct();
    }
    self.set<engine::BoxVisual>({.size = {4, 4}});
    self.remove<engine::Animated>();  // runs once
  }});
  engine::updateAnimations(world, 0.0F);
  engine::updateAnimations(world, 0.1F);
  EXPECT_FALSE(victim.is_alive());
  EXPECT_LE(victimRuns, 1);  // at most once, if it ran before being deleted
}

}  // namespace
