// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <vector>

#include "plum/ecs/animation.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/scene.hpp"

namespace {

class AnimationTest : public ::testing::Test {
 protected:
  void SetUp() override {
    plum::registerSceneComponents(world);
    plum::registerAnimationComponents(world);
  }
  flecs::world world;
};

TEST_F(AnimationTest, CallbacksRunEveryUpdateWithTheClock) {
  std::vector<plum::AnimationTime> seen;
  const flecs::entity spinner =
      world.entity()
          .set<plum::Transform2D>({})
          .set<plum::Animated>({[&](flecs::entity e, const plum::AnimationTime& time) {
            e.ensure<plum::Transform2D>().rotation = static_cast<float>(time.seconds * 2.0);
            seen.push_back(time);
          }});
  plum::updateAnimations(world, 1.0F);
  plum::updateAnimations(world, 1.25F);
  ASSERT_EQ(seen.size(), 2U);
  EXPECT_EQ(seen[0].frame, 0U);
  EXPECT_EQ(seen[0].delta, 0.0F);
  EXPECT_EQ(seen[1].frame, 1U);
  EXPECT_FLOAT_EQ(seen[1].delta, 0.25F);
  EXPECT_FLOAT_EQ(spinner.get<plum::Transform2D>().rotation, 2.5F);
}

TEST_F(AnimationTest, StaysSmoothInAProgramLeftOpenForAMonth) {
  constexpr double kMonth = 30.0 * 24.0 * 3600.0;
  std::vector<plum::AnimationTime> seen;
  world.entity().set<plum::Animated>({[&](flecs::entity, const plum::AnimationTime& time) { seen.push_back(time); }});
  const flecs::entity moving = world.entity().set<plum::Transform2D>({});
  plum::animate(moving, plum::Tween{.field = plum::field(&plum::Transform2D::rotation), .to = 1.0F, .seconds = 1.0F, .ease = plum::ease::linear});
  for (int i = 0; i <= 30; ++i) {
    plum::updateAnimations(world, kMonth + (i / 60.0));
    EXPECT_NEAR(moving.get<plum::Transform2D>().rotation, static_cast<float>(i) / 60.0F, 1e-4F);
    EXPECT_NEAR(seen.back().phase(2.0F), static_cast<float>(i) / 120.0F, 1e-4F);
    if (i > 0) {
      EXPECT_NEAR(seen.back().delta, 1.0F / 60.0F, 1e-5F);
    }
  }
}

TEST_F(AnimationTest, CallbacksMayChangeComponentsAndDeleteEntities) {
  int victimRuns = 0;
  const flecs::entity victim =
      world.entity().set<plum::Animated>({[&](flecs::entity, const plum::AnimationTime&) { ++victimRuns; }});
  // Whichever runs first: deleting the other entity, and adding components to itself.
  world.entity().set<plum::Animated>({[&, victim](flecs::entity self, const plum::AnimationTime&) {
    if (victim.is_alive()) {
      victim.destruct();
    }
    self.set<plum::BoxVisual>({.size = {4, 4}});
    self.remove<plum::Animated>();  // runs once
  }});
  plum::updateAnimations(world, 0.0F);
  plum::updateAnimations(world, 0.1F);
  EXPECT_FALSE(victim.is_alive());
  EXPECT_LE(victimRuns, 1);  // at most once, if it ran before being deleted
}

// --- Field animations ---

class FieldAnimationTest : public AnimationTest {
 protected:
  float rotation(flecs::entity e) { return e.get<plum::Transform2D>().rotation; }
  // Records the AnimationFinished events on `e`.
  void recordFinished(flecs::entity e) {
    e.observe<plum::AnimationFinished>([this](plum::AnimationFinished& f) { finished.push_back(f.field); });
  }
  std::vector<std::uint64_t> finished;
  const plum::AnimatedField rotationField = plum::field(&plum::Transform2D::rotation);
};

TEST_F(FieldAnimationTest, FieldsOfTheSameMemberAreTheSame) {
  EXPECT_EQ(plum::field(&plum::Transform2D::rotation), rotationField);
  EXPECT_NE(plum::field(&plum::Transform2D::position), rotationField);
  EXPECT_NE(plum::field(&plum::BoxVisual::color).id(), plum::field(&plum::TextVisual::color).id());
  EXPECT_EQ(plum::field(&plum::Transform2D::position).size(), 2);
  EXPECT_EQ(plum::field(&plum::BoxVisual::color).size(), 4);
  // Read from a default component when the entity has none; writing adds it.
  const flecs::entity e = world.entity();
  EXPECT_EQ(plum::field(&plum::Transform2D::scale).read(e), glm::vec4(1, 1, 0, 0));
  plum::field(&plum::BoxVisual::color).write(e, {0.5F, 0.25F, 0.0F, 1.0F});
  EXPECT_EQ(e.get<plum::BoxVisual>().color, glm::vec4(0.5F, 0.25F, 0.0F, 1.0F));
}

TEST_F(FieldAnimationTest, ATweenMovesFromTheCurrentValueToItsEndAndFinishes) {
  const flecs::entity e = world.entity().set<plum::Transform2D>({.rotation = 1.0F});
  recordFinished(e);
  plum::updateAnimations(world, 10.0F);  // the clock runs before the tween exists
  plum::animate(e, plum::Tween{.field = rotationField, .to = 3.0F, .seconds = 1.0F, .ease = plum::ease::linear});
  EXPECT_TRUE(plum::animating(e, rotationField));
  EXPECT_EQ(plum::animationTarget(e, rotationField), glm::vec4(3, 0, 0, 0));
  plum::updateAnimations(world, 20.0F);  // starts here, however long ago the last frame was
  EXPECT_FLOAT_EQ(rotation(e), 1.0F);
  plum::updateAnimations(world, 20.25F);
  EXPECT_FLOAT_EQ(rotation(e), 1.5F);
  EXPECT_TRUE(finished.empty());
  plum::updateAnimations(world, 21.5F);  // past the end: exactly the end value
  EXPECT_FLOAT_EQ(rotation(e), 3.0F);
  EXPECT_EQ(finished, std::vector<std::uint64_t>{rotationField.id()});
  EXPECT_FALSE(plum::animating(e, rotationField));
  plum::updateAnimations(world, 22.0F);
  EXPECT_EQ(finished.size(), 1U);
}

TEST_F(FieldAnimationTest, ATweenWithAStartValueShowsItAtOnceAndWaitsForItsDelay) {
  const flecs::entity e = world.entity().set<plum::BoxVisual>({.color = {1, 1, 1, 1}});
  const plum::AnimatedField color = plum::field(&plum::BoxVisual::color);
  plum::animate(e, plum::Tween{.field = color, .to = glm::vec4{1, 1, 1, 1}, .from = glm::vec4{1, 1, 1, 0},
                                   .seconds = 1.0F, .delay = 0.5F, .ease = plum::ease::linear});
  EXPECT_EQ(e.get<plum::BoxVisual>().color.a, 0.0F);  // before any update: no flash of the old value
  EXPECT_EQ(plum::takeFrameDemand(world), 0.0F);       // the next frame starts it
  plum::updateAnimations(world, 0.0F);
  EXPECT_FLOAT_EQ(plum::takeFrameDemand(world), 0.5F);  // the next frame when the delay ends
  plum::updateAnimations(world, 0.4F);
  EXPECT_EQ(e.get<plum::BoxVisual>().color.a, 0.0F);
  plum::updateAnimations(world, 1.0F);
  EXPECT_FLOAT_EQ(e.get<plum::BoxVisual>().color.a, 0.5F);
}

TEST_F(FieldAnimationTest, ATweenRepeatsAndGoesBackAndForth) {
  const flecs::entity e = world.entity().set<plum::Transform2D>({});
  recordFinished(e);
  plum::animate(e, plum::Tween{.field = rotationField, .to = 1.0F, .seconds = 1.0F,
                                   .ease = plum::ease::linear, .repeat = 1, .yoyo = true});
  EXPECT_EQ(plum::animationTarget(e, rotationField), glm::vec4(0.0F));  // back where it started
  plum::updateAnimations(world, 0.0F);
  plum::updateAnimations(world, 0.75F);
  EXPECT_FLOAT_EQ(rotation(e), 0.75F);
  plum::updateAnimations(world, 1.25F);  // the second run goes back
  EXPECT_FLOAT_EQ(rotation(e), 0.75F);
  plum::updateAnimations(world, 1.75F);
  EXPECT_FLOAT_EQ(rotation(e), 0.25F);
  plum::updateAnimations(world, 2.5F);
  EXPECT_FLOAT_EQ(rotation(e), 0.0F);
  EXPECT_EQ(finished.size(), 1U);
}

TEST_F(FieldAnimationTest, ATweenRepeatingForeverNeverFinishes) {
  const flecs::entity e = world.entity().set<plum::Transform2D>({});
  recordFinished(e);
  plum::animate(e, plum::Tween{.field = rotationField, .to = 2.0F, .seconds = 1.0F,
                                   .ease = plum::ease::linear, .repeat = -1});
  plum::updateAnimations(world, 0.0F);
  plum::updateAnimations(world, 100.5F);
  EXPECT_FLOAT_EQ(rotation(e), 1.0F);  // halfway through its 101st run
  EXPECT_TRUE(plum::animating(e, rotationField));
  EXPECT_TRUE(finished.empty());
}

TEST_F(FieldAnimationTest, KeyframesPassThroughTheirValuesInOrderOfTime) {
  const flecs::entity e = world.entity().set<plum::Transform2D>({.rotation = 9.0F});
  recordFinished(e);
  // Not in order, each with the easing of the way to it; one outside 0..1 counts as the end.
  plum::animate(e, plum::Keyframes{.field = rotationField,
                                   .frames = {{.at = 1.5F, .value = 0.0F, .ease = plum::ease::linear},
                                              {.at = 0.0F, .value = 1.0F},
                                              {.at = 0.5F, .value = 3.0F, .ease = plum::ease::inQuad}},
                                   .seconds = 2.0F,
                                   .delay = 1.0F});
  EXPECT_EQ(rotation(e), 1.0F);  // its first value at once, also during the delay
  EXPECT_TRUE(plum::animating(e, rotationField));
  EXPECT_EQ(plum::animationTarget(e, rotationField), glm::vec4(0.0F));
  EXPECT_EQ(plum::takeFrameDemand(world), 0.0F);
  plum::updateAnimations(world, 0.0F);
  EXPECT_FLOAT_EQ(plum::takeFrameDemand(world), 1.0F);
  plum::updateAnimations(world, 1.5F);
  EXPECT_FLOAT_EQ(rotation(e), 1.5F);  // a quarter of the way after half the time
  plum::updateAnimations(world, 2.0F);
  EXPECT_FLOAT_EQ(rotation(e), 3.0F);
  plum::updateAnimations(world, 2.5F);
  EXPECT_FLOAT_EQ(rotation(e), 1.5F);
  EXPECT_TRUE(finished.empty());
  (void)plum::takeFrameDemand(world);
  plum::updateAnimations(world, 3.5F);
  EXPECT_EQ(rotation(e), 0.0F);
  EXPECT_EQ(finished, std::vector<std::uint64_t>{rotationField.id()});
  EXPECT_FALSE(plum::animating(e, rotationField));
  EXPECT_FALSE(plum::animationTarget(e, rotationField));
  plum::updateAnimations(world, 4.0F);
  EXPECT_EQ(finished.size(), 1U);
  EXPECT_TRUE(std::isinf(plum::takeFrameDemand(world))) << "an ended one asks for no frames";
}

TEST_F(FieldAnimationTest, KeyframesWithoutStartOrEndBeginAtTheValueAndHoldTheLast) {
  const flecs::entity e = world.entity().set<plum::Transform2D>({.rotation = 4.0F});
  recordFinished(e);
  // A single one: there by a quarter of the time, then it stays.
  plum::animate(e, plum::Keyframes{.field = rotationField, .frames = {{.at = 0.25F, .value = 8.0F, .ease = plum::ease::linear}}, .seconds = 4.0F});
  EXPECT_EQ(rotation(e), 4.0F);
  EXPECT_EQ(plum::animationTarget(e, rotationField), glm::vec4(8, 0, 0, 0));
  plum::updateAnimations(world, 0.0F);
  plum::updateAnimations(world, 0.5F);
  EXPECT_FLOAT_EQ(rotation(e), 6.0F);
  (void)plum::takeFrameDemand(world);
  plum::updateAnimations(world, 1.5F);
  EXPECT_EQ(rotation(e), 8.0F);
  EXPECT_FLOAT_EQ(plum::takeFrameDemand(world), 2.5F) << "nothing moves until the end: no frames";
  EXPECT_TRUE(finished.empty());
  EXPECT_TRUE(plum::animating(e, rotationField));
  plum::updateAnimations(world, 4.0F);
  EXPECT_EQ(rotation(e), 8.0F);
  EXPECT_EQ(finished.size(), 1U);
  // None at all: nothing happens.
  plum::animate(e, plum::Keyframes{.field = rotationField});
  EXPECT_FALSE(plum::animating(e, rotationField));
}

TEST_F(FieldAnimationTest, KeyframesAtTheSameTimeJump) {
  const flecs::entity e = world.entity().set<plum::Transform2D>({});
  plum::animate(e, plum::Keyframes{.field = rotationField,
                                   .frames = {{.at = 0.5F, .value = 1.0F, .ease = plum::ease::linear},
                                              {.at = 0.5F, .value = 5.0F},
                                              {.at = 1.0F, .value = 7.0F, .ease = plum::ease::linear}}});
  plum::updateAnimations(world, 0.0F);
  plum::updateAnimations(world, 0.25F);
  EXPECT_FLOAT_EQ(rotation(e), 0.5F);
  plum::updateAnimations(world, 0.5F);
  EXPECT_FLOAT_EQ(rotation(e), 5.0F);
  plum::updateAnimations(world, 0.75F);
  EXPECT_FLOAT_EQ(rotation(e), 6.0F);
}

TEST_F(FieldAnimationTest, KeyframesRepeatAndGoBackAndForth) {
  const flecs::entity e = world.entity().set<plum::Transform2D>({.rotation = 2.0F});
  recordFinished(e);
  const plum::Keyframes there{.field = rotationField,
                              .frames = {{.at = 0.5F, .value = 4.0F, .ease = plum::ease::linear},
                                         {.at = 0.75F, .value = 4.0F},
                                         {.at = 1.0F, .value = 0.0F, .ease = plum::ease::linear}},
                              .repeat = 1};
  plum::animate(e, there);
  plum::updateAnimations(world, 0.0F);
  plum::updateAnimations(world, 1.25F);  // the second run starts at the same value
  EXPECT_FLOAT_EQ(rotation(e), 3.0F);
  plum::updateAnimations(world, 2.0F);
  EXPECT_EQ(rotation(e), 0.0F);
  EXPECT_EQ(finished.size(), 1U);

  // Replaces what runs: from the value of then, there and back.
  plum::animate(e, plum::spin(1.0F));
  plum::Keyframes back = there;
  back.yoyo = true;
  plum::animate(e, back);
  EXPECT_EQ(plum::animationTarget(e, rotationField), glm::vec4(0.0F));
  plum::updateAnimations(world, 10.0F);
  plum::updateAnimations(world, 11.125F);
  EXPECT_FLOAT_EQ(rotation(e), 2.0F);
  (void)plum::takeFrameDemand(world);
  plum::updateAnimations(world, 11.375F);  // rests, on the way back
  EXPECT_FLOAT_EQ(rotation(e), 4.0F);
  EXPECT_FLOAT_EQ(plum::takeFrameDemand(world), 0.125F);
  plum::updateAnimations(world, 11.75F);
  EXPECT_FLOAT_EQ(rotation(e), 2.0F);
  plum::updateAnimations(world, 12.0F);
  EXPECT_EQ(rotation(e), 0.0F);
  EXPECT_EQ(finished.size(), 2U);
}

TEST_F(FieldAnimationTest, ARateChangesTheValueByTheTimeThatPassed) {
  const flecs::entity e = world.entity().set<plum::Transform2D>({.rotation = 1.0F});
  plum::updateAnimations(world, 0.0F);
  plum::animate(e, plum::spin(2.0F));
  plum::updateAnimations(world, 5.0F);  // starts here: the gap before does not count
  EXPECT_FLOAT_EQ(rotation(e), 1.0F);
  plum::updateAnimations(world, 5.5F);
  EXPECT_FLOAT_EQ(rotation(e), 2.0F);
  // Other code may change the value meanwhile: the rate adds to it.
  e.ensure<plum::Transform2D>().rotation = 10.0F;
  plum::updateAnimations(world, 6.0F);
  EXPECT_FLOAT_EQ(rotation(e), 11.0F);
  EXPECT_FALSE(std::isinf(plum::takeFrameDemand(world)));  // it keeps asking for frames
}

TEST_F(FieldAnimationTest, ATransitionMovesToEveryNewValue) {
  const flecs::entity e = world.entity().set<plum::Transform2D>({.position = {0, 0}});
  recordFinished(e);
  const plum::AnimatedField position = plum::field(&plum::Transform2D::position);
  plum::animate(e, plum::Transition{.field = position, .seconds = 1.0F, .ease = plum::ease::linear});
  plum::updateAnimations(world, 0.0F);
  EXPECT_FALSE(plum::animating(e, position));
  (void)plum::takeFrameDemand(world);
  plum::updateAnimations(world, 1.0F);
  EXPECT_TRUE(std::isinf(plum::takeFrameDemand(world)));  // at rest: no frames

  // Code sets a new value: it is shown moving there, starting from where it was.
  e.ensure<plum::Transform2D>().position = {100, 0};
  EXPECT_EQ(plum::animationTarget(e, position), glm::vec4(100, 0, 0, 0));
  plum::updateAnimations(world, 2.0F);
  EXPECT_EQ(e.get<plum::Transform2D>().position, glm::vec2(0, 0));
  EXPECT_TRUE(plum::animating(e, position));
  plum::updateAnimations(world, 2.5F);
  EXPECT_EQ(e.get<plum::Transform2D>().position, glm::vec2(50, 0));
  // A new value on the way: from where it is now.
  e.ensure<plum::Transform2D>().position = {50, 100};
  plum::updateAnimations(world, 2.75F);
  EXPECT_EQ(e.get<plum::Transform2D>().position, glm::vec2(50, 0));
  plum::updateAnimations(world, 3.25F);
  EXPECT_EQ(e.get<plum::Transform2D>().position, glm::vec2(50, 50));
  EXPECT_TRUE(finished.empty());
  plum::updateAnimations(world, 4.0F);
  EXPECT_EQ(e.get<plum::Transform2D>().position, glm::vec2(50, 100));
  EXPECT_EQ(finished.size(), 1U);
  EXPECT_FALSE(plum::animating(e, position));
}

TEST_F(FieldAnimationTest, AChangeAfterTheAnimationsRanIsPutBackUntilItMoves) {
  // Handlers run after updateAnimations; updateAnimationTargets (UiSystem::update calls
  // it after them) catches their changes before the frame is drawn.
  const flecs::entity e = world.entity().set<plum::Transform2D>({});
  plum::animate(e, plum::Transition{.field = rotationField, .seconds = 1.0F, .ease = plum::ease::linear});
  plum::updateAnimations(world, 0.0F);
  EXPECT_FALSE(plum::updateAnimationTargets(world));
  e.ensure<plum::Transform2D>().rotation = 4.0F;  // "a click handler"
  (void)plum::takeFrameDemand(world);
  EXPECT_TRUE(plum::updateAnimationTargets(world));
  EXPECT_EQ(rotation(e), 0.0F);
  EXPECT_EQ(plum::takeFrameDemand(world), 0.0F);
  EXPECT_EQ(plum::animationTarget(e, rotationField), glm::vec4(4, 0, 0, 0));
  plum::updateAnimations(world, 0.5F);
  EXPECT_FLOAT_EQ(rotation(e), 2.0F);
}

TEST_F(FieldAnimationTest, ASpringSettlesExactlyOnItsTarget) {
  const flecs::entity e = world.entity().set<plum::Transform2D>({});
  recordFinished(e);
  // Little damping: it overshoots.
  plum::animate(e, plum::Spring{.field = rotationField, .stiffness = 100.0F, .damping = 4.0F});
  plum::updateAnimations(world, 0.0F);
  e.ensure<plum::Transform2D>().rotation = 1.0F;
  float highest = 0.0F;
  float t = 0.0F;
  for (int i = 0; i < 600 && plum::animating(e, rotationField); ++i) {
    t += 1.0F / 60.0F;
    plum::updateAnimations(world, t);
    highest = std::max(highest, rotation(e));
  }
  EXPECT_GT(highest, 1.2F);
  EXPECT_EQ(rotation(e), 1.0F);
  EXPECT_EQ(finished.size(), 1U);
  EXPECT_LT(t, 5.0F);
}

TEST_F(FieldAnimationTest, ACriticallyDampedSpringDoesNotOvershootAndKeepsItsSpeedWhenRetargeted) {
  const flecs::entity e = world.entity().set<plum::Transform2D>({});
  plum::animate(e, plum::Spring{.field = rotationField, .stiffness = 100.0F, .damping = 20.0F});
  plum::updateAnimations(world, 0.0F);
  e.ensure<plum::Transform2D>().rotation = 1.0F;
  float t = 0.0F;
  float before = 0.0F;
  for (int i = 0; i < 6; ++i) {
    t += 1.0F / 60.0F;
    plum::updateAnimations(world, t);
    EXPECT_GE(rotation(e), before);
    before = rotation(e);
  }
  // Heading further the same way: it does not stop first.
  e.ensure<plum::Transform2D>().rotation = 2.0F;
  t += 1.0F / 60.0F;
  plum::updateAnimations(world, t);
  EXPECT_GT(rotation(e), before);
  for (int i = 0; i < 600 && plum::animating(e, rotationField); ++i) {
    t += 1.0F / 60.0F;
    plum::updateAnimations(world, t);
    EXPECT_LE(rotation(e), 2.0F);
  }
  EXPECT_EQ(rotation(e), 2.0F);
}

TEST_F(FieldAnimationTest, ANewAnimationOfAFieldReplacesTheOldOne) {
  const flecs::entity e = world.entity().set<plum::Transform2D>({});
  recordFinished(e);
  plum::animate(e, plum::spin(1.0F));
  plum::animate(e, plum::Tween{.field = plum::field(&plum::Transform2D::scale), .to = glm::vec2{2, 2},
                                   .seconds = 1.0F, .ease = plum::ease::linear});
  plum::animate(e, plum::Tween{.field = rotationField, .to = 1.0F, .seconds = 1.0F, .ease = plum::ease::linear});
  plum::updateAnimations(world, 0.0F);
  plum::updateAnimations(world, 0.5F);
  EXPECT_FLOAT_EQ(rotation(e), 0.5F);  // the tween, not the spin as well
  EXPECT_EQ(e.get<plum::Transform2D>().scale, glm::vec2(1.5F, 1.5F));
  plum::stopAnimation(e, rotationField);
  plum::updateAnimations(world, 0.75F);
  EXPECT_FLOAT_EQ(rotation(e), 0.5F);  // stays where it was
  EXPECT_EQ(e.get<plum::Transform2D>().scale, glm::vec2(1.75F, 1.75F));
  plum::stopAnimations(e);
  plum::updateAnimations(world, 2.0F);
  EXPECT_EQ(e.get<plum::Transform2D>().scale, glm::vec2(1.75F, 1.75F));
  EXPECT_TRUE(finished.empty());  // stopped animations do not finish
}

TEST_F(FieldAnimationTest, PausedAnimationsContinueWhereTheyWere) {
  const flecs::entity e = world.entity().set<plum::Transform2D>({});
  plum::animate(e, plum::Tween{.field = rotationField, .to = 1.0F, .seconds = 1.0F, .ease = plum::ease::linear});
  plum::updateAnimations(world, 0.0F);
  plum::updateAnimations(world, 0.25F);
  plum::pauseAnimations(e, true);
  (void)plum::takeFrameDemand(world);
  plum::updateAnimations(world, 5.0F);
  EXPECT_FLOAT_EQ(rotation(e), 0.25F);
  EXPECT_TRUE(std::isinf(plum::takeFrameDemand(world)));  // paused: no frames
  plum::pauseAnimations(e, false);
  plum::updateAnimations(world, 5.25F);
  EXPECT_FLOAT_EQ(rotation(e), 0.5F);
}

TEST_F(FieldAnimationTest, HiddenAnimationsMoveButAskForNoFrames) {
  const flecs::entity parent = world.entity().set<plum::Transform2D>({}).add<plum::Hidden>();
  const flecs::entity e = world.entity().child_of(parent).set<plum::Transform2D>({});
  plum::animate(e, plum::spin(1.0F));
  plum::updateAnimations(world, 0.0F);
  (void)plum::takeFrameDemand(world);
  plum::updateAnimations(world, 1.0F);
  EXPECT_FLOAT_EQ(rotation(e), 1.0F);
  EXPECT_TRUE(std::isinf(plum::takeFrameDemand(world)));
}

TEST_F(FieldAnimationTest, CustomFieldsAndChainingFromTheFinishedEvent) {
  // One component of a vector, through a named field.
  const plum::AnimatedField x = plum::field<float>(
      "position.x", [](flecs::entity e) { return e.get<plum::Transform2D>().position.x; },
      [](flecs::entity e, float v) { e.ensure<plum::Transform2D>().position.x = v; });
  const flecs::entity e = world.entity().set<plum::Transform2D>({.position = {0, 7}});
  // When it arrives, it goes on to the next step (from the handler).
  e.observe<plum::AnimationFinished>([x](flecs::entity self, plum::AnimationFinished& f) {
    if (f.is(x) && self.get<plum::Transform2D>().position.x == 10.0F) {
      plum::animate(self, plum::Tween{.field = x, .to = 0.0F, .seconds = 1.0F, .ease = plum::ease::linear});
    }
  });
  plum::animate(e, plum::Tween{.field = x, .to = 10.0F, .seconds = 1.0F, .ease = plum::ease::linear});
  plum::updateAnimations(world, 0.0F);
  plum::updateAnimations(world, 1.0F);
  EXPECT_EQ(e.get<plum::Transform2D>().position, glm::vec2(10, 7));
  plum::updateAnimations(world, 1.5F);
  plum::updateAnimations(world, 2.0F);
  EXPECT_EQ(e.get<plum::Transform2D>().position, glm::vec2(5, 7));
}

TEST_F(FieldAnimationTest, DeletedEntitiesLoseTheirAnimations) {
  const flecs::entity e = world.entity().set<plum::Transform2D>({});
  plum::animate(e, plum::spin(1.0F));
  plum::updateAnimations(world, 0.0F);
  e.destruct();
  plum::updateAnimations(world, 1.0F);
  // A new entity that may reuse the id (another generation) starts without them.
  const flecs::entity other = world.entity().set<plum::Transform2D>({});
  plum::updateAnimations(world, 2.0F);
  EXPECT_EQ(rotation(other), 0.0F);
  EXPECT_FALSE(plum::animating(other, rotationField));
}

TEST(EasingTest, CurvesStartAtZeroAndEndAtOne) {
  for (const plum::Easing& curve :
       {plum::Easing{plum::ease::linear}, plum::Easing{plum::ease::inQuad}, plum::Easing{plum::ease::outQuad},
        plum::Easing{plum::ease::inOutQuad}, plum::Easing{plum::ease::inCubic},
        plum::Easing{plum::ease::outCubic}, plum::Easing{plum::ease::inOutCubic},
        plum::Easing{plum::ease::inOutSine}, plum::Easing{plum::ease::outBack},
        plum::ease::cubicBezier(0.25F, 0.1F, 0.25F, 1.0F)}) {
    EXPECT_NEAR(curve(0.0F), 0.0F, 1e-6F);
    EXPECT_NEAR(curve(1.0F), 1.0F, 1e-6F);
  }
  EXPECT_FLOAT_EQ(plum::ease::inOutCubic(0.5F), 0.5F);
  EXPECT_GT(plum::ease::outBack(0.8F), 1.0F);  // overshoots
  // CSS "ease" at x = 0.5 is about 0.8024; cubic-bezier(0, 0, 1, 1) is linear.
  EXPECT_NEAR(plum::ease::cubicBezier(0.25F, 0.1F, 0.25F, 1.0F)(0.5F), 0.8024F, 1e-3F);
  EXPECT_NEAR(plum::ease::cubicBezier(0.0F, 0.0F, 1.0F, 1.0F)(0.3F), 0.3F, 1e-4F);
}

}  // namespace
