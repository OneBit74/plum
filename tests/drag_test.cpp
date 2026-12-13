#include <gtest/gtest.h>

#include <numbers>
#include <vector>

#include "engine/ecs/components.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/scene.hpp"

namespace {

using engine::BoxVisual;
using engine::Draggable;
using engine::PointerState;
using engine::Transform2D;

class DragTest : public ::testing::Test {
 protected:
  void SetUp() override {
    engine::registerSceneComponents(world);
    engine::registerInteractionComponents(world);
    root = world.entity().set<Transform2D>({});
  }

  flecs::entity box(flecs::entity parent, glm::vec2 position, glm::vec2 size = {40.0F, 20.0F}) {
    return world.entity()
        .child_of(parent)
        .set<Transform2D>({.position = position})
        .set<BoxVisual>({.size = size});
  }

  void frame(glm::vec2 position, bool down) {
    engine::updateWorldTransforms(root);
    interaction.update(root, PointerState{.position = position, .primaryDown = down, .inside = true});
  }

  static glm::vec2 positionOf(flecs::entity e) { return e.get<Transform2D>().position; }

  flecs::world world;
  flecs::entity root;
  engine::PointerInteraction interaction;
};

TEST_F(DragTest, AddingDraggableMakesTheEntityInteractive) {
  const flecs::entity a = box(root, {50, 50}).set<Draggable>({});
  EXPECT_TRUE(a.has<engine::Interactive>());
}

TEST_F(DragTest, TheEntityFollowsThePointerAndDoesNotClick) {
  const flecs::entity a = box(root, {50, 50}).set<Draggable>({});
  int clicks = 0;
  std::vector<std::string> events;
  a.observe<engine::Click>([&](engine::Click&) { ++clicks; });
  a.observe<engine::DragStart>([&](engine::DragStart& e) {
    events.push_back("start");
    EXPECT_EQ(e.target, a);
    EXPECT_EQ(e.position, glm::vec2(50, 50));
  });
  a.observe<engine::DragMove>([&](engine::DragMove& e) {
    events.push_back("move");
    EXPECT_EQ(e.position, positionOf(a));
  });
  a.observe<engine::DragEnd>([&](engine::DragEnd& e) {
    events.push_back("end");
    EXPECT_EQ(e.position, glm::vec2(80, 40));
  });

  frame({55, 52}, true);
  frame({70, 52}, true);
  EXPECT_TRUE(a.has<engine::Dragging>());
  EXPECT_EQ(interaction.dragging(), a);
  EXPECT_EQ(positionOf(a), glm::vec2(65, 50));
  // The world transform is updated in the same frame (no one-frame lag when drawing).
  EXPECT_EQ(glm::vec2(a.get<engine::WorldTransform2D>().matrix[2]), glm::vec2(65, 50));
  frame({85, 42}, true);
  frame({85, 42}, false);
  EXPECT_EQ(positionOf(a), glm::vec2(80, 40));
  EXPECT_FALSE(a.has<engine::Dragging>());
  EXPECT_FALSE(interaction.dragging().is_valid());
  EXPECT_EQ(clicks, 0);
  EXPECT_EQ(events, (std::vector<std::string>{"start", "move", "move", "end"}));
}

// The pointer is sampled once per frame: a fast hand presses the handle and is already
// off it when the frame polls. The press must still grab the handle, and the target must
// follow the whole movement since the press.
TEST_F(DragTest, AFastPressAndMoveStillGrabsTheHandle) {
  const flecs::entity a = box(root, {50, 50}).set<Draggable>({});
  engine::updateWorldTransforms(root);
  interaction.update(root, PointerState{.position = {120, 90}, .primaryDown = true, .inside = true,
                                        .pressPosition = glm::vec2{52, 51}});
  EXPECT_TRUE(a.has<engine::Pressed>());
  EXPECT_TRUE(a.has<engine::Dragging>());
  EXPECT_EQ(positionOf(a), glm::vec2(118, 89));
  EXPECT_EQ(interaction.pressTarget(), a);
  frame({130, 90}, true);
  EXPECT_EQ(positionOf(a), glm::vec2(128, 89));
  frame({130, 90}, false);
}

TEST_F(DragTest, MovementBelowTheThresholdStillClicks) {
  const flecs::entity a = box(root, {50, 50}).set<Draggable>({.threshold = 5.0F});
  int clicks = 0;
  bool started = false;
  a.observe<engine::Click>([&](engine::Click&) { ++clicks; });
  a.observe<engine::DragStart>([&](engine::DragStart&) { started = true; });

  frame({50, 50}, true);
  frame({53, 53}, true);  // 4.2 px
  frame({53, 53}, false);
  EXPECT_EQ(clicks, 1);
  EXPECT_FALSE(started);
  EXPECT_EQ(positionOf(a), glm::vec2(50, 50));
}

TEST_F(DragTest, AHandleMovesItsTarget) {
  const flecs::entity panel = box(root, {100, 100}, {200, 100});
  const flecs::entity header = box(panel, {0, -40}, {200, 20}).set<Draggable>({.target = panel});
  frame({100, 60}, true);
  frame({130, 80}, true);
  EXPECT_EQ(positionOf(panel), glm::vec2(130, 120));
  EXPECT_EQ(positionOf(header), glm::vec2(0, -40));
  EXPECT_TRUE(header.has<engine::Dragging>());
  frame({130, 80}, false);
}

TEST_F(DragTest, AxesAndLimitsConstrainThePosition) {
  const flecs::entity knob =
      box(root, {50, 50}).set<Draggable>({.vertical = false, .min = {0, 0}, .max = {100, 100}});
  frame({50, 50}, true);
  frame({80, 90}, true);
  EXPECT_EQ(positionOf(knob), glm::vec2(80, 50));  // vertical movement ignored
  frame({200, 90}, true);
  EXPECT_EQ(positionOf(knob), glm::vec2(100, 50));  // clamped
  frame({-200, 90}, true);
  EXPECT_EQ(positionOf(knob), glm::vec2(0, 50));
  frame({-200, 90}, false);
}

TEST_F(DragTest, FollowsThePointerUnderARotatedScaledParent) {
  // Parent rotated 90 degrees and scaled 2x: moving the pointer right by 20 screen pixels
  // is 10 units along the parent's -y axis.
  const flecs::entity parent = world.entity().child_of(root).set<Transform2D>(
      {.position = {200, 200}, .rotation = std::numbers::pi_v<float> / 2.0F, .scale = {2, 2}});
  const flecs::entity a = box(parent, {0, 0}, {20, 20}).set<Draggable>({});
  frame({200, 200}, true);
  frame({220, 200}, true);
  EXPECT_NEAR(positionOf(a).x, 0.0F, 1e-4F);
  EXPECT_NEAR(positionOf(a).y, -10.0F, 1e-4F);
  const glm::vec2 onScreen{a.get<engine::WorldTransform2D>().matrix[2]};
  EXPECT_NEAR(onScreen.x, 220.0F, 1e-3F);
  EXPECT_NEAR(onScreen.y, 200.0F, 1e-3F);
  frame({220, 200}, false);
}

// The grabbed point on the target in screen space, given the grab in target-local space.
glm::vec2 onScreen(flecs::entity e, glm::vec2 local) {
  return glm::vec2{e.get<engine::WorldTransform2D>().matrix * glm::vec3{local, 1.0F}};
}

TEST_F(DragTest, TheGrabbedPointStaysUnderThePointerWhileTheParentRotates) {
  const flecs::entity parent = world.entity().child_of(root).set<Transform2D>({.position = {200, 200}});
  const flecs::entity a = box(parent, {0, 0}, {40, 40}).set<Draggable>({});
  frame({210, 205}, true);  // grabbed at local (10, 5)
  for (int i = 1; i <= 4; ++i) {
    // The parent rotates and scales between frames (an animation), the pointer moves on.
    parent.set<Transform2D>({.position = {200, 200}, .rotation = 0.3F * static_cast<float>(i),
                             .scale = glm::vec2{1.0F + (0.1F * static_cast<float>(i))}});
    const glm::vec2 pointer{210.0F + (15.0F * static_cast<float>(i)), 205.0F - (7.0F * static_cast<float>(i))};
    frame(pointer, true);
    const glm::vec2 grabbed = onScreen(a, {10, 5});
    EXPECT_NEAR(grabbed.x, pointer.x, 1e-3F) << "frame " << i;
    EXPECT_NEAR(grabbed.y, pointer.y, 1e-3F) << "frame " << i;
  }
  frame({300, 300}, false);
}

TEST_F(DragTest, TheGrabbedPointStaysUnderThePointerWhileTheTargetRotates) {
  const flecs::entity a = box(root, {100, 100}, {60, 20}).set<Draggable>({});
  frame({120, 104}, true);  // grabbed at local (20, 4)
  for (int i = 1; i <= 4; ++i) {
    Transform2D& t = a.ensure<Transform2D>();
    t.rotation = 0.4F * static_cast<float>(i);  // the target spins while dragged
    t.scale = glm::vec2{1.0F + (0.2F * static_cast<float>(i))};
    const glm::vec2 pointer{120.0F + (10.0F * static_cast<float>(i)), 104.0F + (6.0F * static_cast<float>(i))};
    frame(pointer, true);
    const glm::vec2 grabbed = onScreen(a, {20, 4});
    EXPECT_NEAR(grabbed.x, pointer.x, 1e-3F) << "frame " << i;
    EXPECT_NEAR(grabbed.y, pointer.y, 1e-3F) << "frame " << i;
  }
  frame({300, 300}, false);
}

TEST_F(DragTest, DeletingTheTargetOrRemovingDraggableEndsTheDrag) {
  const flecs::entity target = box(root, {300, 300});
  const flecs::entity handle = box(root, {50, 50}).set<Draggable>({.target = target});
  int ends = 0;
  handle.observe<engine::DragEnd>([&](engine::DragEnd&) { ++ends; });
  frame({50, 50}, true);
  frame({70, 50}, true);
  target.destruct();
  frame({90, 50}, true);  // must not touch the deleted target
  EXPECT_EQ(ends, 1);
  EXPECT_FALSE(handle.has<engine::Dragging>());
  frame({90, 50}, false);

  const flecs::entity other = box(root, {150, 50}).set<Draggable>({});
  frame({150, 50}, true);
  frame({170, 50}, true);
  other.remove<Draggable>();
  frame({190, 50}, true);
  EXPECT_EQ(positionOf(other), glm::vec2(170, 50));
  EXPECT_FALSE(other.has<engine::Dragging>());
  frame({190, 50}, false);
}

}  // namespace
