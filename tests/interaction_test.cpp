// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <numbers>

#include "plum/ecs/components.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/render/path.hpp"

namespace {

using plum::BoxVisual;
using plum::DrawOrder;
using plum::Interactive;
using plum::PointerState;
using plum::Transform2D;

class InteractionTest : public ::testing::Test {
 protected:
  void SetUp() override {
    plum::registerSceneComponents(world);
    plum::registerInteractionComponents(world);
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
    plum::updateWorldTransforms(root);
    return plum::pick(root, point);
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

  below.add<plum::Hidden>();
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
                                 .set<plum::ImageVisual>({.size = {32.0F, 32.0F}})
                                 .add<Interactive>();
  EXPECT_EQ(pickAt({110.0F, 90.0F}), icon);
  EXPECT_FALSE(pickAt({120.0F, 100.0F}).is_valid());
}

TEST_F(InteractionTest, RoundedImagesLeaveTheirCornersOut) {
  constexpr float kEighth = std::numbers::pi_v<float> / 4.0F;
  const flecs::entity avatar = world.entity()
                                   .child_of(root)
                                   .set<Transform2D>({.position = {100.0F, 100.0F}})
                                   .set<plum::ImageVisual>({.size = {40.0F, 40.0F}, .cornerRadii = {20, 0, 0, 0}})
                                   .add<Interactive>();
  EXPECT_FALSE(pickAt({83.0F, 83.0F}).is_valid());  // the one rounded corner
  EXPECT_EQ(pickAt({117.0F, 83.0F}), avatar);
  EXPECT_FALSE(plum::pickVisual(root, {83.0F, 83.0F}).is_valid());
  EXPECT_EQ(plum::pickVisual(root, {117.0F, 83.0F}), avatar);
  // Turned by 45 degrees: the rounded corner points up now, the square one to the right.
  avatar.set<Transform2D>({.position = {100.0F, 100.0F}, .rotation = kEighth});
  EXPECT_FALSE(pickAt({100.0F, 76.0F}).is_valid());
  EXPECT_EQ(pickAt({124.0F, 100.0F}), avatar);
  EXPECT_FALSE(plum::pickVisual(root, {100.0F, 76.0F}).is_valid());
  // Laid out: the corners of its rectangle, from its origin.
  avatar.set<Transform2D>({.position = {100.0F, 100.0F}}).set<plum::LayoutRect>({.size = {40.0F, 40.0F}});
  EXPECT_FALSE(pickAt({103.0F, 103.0F}).is_valid());
  EXPECT_EQ(pickAt({137.0F, 103.0F}), avatar);
  // With a box, the box's corners count.
  avatar.set<BoxVisual>({.size = {40.0F, 40.0F}});
  EXPECT_EQ(pickAt({103.0F, 103.0F}), avatar);
}

TEST_F(InteractionTest, PivotMovesTheBoxRelativeToTheOrigin) {
  const flecs::entity corner = button(root, {0.0F, 0.0F});
  corner.set<BoxVisual>({.size = {20.0F, 10.0F}, .pivot = {0.0F, 0.0F}});  // top-left at origin
  EXPECT_EQ(pickAt({15.0F, 5.0F}), corner);
  EXPECT_FALSE(pickAt({-5.0F, -2.0F}).is_valid());
}

// --- pickVisual: anything drawn, for tools ---

TEST_F(InteractionTest, PickVisualFindsWhatIsDrawnInteractiveOrNot) {
  const flecs::entity below = button(root, {50.0F, 50.0F}, {100.0F, 100.0F});
  const flecs::entity plain = world.entity().child_of(root).set<Transform2D>({.position = {50.0F, 50.0F}}).set<BoxVisual>(
      {.size = {20.0F, 10.0F}});  // drawn on top, not interactive
  plum::updateWorldTransforms(root);
  EXPECT_EQ(plum::pickVisual(root, {50.0F, 50.0F}), plain);
  EXPECT_EQ(plum::pick(root, {50.0F, 50.0F}), below);
  EXPECT_EQ(plum::pickVisual(root, {20.0F, 20.0F}), below);
  // A laid-out container without a visual counts by its rectangle (top-left at its origin).
  const flecs::entity column = world.entity().child_of(root).set<Transform2D>({.position = {200.0F, 0.0F}}).set<plum::LayoutRect>(
      {.size = {50.0F, 80.0F}});
  // A path by its control points, widened by half its stroke.
  plum::Path line;
  line.moveTo({0.0F, 0.0F}).lineTo({40.0F, 0.0F});
  const flecs::entity path = world.entity().child_of(root).set<Transform2D>({.position = {300.0F, 100.0F}}).set<plum::PathVisual>(
      {.path = line, .stroke = plum::Stroke{.width = 6.0F}});
  plum::updateWorldTransforms(root);
  EXPECT_EQ(plum::pickVisual(root, {240.0F, 70.0F}), column);
  EXPECT_EQ(plum::pickVisual(root, {320.0F, 102.0F}), path);
  EXPECT_FALSE(plum::pickVisual(root, {320.0F, 105.0F}).is_valid());
  plain.add<plum::Hidden>();
  EXPECT_EQ(plum::pickVisual(root, {50.0F, 50.0F}), below);
}

TEST_F(InteractionTest, PickVisualWorksInTheEntitysOwnTurnedAndScaledCoordinates) {
  // A 40x10 bar turned a quarter inside a parent scaled by 2: on screen 20 wide, 80 tall.
  const flecs::entity parent = world.entity().child_of(root).set<Transform2D>({.position = {100.0F, 100.0F}, .scale = {2.0F, 2.0F}});
  const flecs::entity bar = world.entity().child_of(parent).set<Transform2D>(
      {.rotation = std::numbers::pi_v<float> / 2.0F}).set<BoxVisual>({.size = {40.0F, 10.0F}});
  plum::updateWorldTransforms(root);
  EXPECT_EQ(plum::pickVisual(root, {100.0F, 138.0F}), bar);
  EXPECT_FALSE(plum::pickVisual(root, {120.0F, 100.0F}).is_valid());  // inside its upright 40x40 bounds, not drawn
  const std::optional<plum::VisualArea> area = plum::visualArea(bar);
  ASSERT_TRUE(area.has_value());
  EXPECT_EQ(area->size, (glm::vec2{40.0F, 10.0F}));  // its own coordinates
  EXPECT_FALSE(plum::visualArea(parent).has_value());  // draws nothing
}

// drawnBounds (placing, e.g. the Inspector's render view): the upright window rectangle
// around everything a subtree draws, turned children by their turned corners, what a
// clipping container holds only as far as its clip, hidden subtrees left out.
TEST_F(InteractionTest, DrawnBoundsSpanTheSubtreeAsDrawn) {
  const flecs::entity panel = world.entity().child_of(root).set<Transform2D>({.position = {100.0F, 100.0F}});
  EXPECT_FALSE(plum::drawnBounds(panel).has_value());  // draws nothing
  world.entity().child_of(panel).set<Transform2D>({.position = {10.0F, 0.0F}}).set<BoxVisual>({.size = {20.0F, 10.0F}});
  // A 40x10 bar turned a quarter about its center at (0, 50): upright 10 wide, 40 tall.
  world.entity().child_of(panel).set<Transform2D>(
      {.position = {0.0F, 50.0F}, .rotation = std::numbers::pi_v<float> / 2.0F}).set<BoxVisual>({.size = {40.0F, 10.0F}});
  // Hidden: left out.
  world.entity().child_of(panel).set<Transform2D>({.position = {500.0F, 0.0F}}).set<BoxVisual>({.size = {4.0F, 4.0F}}).add<plum::Hidden>();
  // A clipping container 30x30 at (-50, 0) whose content reaches far outside it.
  const flecs::entity clips = world.entity().child_of(panel).set<Transform2D>({.position = {-50.0F, 0.0F}})
      .set<plum::ClipsChildren>({.size = {30.0F, 30.0F}});
  world.entity().child_of(clips).set<Transform2D>({.position = {0.0F, -400.0F}}).set<BoxVisual>({.size = {10.0F, 10.0F}});
  plum::updateWorldTransforms(root);

  const std::optional<plum::ClipRect> bounds = plum::drawnBounds(panel);
  ASSERT_TRUE(bounds.has_value());
  // Boxes are centered on their origin: the box spans 100..120 x 95..105, the bar
  // 95..105 x 130..170, the clip 50..80 x 100..130.
  EXPECT_NEAR(bounds->min.x, 50.0F, 1e-3F);   // the clip's left edge
  EXPECT_NEAR(bounds->min.y, 95.0F, 1e-3F);   // the box's top
  EXPECT_NEAR(bounds->max.x, 120.0F, 1e-3F);  // the box's right edge
  EXPECT_NEAR(bounds->max.y, 170.0F, 1e-3F);  // the turned bar's bottom: 150 + 20
}

class PointerInteractionTest : public InteractionTest {
 protected:
  void frame(glm::vec2 position, bool down, bool inside = true) {
    plum::updateWorldTransforms(root);
    interaction.update(root, PointerState{.position = position, .primaryDown = down,
                                          .inside = inside});
  }

  plum::PointerInteraction interaction;
};

TEST_F(PointerInteractionTest, MovesHoveredToTheEntityUnderThePointer) {
  const flecs::entity a = button(root, {50.0F, 50.0F});
  const flecs::entity b = button(root, {150.0F, 50.0F});

  frame({50.0F, 50.0F}, false);
  EXPECT_TRUE(a.has<plum::Hovered>());
  frame({150.0F, 50.0F}, false);
  EXPECT_FALSE(a.has<plum::Hovered>());
  EXPECT_TRUE(b.has<plum::Hovered>());
  frame({150.0F, 50.0F}, false, /*inside=*/false);
  EXPECT_FALSE(b.has<plum::Hovered>());
}

TEST_F(PointerInteractionTest, PressAndReleaseOnTheSameEntityClicksOnce) {
  const flecs::entity a = button(root, {50.0F, 50.0F});
  int clicks = 0;
  glm::vec2 where{0.0F};
  a.observe<plum::Click>([&](plum::Click& click) {
    ++clicks;
    where = click.position;
  });

  frame({50.0F, 50.0F}, true);
  EXPECT_TRUE(a.has<plum::Pressed>());
  frame({52.0F, 51.0F}, true);  // held: no click yet
  EXPECT_EQ(clicks, 0);
  frame({52.0F, 51.0F}, false);
  EXPECT_EQ(clicks, 1);
  EXPECT_EQ(where, glm::vec2(52.0F, 51.0F));
  EXPECT_FALSE(a.has<plum::Pressed>());
  frame({52.0F, 51.0F}, false);
  EXPECT_EQ(clicks, 1);
}

TEST_F(PointerInteractionTest, ReleasingElsewhereCancelsTheClick) {
  const flecs::entity a = button(root, {50.0F, 50.0F});
  const flecs::entity b = button(root, {150.0F, 50.0F});
  int clicks = 0;
  a.observe<plum::Click>([&](plum::Click&) { ++clicks; });
  b.observe<plum::Click>([&](plum::Click&) { ++clicks; });

  frame({50.0F, 50.0F}, true);
  frame({150.0F, 50.0F}, true);
  frame({150.0F, 50.0F}, false);
  EXPECT_EQ(clicks, 0);
  EXPECT_FALSE(a.has<plum::Pressed>());
}

TEST_F(PointerInteractionTest, APressActsWhereTheButtonWentDown) {
  const flecs::entity a = button(root, {50.0F, 50.0F});
  const flecs::entity b = button(root, {150.0F, 50.0F});
  plum::updateWorldTransforms(root);
  // Pressed over a, the frame samples the pointer over b already.
  interaction.update(root, PointerState{.position = {150.0F, 50.0F}, .primaryDown = true,
                                        .inside = true, .pressPosition = glm::vec2{50.0F, 50.0F}});
  EXPECT_TRUE(a.has<plum::Pressed>());
  EXPECT_FALSE(b.has<plum::Pressed>());
  EXPECT_TRUE(b.has<plum::Hovered>());  // hover follows the current position
  EXPECT_EQ(interaction.pressTarget(), a);
}

// Event-based input: the window reports each button change with its position.
TEST_F(PointerInteractionTest, AClickShorterThanAFrameStillClicks) {
  const flecs::entity a = button(root, {50.0F, 50.0F});
  int clicks = 0;
  a.observe<plum::Click>([&](plum::Click&) { ++clicks; });
  plum::updateWorldTransforms(root);
  interaction.update(root, PointerState{.position = {50.0F, 50.0F}, .primaryDown = false, .inside = true,
                                        .buttonEvents = {{true, {50.0F, 50.0F}}, {false, {50.0F, 50.0F}}}});
  EXPECT_EQ(clicks, 1);
  EXPECT_TRUE(interaction.pressedThisFrame());
  EXPECT_EQ(interaction.pressTarget(), a);
  EXPECT_FALSE(a.has<plum::Pressed>());
}

TEST_F(PointerInteractionTest, TwoClicksInOneFrameClickTwice) {
  const flecs::entity a = button(root, {50.0F, 50.0F});
  int clicks = 0;
  a.observe<plum::Click>([&](plum::Click&) { ++clicks; });
  plum::updateWorldTransforms(root);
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
  a.observe<plum::Click>([&](plum::Click&) { ++clicksA; });
  b.observe<plum::Click>([&](plum::Click&) { ++clicksB; });
  frame({50.0F, 50.0F}, true);
  // Released over a, then moved over b before the frame sampled the pointer.
  interaction.update(root, PointerState{.position = {150.0F, 50.0F}, .inside = true,
                                        .buttonEvents = {{false, {51.0F, 50.0F}}}});
  EXPECT_EQ(clicksA, 1);
  EXPECT_EQ(clicksB, 0);
}

TEST_F(PointerInteractionTest, ADragWithinOneFrameMovesToTheReleasePoint) {
  const flecs::entity a = button(root, {50.0F, 50.0F}).set<plum::Draggable>({});
  int clicks = 0;
  int ends = 0;
  a.observe<plum::Click>([&](plum::Click&) { ++clicks; });
  a.observe<plum::DragEnd>([&](plum::DragEnd&) { ++ends; });
  plum::updateWorldTransforms(root);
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
