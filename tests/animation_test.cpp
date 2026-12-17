#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <vector>

#include "engine/ecs/animation.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/frames.hpp"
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

// --- Field animations ---

class FieldAnimationTest : public AnimationTest {
 protected:
  float rotation(flecs::entity e) { return e.get<engine::Transform2D>().rotation; }
  // Records the AnimationFinished events on `e`.
  void recordFinished(flecs::entity e) {
    e.observe<engine::AnimationFinished>([this](engine::AnimationFinished& f) { finished.push_back(f.field); });
  }
  std::vector<std::uint64_t> finished;
  const engine::AnimatedField rotationField = engine::field(&engine::Transform2D::rotation);
};

TEST_F(FieldAnimationTest, FieldsOfTheSameMemberAreTheSame) {
  EXPECT_EQ(engine::field(&engine::Transform2D::rotation), rotationField);
  EXPECT_NE(engine::field(&engine::Transform2D::position), rotationField);
  EXPECT_NE(engine::field(&engine::BoxVisual::color).id(), engine::field(&engine::TextVisual::color).id());
  EXPECT_EQ(engine::field(&engine::Transform2D::position).size(), 2);
  EXPECT_EQ(engine::field(&engine::BoxVisual::color).size(), 4);
  // Read from a default component when the entity has none; writing adds it.
  const flecs::entity e = world.entity();
  EXPECT_EQ(engine::field(&engine::Transform2D::scale).read(e), glm::vec4(1, 1, 0, 0));
  engine::field(&engine::BoxVisual::color).write(e, {0.5F, 0.25F, 0.0F, 1.0F});
  EXPECT_EQ(e.get<engine::BoxVisual>().color, glm::vec4(0.5F, 0.25F, 0.0F, 1.0F));
}

TEST_F(FieldAnimationTest, ATweenMovesFromTheCurrentValueToItsEndAndFinishes) {
  const flecs::entity e = world.entity().set<engine::Transform2D>({.rotation = 1.0F});
  recordFinished(e);
  engine::updateAnimations(world, 10.0F);  // the clock runs before the tween exists
  engine::animate(e, engine::Tween{.field = rotationField, .to = 3.0F, .seconds = 1.0F, .ease = engine::ease::linear});
  EXPECT_TRUE(engine::animating(e, rotationField));
  EXPECT_EQ(engine::animationTarget(e, rotationField), glm::vec4(3, 0, 0, 0));
  engine::updateAnimations(world, 20.0F);  // starts here, however long ago the last frame was
  EXPECT_FLOAT_EQ(rotation(e), 1.0F);
  engine::updateAnimations(world, 20.25F);
  EXPECT_FLOAT_EQ(rotation(e), 1.5F);
  EXPECT_TRUE(finished.empty());
  engine::updateAnimations(world, 21.5F);  // past the end: exactly the end value
  EXPECT_FLOAT_EQ(rotation(e), 3.0F);
  EXPECT_EQ(finished, std::vector<std::uint64_t>{rotationField.id()});
  EXPECT_FALSE(engine::animating(e, rotationField));
  engine::updateAnimations(world, 22.0F);
  EXPECT_EQ(finished.size(), 1U);
}

TEST_F(FieldAnimationTest, ATweenWithAStartValueShowsItAtOnceAndWaitsForItsDelay) {
  const flecs::entity e = world.entity().set<engine::BoxVisual>({.color = {1, 1, 1, 1}});
  const engine::AnimatedField color = engine::field(&engine::BoxVisual::color);
  engine::animate(e, engine::Tween{.field = color, .to = glm::vec4{1, 1, 1, 1}, .from = glm::vec4{1, 1, 1, 0},
                                   .seconds = 1.0F, .delay = 0.5F, .ease = engine::ease::linear});
  EXPECT_EQ(e.get<engine::BoxVisual>().color.a, 0.0F);  // before any update: no flash of the old value
  EXPECT_EQ(engine::takeFrameDemand(world), 0.0F);       // the next frame starts it
  engine::updateAnimations(world, 0.0F);
  EXPECT_FLOAT_EQ(engine::takeFrameDemand(world), 0.5F);  // the next frame when the delay ends
  engine::updateAnimations(world, 0.4F);
  EXPECT_EQ(e.get<engine::BoxVisual>().color.a, 0.0F);
  engine::updateAnimations(world, 1.0F);
  EXPECT_FLOAT_EQ(e.get<engine::BoxVisual>().color.a, 0.5F);
}

TEST_F(FieldAnimationTest, ATweenRepeatsAndGoesBackAndForth) {
  const flecs::entity e = world.entity().set<engine::Transform2D>({});
  recordFinished(e);
  engine::animate(e, engine::Tween{.field = rotationField, .to = 1.0F, .seconds = 1.0F,
                                   .ease = engine::ease::linear, .repeat = 1, .yoyo = true});
  EXPECT_EQ(engine::animationTarget(e, rotationField), glm::vec4(0.0F));  // back where it started
  engine::updateAnimations(world, 0.0F);
  engine::updateAnimations(world, 0.75F);
  EXPECT_FLOAT_EQ(rotation(e), 0.75F);
  engine::updateAnimations(world, 1.25F);  // the second run goes back
  EXPECT_FLOAT_EQ(rotation(e), 0.75F);
  engine::updateAnimations(world, 1.75F);
  EXPECT_FLOAT_EQ(rotation(e), 0.25F);
  engine::updateAnimations(world, 2.5F);
  EXPECT_FLOAT_EQ(rotation(e), 0.0F);
  EXPECT_EQ(finished.size(), 1U);
}

TEST_F(FieldAnimationTest, ATweenRepeatingForeverNeverFinishes) {
  const flecs::entity e = world.entity().set<engine::Transform2D>({});
  recordFinished(e);
  engine::animate(e, engine::Tween{.field = rotationField, .to = 2.0F, .seconds = 1.0F,
                                   .ease = engine::ease::linear, .repeat = -1});
  engine::updateAnimations(world, 0.0F);
  engine::updateAnimations(world, 100.5F);
  EXPECT_FLOAT_EQ(rotation(e), 1.0F);  // halfway through its 101st run
  EXPECT_TRUE(engine::animating(e, rotationField));
  EXPECT_TRUE(finished.empty());
}

TEST_F(FieldAnimationTest, ARateChangesTheValueByTheTimeThatPassed) {
  const flecs::entity e = world.entity().set<engine::Transform2D>({.rotation = 1.0F});
  engine::updateAnimations(world, 0.0F);
  engine::animate(e, engine::spin(2.0F));
  engine::updateAnimations(world, 5.0F);  // starts here: the gap before does not count
  EXPECT_FLOAT_EQ(rotation(e), 1.0F);
  engine::updateAnimations(world, 5.5F);
  EXPECT_FLOAT_EQ(rotation(e), 2.0F);
  // Other code may change the value meanwhile: the rate adds to it.
  e.ensure<engine::Transform2D>().rotation = 10.0F;
  engine::updateAnimations(world, 6.0F);
  EXPECT_FLOAT_EQ(rotation(e), 11.0F);
  EXPECT_FALSE(std::isinf(engine::takeFrameDemand(world)));  // it keeps asking for frames
}

TEST_F(FieldAnimationTest, ATransitionMovesToEveryNewValue) {
  const flecs::entity e = world.entity().set<engine::Transform2D>({.position = {0, 0}});
  recordFinished(e);
  const engine::AnimatedField position = engine::field(&engine::Transform2D::position);
  engine::animate(e, engine::Transition{.field = position, .seconds = 1.0F, .ease = engine::ease::linear});
  engine::updateAnimations(world, 0.0F);
  EXPECT_FALSE(engine::animating(e, position));
  (void)engine::takeFrameDemand(world);
  engine::updateAnimations(world, 1.0F);
  EXPECT_TRUE(std::isinf(engine::takeFrameDemand(world)));  // at rest: no frames

  // Code sets a new value: it is shown moving there, starting from where it was.
  e.ensure<engine::Transform2D>().position = {100, 0};
  EXPECT_EQ(engine::animationTarget(e, position), glm::vec4(100, 0, 0, 0));
  engine::updateAnimations(world, 2.0F);
  EXPECT_EQ(e.get<engine::Transform2D>().position, glm::vec2(0, 0));
  EXPECT_TRUE(engine::animating(e, position));
  engine::updateAnimations(world, 2.5F);
  EXPECT_EQ(e.get<engine::Transform2D>().position, glm::vec2(50, 0));
  // A new value on the way: from where it is now.
  e.ensure<engine::Transform2D>().position = {50, 100};
  engine::updateAnimations(world, 2.75F);
  EXPECT_EQ(e.get<engine::Transform2D>().position, glm::vec2(50, 0));
  engine::updateAnimations(world, 3.25F);
  EXPECT_EQ(e.get<engine::Transform2D>().position, glm::vec2(50, 50));
  EXPECT_TRUE(finished.empty());
  engine::updateAnimations(world, 4.0F);
  EXPECT_EQ(e.get<engine::Transform2D>().position, glm::vec2(50, 100));
  EXPECT_EQ(finished.size(), 1U);
  EXPECT_FALSE(engine::animating(e, position));
}

TEST_F(FieldAnimationTest, AChangeAfterTheAnimationsRanIsPutBackUntilItMoves) {
  // Handlers run after updateAnimations; updateAnimationTargets (UiSystem::update calls
  // it after them) catches their changes before the frame is drawn.
  const flecs::entity e = world.entity().set<engine::Transform2D>({});
  engine::animate(e, engine::Transition{.field = rotationField, .seconds = 1.0F, .ease = engine::ease::linear});
  engine::updateAnimations(world, 0.0F);
  EXPECT_FALSE(engine::updateAnimationTargets(world));
  e.ensure<engine::Transform2D>().rotation = 4.0F;  // "a click handler"
  (void)engine::takeFrameDemand(world);
  EXPECT_TRUE(engine::updateAnimationTargets(world));
  EXPECT_EQ(rotation(e), 0.0F);
  EXPECT_EQ(engine::takeFrameDemand(world), 0.0F);
  EXPECT_EQ(engine::animationTarget(e, rotationField), glm::vec4(4, 0, 0, 0));
  engine::updateAnimations(world, 0.5F);
  EXPECT_FLOAT_EQ(rotation(e), 2.0F);
}

TEST_F(FieldAnimationTest, ASpringSettlesExactlyOnItsTarget) {
  const flecs::entity e = world.entity().set<engine::Transform2D>({});
  recordFinished(e);
  // Little damping: it overshoots.
  engine::animate(e, engine::Spring{.field = rotationField, .stiffness = 100.0F, .damping = 4.0F});
  engine::updateAnimations(world, 0.0F);
  e.ensure<engine::Transform2D>().rotation = 1.0F;
  float highest = 0.0F;
  float t = 0.0F;
  for (int i = 0; i < 600 && engine::animating(e, rotationField); ++i) {
    t += 1.0F / 60.0F;
    engine::updateAnimations(world, t);
    highest = std::max(highest, rotation(e));
  }
  EXPECT_GT(highest, 1.2F);
  EXPECT_EQ(rotation(e), 1.0F);
  EXPECT_EQ(finished.size(), 1U);
  EXPECT_LT(t, 5.0F);
}

TEST_F(FieldAnimationTest, ACriticallyDampedSpringDoesNotOvershootAndKeepsItsSpeedWhenRetargeted) {
  const flecs::entity e = world.entity().set<engine::Transform2D>({});
  engine::animate(e, engine::Spring{.field = rotationField, .stiffness = 100.0F, .damping = 20.0F});
  engine::updateAnimations(world, 0.0F);
  e.ensure<engine::Transform2D>().rotation = 1.0F;
  float t = 0.0F;
  float before = 0.0F;
  for (int i = 0; i < 6; ++i) {
    t += 1.0F / 60.0F;
    engine::updateAnimations(world, t);
    EXPECT_GE(rotation(e), before);
    before = rotation(e);
  }
  // Heading further the same way: it does not stop first.
  e.ensure<engine::Transform2D>().rotation = 2.0F;
  t += 1.0F / 60.0F;
  engine::updateAnimations(world, t);
  EXPECT_GT(rotation(e), before);
  for (int i = 0; i < 600 && engine::animating(e, rotationField); ++i) {
    t += 1.0F / 60.0F;
    engine::updateAnimations(world, t);
    EXPECT_LE(rotation(e), 2.0F);
  }
  EXPECT_EQ(rotation(e), 2.0F);
}

TEST_F(FieldAnimationTest, ANewAnimationOfAFieldReplacesTheOldOne) {
  const flecs::entity e = world.entity().set<engine::Transform2D>({});
  recordFinished(e);
  engine::animate(e, engine::spin(1.0F));
  engine::animate(e, engine::Tween{.field = engine::field(&engine::Transform2D::scale), .to = glm::vec2{2, 2},
                                   .seconds = 1.0F, .ease = engine::ease::linear});
  engine::animate(e, engine::Tween{.field = rotationField, .to = 1.0F, .seconds = 1.0F, .ease = engine::ease::linear});
  engine::updateAnimations(world, 0.0F);
  engine::updateAnimations(world, 0.5F);
  EXPECT_FLOAT_EQ(rotation(e), 0.5F);  // the tween, not the spin as well
  EXPECT_EQ(e.get<engine::Transform2D>().scale, glm::vec2(1.5F, 1.5F));
  engine::stopAnimation(e, rotationField);
  engine::updateAnimations(world, 0.75F);
  EXPECT_FLOAT_EQ(rotation(e), 0.5F);  // stays where it was
  EXPECT_EQ(e.get<engine::Transform2D>().scale, glm::vec2(1.75F, 1.75F));
  engine::stopAnimations(e);
  engine::updateAnimations(world, 2.0F);
  EXPECT_EQ(e.get<engine::Transform2D>().scale, glm::vec2(1.75F, 1.75F));
  EXPECT_TRUE(finished.empty());  // stopped animations do not finish
}

TEST_F(FieldAnimationTest, PausedAnimationsContinueWhereTheyWere) {
  const flecs::entity e = world.entity().set<engine::Transform2D>({});
  engine::animate(e, engine::Tween{.field = rotationField, .to = 1.0F, .seconds = 1.0F, .ease = engine::ease::linear});
  engine::updateAnimations(world, 0.0F);
  engine::updateAnimations(world, 0.25F);
  engine::pauseAnimations(e, true);
  (void)engine::takeFrameDemand(world);
  engine::updateAnimations(world, 5.0F);
  EXPECT_FLOAT_EQ(rotation(e), 0.25F);
  EXPECT_TRUE(std::isinf(engine::takeFrameDemand(world)));  // paused: no frames
  engine::pauseAnimations(e, false);
  engine::updateAnimations(world, 5.25F);
  EXPECT_FLOAT_EQ(rotation(e), 0.5F);
}

TEST_F(FieldAnimationTest, HiddenAnimationsMoveButAskForNoFrames) {
  const flecs::entity parent = world.entity().set<engine::Transform2D>({}).add<engine::Hidden>();
  const flecs::entity e = world.entity().child_of(parent).set<engine::Transform2D>({});
  engine::animate(e, engine::spin(1.0F));
  engine::updateAnimations(world, 0.0F);
  (void)engine::takeFrameDemand(world);
  engine::updateAnimations(world, 1.0F);
  EXPECT_FLOAT_EQ(rotation(e), 1.0F);
  EXPECT_TRUE(std::isinf(engine::takeFrameDemand(world)));
}

TEST_F(FieldAnimationTest, CustomFieldsAndChainingFromTheFinishedEvent) {
  // One component of a vector, through a named field.
  const engine::AnimatedField x = engine::field<float>(
      "position.x", [](flecs::entity e) { return e.get<engine::Transform2D>().position.x; },
      [](flecs::entity e, float v) { e.ensure<engine::Transform2D>().position.x = v; });
  const flecs::entity e = world.entity().set<engine::Transform2D>({.position = {0, 7}});
  // When it arrives, it goes on to the next step (from the handler).
  e.observe<engine::AnimationFinished>([x](flecs::entity self, engine::AnimationFinished& f) {
    if (f.is(x) && self.get<engine::Transform2D>().position.x == 10.0F) {
      engine::animate(self, engine::Tween{.field = x, .to = 0.0F, .seconds = 1.0F, .ease = engine::ease::linear});
    }
  });
  engine::animate(e, engine::Tween{.field = x, .to = 10.0F, .seconds = 1.0F, .ease = engine::ease::linear});
  engine::updateAnimations(world, 0.0F);
  engine::updateAnimations(world, 1.0F);
  EXPECT_EQ(e.get<engine::Transform2D>().position, glm::vec2(10, 7));
  engine::updateAnimations(world, 1.5F);
  engine::updateAnimations(world, 2.0F);
  EXPECT_EQ(e.get<engine::Transform2D>().position, glm::vec2(5, 7));
}

TEST_F(FieldAnimationTest, DeletedEntitiesLoseTheirAnimations) {
  const flecs::entity e = world.entity().set<engine::Transform2D>({});
  engine::animate(e, engine::spin(1.0F));
  engine::updateAnimations(world, 0.0F);
  e.destruct();
  engine::updateAnimations(world, 1.0F);
  // A new entity that may reuse the id (another generation) starts without them.
  const flecs::entity other = world.entity().set<engine::Transform2D>({});
  engine::updateAnimations(world, 2.0F);
  EXPECT_EQ(rotation(other), 0.0F);
  EXPECT_FALSE(engine::animating(other, rotationField));
}

TEST(EasingTest, CurvesStartAtZeroAndEndAtOne) {
  for (const engine::Easing& curve :
       {engine::Easing{engine::ease::linear}, engine::Easing{engine::ease::inQuad}, engine::Easing{engine::ease::outQuad},
        engine::Easing{engine::ease::inOutQuad}, engine::Easing{engine::ease::inCubic},
        engine::Easing{engine::ease::outCubic}, engine::Easing{engine::ease::inOutCubic},
        engine::Easing{engine::ease::inOutSine}, engine::Easing{engine::ease::outBack},
        engine::ease::cubicBezier(0.25F, 0.1F, 0.25F, 1.0F)}) {
    EXPECT_NEAR(curve(0.0F), 0.0F, 1e-6F);
    EXPECT_NEAR(curve(1.0F), 1.0F, 1e-6F);
  }
  EXPECT_FLOAT_EQ(engine::ease::inOutCubic(0.5F), 0.5F);
  EXPECT_GT(engine::ease::outBack(0.8F), 1.0F);  // overshoots
  // CSS "ease" at x = 0.5 is about 0.8024; cubic-bezier(0, 0, 1, 1) is linear.
  EXPECT_NEAR(engine::ease::cubicBezier(0.25F, 0.1F, 0.25F, 1.0F)(0.5F), 0.8024F, 1e-3F);
  EXPECT_NEAR(engine::ease::cubicBezier(0.0F, 0.0F, 1.0F, 1.0F)(0.3F), 0.3F, 1e-4F);
}

}  // namespace
