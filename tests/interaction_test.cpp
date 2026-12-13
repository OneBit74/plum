#include <gtest/gtest.h>

#include <numbers>

#include "engine/ecs/components.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/scene.hpp"

namespace {

using engine::BoxVisual;
using engine::DrawOrder;
using engine::Interactive;
using engine::PointerState;
using engine::Transform2D;

class InteractionTest : public ::testing::Test {
 protected:
  void SetUp() override {
    engine::registerSceneComponents(world);
    engine::registerInteractionComponents(world);
    root = world.entity().set<Transform2D>({});
  }

  // An interactive box centered at `center` with the given size.
  flecs::entity button(flecs::entity parent, glm::vec2 center, glm::vec2 size = {20.0F, 10.0F}) {
    return world.entity()
        .child_of(parent)
        .set<Transform2D>({.position = center})
        .set<BoxVisual>({.size = size})
        .add<Interactive>();
  }

  flecs::entity pickAt(glm::vec2 point) {
    engine::updateWorldTransforms(root);
    return engine::pick(root, point);
  }

  flecs::world world;
  flecs::entity root;
};

TEST_F(InteractionTest, PicksTheBoxUnderThePoint) {
  const flecs::entity a = button(root, {50.0F, 50.0F});
  EXPECT_EQ(pickAt({55.0F, 52.0F}), a);
  EXPECT_FALSE(pickAt({75.0F, 50.0F}).is_valid());  // right of the 20 px wide box
}

TEST_F(InteractionTest, PicksTheTopmostInDrawOrder) {
  const flecs::entity first = button(root, {50.0F, 50.0F});
  const flecs::entity later = button(root, {50.0F, 50.0F});
  EXPECT_EQ(pickAt({50.0F, 50.0F}), later);  // later sibling draws on top

  first.set<DrawOrder>({.z = 1.0F});
  EXPECT_EQ(pickAt({50.0F, 50.0F}), first);  // higher z wins

  later.set<DrawOrder>({.layer = 1});
  EXPECT_EQ(pickAt({50.0F, 50.0F}), later);  // higher layer beats z
}

TEST_F(InteractionTest, ChildrenAreAboveTheirParent) {
  const flecs::entity panel = button(root, {50.0F, 50.0F}, {100.0F, 100.0F});
  const flecs::entity inner = button(panel, {0.0F, 0.0F});
  EXPECT_EQ(pickAt({50.0F, 50.0F}), inner);
  EXPECT_EQ(pickAt({20.0F, 20.0F}), panel);
}

TEST_F(InteractionTest, IgnoresNonInteractiveAndHiddenEntities) {
  const flecs::entity below = button(root, {50.0F, 50.0F});
  world.entity().child_of(root).set<Transform2D>({.position = {50.0F, 50.0F}}).set<BoxVisual>(
      {.size = {20.0F, 10.0F}});  // drawn on top but not interactive
  EXPECT_EQ(pickAt({50.0F, 50.0F}), below);

  below.add<engine::Hidden>();
  EXPECT_FALSE(pickAt({50.0F, 50.0F}).is_valid());
}

TEST_F(InteractionTest, HitsRotatedBoxesWhereTheyAreDrawn) {
  // A 40x10 box turned a quarter: on screen it is 10 wide and 40 tall.
  const flecs::entity bar = button(root, {100.0F, 100.0F}, {40.0F, 10.0F});
  bar.set<Transform2D>({.position = {100.0F, 100.0F}, .rotation = std::numbers::pi_v<float> / 2.0F});
  EXPECT_EQ(pickAt({100.0F, 118.0F}), bar);
  EXPECT_FALSE(pickAt({118.0F, 100.0F}).is_valid());
}

TEST_F(InteractionTest, ImagesAreHitWhenTheyHaveNoBox) {
  const flecs::entity icon = world.entity()
                                 .child_of(root)
                                 .set<Transform2D>({.position = {100.0F, 100.0F}})
                                 .set<engine::ImageVisual>({.size = {32.0F, 32.0F}})
                                 .add<Interactive>();
  EXPECT_EQ(pickAt({110.0F, 90.0F}), icon);
  EXPECT_FALSE(pickAt({120.0F, 100.0F}).is_valid());
}

TEST_F(InteractionTest, PivotMovesTheBoxRelativeToTheOrigin) {
  const flecs::entity corner = button(root, {0.0F, 0.0F});
  corner.set<BoxVisual>({.size = {20.0F, 10.0F}, .pivot = {0.0F, 0.0F}});  // top-left at origin
  EXPECT_EQ(pickAt({15.0F, 5.0F}), corner);
  EXPECT_FALSE(pickAt({-5.0F, -2.0F}).is_valid());
}

class PointerInteractionTest : public InteractionTest {
 protected:
  void frame(glm::vec2 position, bool down, bool inside = true) {
    engine::updateWorldTransforms(root);
    interaction.update(root, PointerState{.position = position, .primaryDown = down,
                                          .inside = inside});
  }

  engine::PointerInteraction interaction;
};

TEST_F(PointerInteractionTest, MovesHoveredToTheEntityUnderThePointer) {
  const flecs::entity a = button(root, {50.0F, 50.0F});
  const flecs::entity b = button(root, {150.0F, 50.0F});

  frame({50.0F, 50.0F}, false);
  EXPECT_TRUE(a.has<engine::Hovered>());
  frame({150.0F, 50.0F}, false);
  EXPECT_FALSE(a.has<engine::Hovered>());
  EXPECT_TRUE(b.has<engine::Hovered>());
  frame({150.0F, 50.0F}, false, /*inside=*/false);
  EXPECT_FALSE(b.has<engine::Hovered>());
}

TEST_F(PointerInteractionTest, PressAndReleaseOnTheSameEntityClicksOnce) {
  const flecs::entity a = button(root, {50.0F, 50.0F});
  int clicks = 0;
  glm::vec2 where{0.0F};
  a.observe<engine::Click>([&](engine::Click& click) {
    ++clicks;
    where = click.position;
  });

  frame({50.0F, 50.0F}, true);
  EXPECT_TRUE(a.has<engine::Pressed>());
  frame({52.0F, 51.0F}, true);  // held: no click yet
  EXPECT_EQ(clicks, 0);
  frame({52.0F, 51.0F}, false);
  EXPECT_EQ(clicks, 1);
  EXPECT_EQ(where, glm::vec2(52.0F, 51.0F));
  EXPECT_FALSE(a.has<engine::Pressed>());
  frame({52.0F, 51.0F}, false);
  EXPECT_EQ(clicks, 1);
}

TEST_F(PointerInteractionTest, ReleasingElsewhereCancelsTheClick) {
  const flecs::entity a = button(root, {50.0F, 50.0F});
  const flecs::entity b = button(root, {150.0F, 50.0F});
  int clicks = 0;
  a.observe<engine::Click>([&](engine::Click&) { ++clicks; });
  b.observe<engine::Click>([&](engine::Click&) { ++clicks; });

  frame({50.0F, 50.0F}, true);
  frame({150.0F, 50.0F}, true);
  frame({150.0F, 50.0F}, false);
  EXPECT_EQ(clicks, 0);
  EXPECT_FALSE(a.has<engine::Pressed>());
}

TEST_F(PointerInteractionTest, APressActsWhereTheButtonWentDown) {
  const flecs::entity a = button(root, {50.0F, 50.0F});
  const flecs::entity b = button(root, {150.0F, 50.0F});
  engine::updateWorldTransforms(root);
  // Pressed over a, the frame samples the pointer over b already.
  interaction.update(root, PointerState{.position = {150.0F, 50.0F}, .primaryDown = true,
                                        .inside = true, .pressPosition = glm::vec2{50.0F, 50.0F}});
  EXPECT_TRUE(a.has<engine::Pressed>());
  EXPECT_FALSE(b.has<engine::Pressed>());
  EXPECT_TRUE(b.has<engine::Hovered>());  // hover follows the current position
  EXPECT_EQ(interaction.pressTarget(), a);
}

// Event-based input: the window reports each button change with its position.
TEST_F(PointerInteractionTest, AClickShorterThanAFrameStillClicks) {
  const flecs::entity a = button(root, {50.0F, 50.0F});
  int clicks = 0;
  a.observe<engine::Click>([&](engine::Click&) { ++clicks; });
  engine::updateWorldTransforms(root);
  interaction.update(root, PointerState{.position = {50.0F, 50.0F}, .primaryDown = false, .inside = true,
                                        .buttonEvents = {{true, {50.0F, 50.0F}}, {false, {50.0F, 50.0F}}}});
  EXPECT_EQ(clicks, 1);
  EXPECT_TRUE(interaction.pressedThisFrame());
  EXPECT_EQ(interaction.pressTarget(), a);
  EXPECT_FALSE(a.has<engine::Pressed>());
}

TEST_F(PointerInteractionTest, TwoClicksInOneFrameClickTwice) {
  const flecs::entity a = button(root, {50.0F, 50.0F});
  int clicks = 0;
  a.observe<engine::Click>([&](engine::Click&) { ++clicks; });
  engine::updateWorldTransforms(root);
  const glm::vec2 p{50.0F, 50.0F};
  interaction.update(root, PointerState{.position = p, .inside = true,
                                        .buttonEvents = {{true, p}, {false, p}, {true, p}, {false, p}}});
  EXPECT_EQ(clicks, 2);
}

TEST_F(PointerInteractionTest, AReleaseActsWhereItHappened) {
  const flecs::entity a = button(root, {50.0F, 50.0F});
  const flecs::entity b = button(root, {150.0F, 50.0F});
  int clicksA = 0;
  int clicksB = 0;
  a.observe<engine::Click>([&](engine::Click&) { ++clicksA; });
  b.observe<engine::Click>([&](engine::Click&) { ++clicksB; });
  frame({50.0F, 50.0F}, true);
  // Released over a, then moved over b before the frame sampled the pointer.
  interaction.update(root, PointerState{.position = {150.0F, 50.0F}, .inside = true,
                                        .buttonEvents = {{false, {51.0F, 50.0F}}}});
  EXPECT_EQ(clicksA, 1);
  EXPECT_EQ(clicksB, 0);
}

TEST_F(PointerInteractionTest, ADragWithinOneFrameMovesToTheReleasePoint) {
  const flecs::entity a = button(root, {50.0F, 50.0F}).set<engine::Draggable>({});
  int clicks = 0;
  int ends = 0;
  a.observe<engine::Click>([&](engine::Click&) { ++clicks; });
  a.observe<engine::DragEnd>([&](engine::DragEnd&) { ++ends; });
  engine::updateWorldTransforms(root);
  interaction.update(root, PointerState{.position = {90.0F, 70.0F}, .inside = true,
                                        .buttonEvents = {{true, {50.0F, 50.0F}}, {false, {80.0F, 60.0F}}}});
  EXPECT_EQ(a.get<Transform2D>().position, glm::vec2(80.0F, 60.0F));
  EXPECT_EQ(ends, 1);
  EXPECT_EQ(clicks, 0);
}

TEST_F(PointerInteractionTest, SurvivesDeletedEntities) {
  const flecs::entity a = button(root, {50.0F, 50.0F});
  frame({50.0F, 50.0F}, true);
  a.destruct();
  frame({50.0F, 50.0F}, false);  // must not touch the deleted entity
  EXPECT_FALSE(interaction.hovered().is_valid());
}

}  // namespace
