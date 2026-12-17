#include <gtest/gtest.h>

#include <vector>

#include "engine/ecs/components.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/modal.hpp"
#include "engine/ecs/scene.hpp"
#include "mocks.hpp"

namespace {

using engine::BoxVisual;
using engine::DrawOrder;
using engine::StackingContext;
using engine::Transform2D;
using ::testing::_;
using ::testing::NiceMock;

// Two overlapping windows (stacking contexts) A and B, 200 x 200 at (100, 100) and
// (200, 200), each with a child; A's child has a high z.
class StackingTest : public ::testing::Test {
 protected:
  void SetUp() override {
    engine::registerSceneComponents(world);
    engine::registerInteractionComponents(world);
    root = world.entity().set<Transform2D>({});
    a = window({100, 100});
    b = window({200, 200});
    aChild = button(a, {70, 70}, /*z=*/50.0F);  // at (170, 170): inside B (100..300)
    bChild = button(b, {0, 0}, 0.0F);
    ON_CALL(renderer, drawBox(_)).WillByDefault([this](const engine::Box& box) { boxes.push_back(box); });
  }

  flecs::entity window(glm::vec2 center) {
    return world.entity()
        .child_of(root)
        .set<Transform2D>({.position = center})
        .set<BoxVisual>({.size = {200, 200}})
        .set<DrawOrder>({.layer = 3})
        .set<StackingContext>({});
  }
  flecs::entity button(flecs::entity parent, glm::vec2 at, float z) {
    return world.entity()
        .child_of(parent)
        .set<Transform2D>({.position = at})
        .set<BoxVisual>({.size = {20, 20}})
        .set<DrawOrder>({.layer = 9, .z = z})  // the window's layer wins
        .add<engine::Interactive>();
  }
  void frame(glm::vec2 at, bool down) {
    engine::updateWorldTransforms(root);
    pointer.update(root, {.position = at, .primaryDown = down, .inside = true});
  }

  flecs::world world;
  NiceMock<engine::testing_support::MockRenderer> renderer;
  std::vector<engine::Box> boxes;
  engine::PointerInteraction pointer;
  flecs::entity root, a, b, aChild, bChild;
};

TEST_F(StackingTest, NewWindowsOpenInFront) {
  EXPECT_LT(a.get<StackingContext>().order, b.get<StackingContext>().order);
}

TEST_F(StackingTest, AWindowAndItsChildrenDrawAsOneUnit) {
  engine::renderScene(root, renderer);
  ASSERT_EQ(boxes.size(), 4U);
  for (const engine::Box& box : boxes) {
    EXPECT_EQ(box.layer, 3U);  // the children's own layer 9 is replaced
  }
  // Everything of A sorts before everything of B, although A's child has z 50.
  const std::uint16_t stackA = boxes[0].stack;
  const std::uint16_t stackB = boxes[2].stack;
  EXPECT_LT(stackA, stackB);
  EXPECT_EQ(boxes[1].stack, stackA);
  EXPECT_EQ(boxes[3].stack, stackB);
  EXPECT_EQ(boxes[1].z, 50.0F);
  const engine::EffectiveDrawOrder order = engine::effectiveDrawOrder(aChild);
  EXPECT_EQ(order.layer, 3U);
  EXPECT_EQ(order.stack, stackA);
  EXPECT_EQ(order.z, 50.0F);
}

TEST_F(StackingTest, AWindowInFrontBlocksThePointer) {
  // aChild sits at (170, 170), inside B (100..300): B is in front, so it cannot be hit.
  engine::updateWorldTransforms(root);
  EXPECT_FALSE(engine::pick(root, {170, 170}).is_valid());
  EXPECT_EQ(engine::pickTopmost(root, {170, 170}), b);
  EXPECT_EQ(engine::pick(root, {200, 200}), bChild);
  // Outside B, A's area is still A's.
  EXPECT_EQ(engine::stackingContextOf(engine::pickTopmost(root, {50, 50})), a);
}

TEST_F(StackingTest, PressingAWindowBringsItToTheFront) {
  int clicks = 0;
  aChild.observe<engine::Click>([&](engine::Click&) { ++clicks; });
  frame({50, 50}, true);  // on A's own area (outside B)
  frame({50, 50}, false);
  EXPECT_GT(a.get<StackingContext>().order, b.get<StackingContext>().order);
  frame({170, 170}, true);  // now A is in front: its child can be pressed
  frame({170, 170}, false);
  EXPECT_EQ(clicks, 1);
}

TEST_F(StackingTest, RaiseOnPressCanBeTurnedOff) {
  a.ensure<StackingContext>().raiseOnPress = false;
  const std::uint16_t before = a.get<StackingContext>().order;
  frame({50, 50}, true);
  frame({50, 50}, false);
  EXPECT_EQ(a.get<StackingContext>().order, before);
}

TEST_F(StackingTest, OrdersAreRenumberedBeforeTheyRunOut) {
  a.ensure<StackingContext>().order = 0xFFFE;
  engine::bringToFront(b);
  EXPECT_GT(b.get<StackingContext>().order, a.get<StackingContext>().order);
  EXPECT_LT(b.get<StackingContext>().order, 0xFFFF);
}

// Nested contexts: sub-windows N1 and N2 inside A (N2 opened last, so in front of N1),
// overlapping each other and aChild.
class NestedStackingTest : public StackingTest {
 protected:
  void SetUp() override {
    StackingTest::SetUp();
    n1 = nested(a, {60, 60});   // (140..180, 140..180) in the world
    n2 = nested(a, {80, 80});   // (160..200, 160..200)
    n1Child = button(n1, {0, 0}, 0.0F);
  }
  flecs::entity nested(flecs::entity parent, glm::vec2 at) {
    return world.entity()
        .child_of(parent)
        .set<Transform2D>({.position = at})
        .set<BoxVisual>({.size = {40, 40}})
        .set<DrawOrder>({.layer = 7})  // the outer window's layer wins
        .set<StackingContext>({});
  }
  std::uint16_t stackOf(flecs::entity e) { return engine::effectiveDrawOrder(e).stack; }

  flecs::entity n1, n2, n1Child;
};

TEST_F(NestedStackingTest, NestedWindowsDrawInFrontOfTheirParentAndBehindTheNextWindow) {
  EXPECT_LT(stackOf(a), stackOf(n1));
  EXPECT_LT(stackOf(n1), stackOf(n2));
  EXPECT_LT(stackOf(n2), stackOf(b));
  // aChild's z 50 does not lift it over the nested windows.
  EXPECT_LT(stackOf(aChild), stackOf(n1));
  boxes.clear();
  engine::renderScene(root, renderer);
  for (const engine::Box& box : boxes) {
    EXPECT_EQ(box.layer, 3U);
  }
  const engine::EffectiveDrawOrder child = engine::effectiveDrawOrder(n1Child);
  EXPECT_EQ(child.layer, 3U);
  EXPECT_EQ(child.stack, stackOf(n1));
}

TEST_F(NestedStackingTest, ANestedWindowBlocksItsParentsContent) {
  b.set<Transform2D>({.position = {600, 600}});  // out of the way
  engine::updateWorldTransforms(root);
  // aChild spans (160..180); N2 covers it.
  EXPECT_FALSE(engine::pick(root, {175, 175}).is_valid());
  EXPECT_EQ(engine::pickTopmost(root, {175, 175}), n2);
  EXPECT_EQ(engine::pick(root, {150, 150}), n1Child);
}

TEST_F(NestedStackingTest, PressingANestedWindowRaisesItAndItsParent) {
  b.set<Transform2D>({.position = {600, 600}});  // B stays in front, but not over N1
  frame({145, 145}, true);  // on N1 (N2 starts at 160)
  frame({145, 145}, false);
  EXPECT_GT(a.get<StackingContext>().order, b.get<StackingContext>().order);
  EXPECT_GT(n1.get<StackingContext>().order, n2.get<StackingContext>().order);
  EXPECT_GT(stackOf(n1), stackOf(n2));
  EXPECT_GT(stackOf(n2), stackOf(b));  // A's whole tree is in front of B now
}

TEST_F(NestedStackingTest, RaisingTheParentKeepsTheOrderInside) {
  engine::bringToFront(b);
  engine::bringToFront(a);
  EXPECT_LT(stackOf(n1), stackOf(n2));
  EXPECT_LT(stackOf(b), stackOf(a));
}

TEST_F(NestedStackingTest, BringToFrontRaisesTheContextsAroundIt) {
  engine::bringToFront(n1);
  EXPECT_GT(stackOf(n1), stackOf(n2));
  EXPECT_GT(stackOf(n1), stackOf(b));
}

TEST_F(NestedStackingTest, NestedOrdersAreRenumberedAmongSiblingsOnly) {
  n2.ensure<StackingContext>().order = 0xFFFE;
  engine::bringToFront(n1);
  EXPECT_GT(n1.get<StackingContext>().order, n2.get<StackingContext>().order);
  EXPECT_LT(n1.get<StackingContext>().order, 0xFFFF);
}

TEST_F(NestedStackingTest, ReparentingMovesAWindowIntoAnotherTree) {
  n1.child_of(b);
  EXPECT_GT(stackOf(n1), stackOf(b));
  EXPECT_LT(stackOf(n2), stackOf(b));
  n1.remove<StackingContext>();
  EXPECT_EQ(stackOf(n1Child), stackOf(b));
}

TEST_F(NestedStackingTest, AModalInsideAWindowIsNotNested) {
  const flecs::entity modal = world.entity().child_of(a).set<Transform2D>({}).set<DrawOrder>({.layer = 3}).add<engine::Modal>();
  modal.set<StackingContext>({});
  EXPECT_GT(stackOf(modal), stackOf(b));
}

TEST_F(StackingTest, FocusMovingIntoAWindowBringsItToTheFront) {
  engine::FocusManager focus;
  aChild.add<engine::Focusable>();
  bChild.add<engine::Focusable>();
  ASSERT_LT(a.get<StackingContext>().order, b.get<StackingContext>().order);
  focus.focus(aChild);  // Tab or code: no press
  EXPECT_GT(a.get<StackingContext>().order, b.get<StackingContext>().order);
  const std::uint16_t order = a.get<StackingContext>().order;
  focus.focus({});
  focus.focus(aChild);
  EXPECT_EQ(a.get<StackingContext>().order, order);  // already in front: unchanged

  b.ensure<StackingContext>().raiseOnPress = false;  // windows that stay put
  focus.focus(bChild);
  EXPECT_GT(a.get<StackingContext>().order, b.get<StackingContext>().order);
}

}  // namespace
