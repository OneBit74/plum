// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <cstdint>
#include <numbers>
#include <utility>
#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "mocks.hpp"
#include "plum/ecs/scene.hpp"

namespace {

using plum::BoxVisual;
using plum::Draggable;
using plum::PointerState;
using plum::Transform2D;

class DragTest : public ::testing::Test {
 protected:
  void SetUp() override {
    plum::registerSceneComponents(world);
    plum::registerInteractionComponents(world);
    root = world.entity().set<Transform2D>({});
  }

  flecs::entity box(flecs::entity parent, glm::vec2 position, glm::vec2 size = {40.0F, 20.0F}) {
    return world.entity()
        .child_of(parent)
        .set<Transform2D>({.position = position})
        .set<BoxVisual>({.size = size});
  }

  void frame(glm::vec2 position, bool down) {
    plum::updateWorldTransforms(root);
    interaction.update(root, PointerState{.position = position, .primaryDown = down, .inside = true});
  }

  static glm::vec2 positionOf(flecs::entity e) { return e.get<Transform2D>().position; }

  flecs::world world;
  flecs::entity root;
  plum::PointerInteraction interaction;
};

TEST_F(DragTest, AddingDraggableMakesTheEntityInteractive) {
  const flecs::entity a = box(root, {50, 50}).set<Draggable>({});
  EXPECT_TRUE(a.has<plum::Interactive>());
}

TEST_F(DragTest, TheEntityFollowsThePointerAndDoesNotClick) {
  const flecs::entity a = box(root, {50, 50}).set<Draggable>({});
  int clicks = 0;
  std::vector<std::string> events;
  a.observe<plum::Click>([&](plum::Click&) { ++clicks; });
  a.observe<plum::DragStart>([&](plum::DragStart& e) {
    events.push_back("start");
    EXPECT_EQ(e.target, a);
    EXPECT_EQ(e.position, glm::vec2(50, 50));
  });
  a.observe<plum::DragMove>([&](plum::DragMove& e) {
    events.push_back("move");
    EXPECT_EQ(e.position, positionOf(a));
  });
  a.observe<plum::DragEnd>([&](plum::DragEnd& e) {
    events.push_back("end");
    EXPECT_EQ(e.position, glm::vec2(80, 40));
  });

  frame({55, 52}, true);
  frame({70, 52}, true);
  EXPECT_TRUE(a.has<plum::Dragging>());
  EXPECT_EQ(interaction.dragging(), a);
  EXPECT_EQ(positionOf(a), glm::vec2(65, 50));
  // The world transform is updated in the same frame (no one-frame lag when drawing).
  EXPECT_EQ(glm::vec2(a.get<plum::WorldTransform2D>().matrix[2]), glm::vec2(65, 50));
  frame({85, 42}, true);
  frame({85, 42}, false);
  EXPECT_EQ(positionOf(a), glm::vec2(80, 40));
  EXPECT_FALSE(a.has<plum::Dragging>());
  EXPECT_FALSE(interaction.dragging().is_valid());
  EXPECT_EQ(clicks, 0);
  EXPECT_EQ(events, (std::vector<std::string>{"start", "move", "move", "end"}));
}

// The pointer is sampled once per frame: a fast hand presses the handle and is already
// off it when the frame polls. The press must still grab the handle, and the target must
// follow the whole movement since the press.
TEST_F(DragTest, AFastPressAndMoveStillGrabsTheHandle) {
  const flecs::entity a = box(root, {50, 50}).set<Draggable>({});
  plum::updateWorldTransforms(root);
  interaction.update(root, PointerState{.position = {120, 90}, .primaryDown = true, .inside = true,
                                        .pressPosition = glm::vec2{52, 51}});
  EXPECT_TRUE(a.has<plum::Pressed>());
  EXPECT_TRUE(a.has<plum::Dragging>());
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
  a.observe<plum::Click>([&](plum::Click&) { ++clicks; });
  a.observe<plum::DragStart>([&](plum::DragStart&) { started = true; });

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
  EXPECT_TRUE(header.has<plum::Dragging>());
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

// confine: the target's shape stays inside the parent's rect (here ClipsChildren 200 x 100
// at the origin). The box is 40 x 20 around its centre (BoxVisual's default pivot).
class ConfineTest : public DragTest {
 protected:
  flecs::entity area() {
    return world.entity().child_of(root).set<Transform2D>({}).set<plum::ClipsChildren>({.size = {200, 100}});
  }
  // The upright extent of `e`'s box in window pixels (its four corners through its world).
  static std::pair<glm::vec2, glm::vec2> extent(flecs::entity e) {
    const glm::mat3 world = e.get<plum::WorldTransform2D>().matrix;
    const glm::vec2 half = e.get<BoxVisual>().size * 0.5F;
    glm::vec2 lo{1e9F};
    glm::vec2 hi{-1e9F};
    for (const glm::vec2 c : {glm::vec2{-1, -1}, glm::vec2{1, -1}, glm::vec2{1, 1}, glm::vec2{-1, 1}}) {
      const glm::vec2 at{world * glm::vec3{c * half, 1.0F}};
      lo = glm::min(lo, at);
      hi = glm::max(hi, at);
    }
    return {lo, hi};
  }
  // Drags `e` (grabbed at its centre) far towards `direction` and back far the other way,
  // returning the extents at both ends.
  std::pair<std::pair<glm::vec2, glm::vec2>, std::pair<glm::vec2, glm::vec2>> pushBothWays(flecs::entity e) {
    plum::updateWorldTransforms(root);
    const glm::vec2 grab{e.get<plum::WorldTransform2D>().matrix[2]};
    frame(grab, true);
    frame(grab + glm::vec2{500, 500}, true);
    const auto far = extent(e);
    frame(grab + glm::vec2{-500, -500}, true);
    const auto near = extent(e);
    frame(grab + glm::vec2{-500, -500}, false);
    return {far, near};
  }
};

TEST_F(ConfineTest, AnUprightBoxStopsAtTheEdges) {
  const flecs::entity a = box(area(), {100, 50}).set<Draggable>({.confine = true});
  const auto [far, near] = pushBothWays(a);
  EXPECT_EQ(far.second, glm::vec2(200, 100));
  EXPECT_EQ(near.first, glm::vec2(0, 0));
  EXPECT_EQ(positionOf(a), glm::vec2(20, 10));
}

// The turned box stops when its outermost corner reaches the edge, on every side.
TEST_F(ConfineTest, ATurnedBoxStopsWithItsCornersAtTheEdges) {
  const flecs::entity a = box(area(), {100, 50}).set<Draggable>({.confine = true});
  a.ensure<Transform2D>().rotation = 0.35F;
  const auto [far, near] = pushBothWays(a);
  EXPECT_NEAR(far.second.x, 200.0F, 1e-3F);
  EXPECT_NEAR(far.second.y, 100.0F, 1e-3F);
  EXPECT_NEAR(near.first.x, 0.0F, 1e-3F);
  EXPECT_NEAR(near.first.y, 0.0F, 1e-3F);
}

TEST_F(ConfineTest, AScaledBoxUnderALaidOutParentAndOwnLimits) {
  // A laid-out parent: its LayoutRect is the area (the box's own pivot is its top-left).
  const flecs::entity parent = world.entity().child_of(root).set<Transform2D>({.position = {10, 10}})
                                   .set<plum::LayoutRect>({.size = {150, 80}});
  const flecs::entity a = world.entity().child_of(parent)
                              .set<Transform2D>({.position = {20, 20}, .scale = {2, 1}})
                              .set<BoxVisual>({.size = {20, 10}, .pivot = {0, 0}})
                              .set<Draggable>({.max = {1000, 50}, .confine = true});
  plum::updateWorldTransforms(root);
  frame({45, 35}, true);
  frame({545, 535}, true);
  EXPECT_EQ(positionOf(a), glm::vec2(110, 50));  // 150 - 2 x 20 across; max.y 50 is tighter than 70
  frame({-500, -500}, true);
  EXPECT_EQ(positionOf(a), glm::vec2(0, 0));
  frame({-500, -500}, false);
}

TEST_F(ConfineTest, ATargetLargerThanTheAreaKeepsItsTopLeftInside) {
  const flecs::entity a = world.entity().child_of(area())
                              .set<Transform2D>({.position = {0, 0}})
                              .set<BoxVisual>({.size = {300, 50}, .pivot = {0, 0}})
                              .set<Draggable>({.confine = true});
  frame({10, 10}, true);
  frame({60, 30}, true);
  EXPECT_EQ(positionOf(a), glm::vec2(0, 20));  // no room across: stays at the left edge
  frame({60, 30}, false);
}

TEST_F(ConfineTest, WithoutAParentRectNothingIsConfined) {
  const flecs::entity a = box(root, {50, 50}).set<Draggable>({.confine = true});
  frame({50, 50}, true);
  frame({-100, 400}, true);
  EXPECT_EQ(positionOf(a), glm::vec2(-100, 400));
  frame({-100, 400}, false);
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
  const glm::vec2 onScreen{a.get<plum::WorldTransform2D>().matrix[2]};
  EXPECT_NEAR(onScreen.x, 220.0F, 1e-3F);
  EXPECT_NEAR(onScreen.y, 200.0F, 1e-3F);
  frame({220, 200}, false);
}

// The grabbed point on the target in screen space, given the grab in target-local space.
glm::vec2 onScreen(flecs::entity e, glm::vec2 local) {
  return glm::vec2{e.get<plum::WorldTransform2D>().matrix * glm::vec3{local, 1.0F}};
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
  handle.observe<plum::DragEnd>([&](plum::DragEnd&) { ++ends; });
  frame({50, 50}, true);
  frame({70, 50}, true);
  target.destruct();
  frame({90, 50}, true);  // must not touch the deleted target
  EXPECT_EQ(ends, 1);
  EXPECT_FALSE(handle.has<plum::Dragging>());
  frame({90, 50}, false);

  const flecs::entity other = box(root, {150, 50}).set<Draggable>({});
  frame({150, 50}, true);
  frame({170, 50}, true);
  other.remove<Draggable>();
  frame({190, 50}, true);
  EXPECT_EQ(positionOf(other), glm::vec2(170, 50));
  EXPECT_FALSE(other.has<plum::Dragging>());
  frame({190, 50}, false);
}

// --- Drag and drop ---

TEST_F(DragTest, DropTargetsThatAcceptTheKindAreHoveredAndGetTheDrop) {
  const flecs::entity item = box(root, {50, 50}, {20, 20}).set<Draggable>({.dropKind = "card"});
  const flecs::entity bin = box(root, {200, 50}, {60, 60}).set<plum::DropTarget>({.accepts = "card"});
  const flecs::entity other = box(root, {300, 50}, {60, 60}).set<plum::DropTarget>({.accepts = "row"});
  std::vector<std::string> events;
  bin.observe<plum::DragEnter>([&](plum::DragEnter& e) {
    events.push_back("enter");
    EXPECT_EQ(e.dragged, item);
  });
  bin.observe<plum::DragLeave>([&](plum::DragLeave&) { events.push_back("leave"); });
  bin.observe<plum::Drop>([&](plum::Drop& d) {
    events.push_back("drop");
    EXPECT_EQ(d.dragged, item);
    EXPECT_EQ(d.handle, item);
    EXPECT_EQ(d.local, glm::vec2(10, 5));  // relative to the bin's origin (its center here)
  });
  flecs::entity endedOn;
  item.observe<plum::DragEnd>([&](plum::DragEnd& e) { endedOn = e.dropTarget; });

  frame({50, 50}, true);
  frame({300, 50}, true);  // over a target for another kind: nothing
  EXPECT_FALSE(other.has<plum::DropHovered>());
  frame({210, 55}, true);
  EXPECT_TRUE(bin.has<plum::DropHovered>());
  EXPECT_TRUE(item.has<plum::BeingDragged>());
  frame({210, 55}, false);
  EXPECT_FALSE(bin.has<plum::DropHovered>());
  EXPECT_FALSE(item.has<plum::BeingDragged>());
  EXPECT_EQ(events, (std::vector<std::string>{"enter", "drop"}));
  EXPECT_EQ(endedOn, bin);
}

TEST_F(DragTest, LeavingATargetEmitsDragLeave) {
  const flecs::entity item = box(root, {50, 50}, {20, 20}).set<Draggable>({.dropKind = "card"});
  const flecs::entity bin = box(root, {200, 50}, {60, 60}).set<plum::DropTarget>({});
  int leaves = 0;
  bin.observe<plum::DragLeave>([&](plum::DragLeave&) { ++leaves; });
  frame({50, 50}, true);
  frame({200, 50}, true);
  EXPECT_TRUE(bin.has<plum::DropHovered>());  // the first drag frame already hovers
  frame({100, 150}, true);
  EXPECT_EQ(leaves, 1);
  EXPECT_FALSE(bin.has<plum::DropHovered>());
  frame({100, 150}, false);
  EXPECT_EQ(positionOf(item), glm::vec2(100, 150));  // dropped nowhere: stays
}

TEST_F(DragTest, ReturnsUnlessDroppedOnATarget) {
  const flecs::entity item =
      box(root, {50, 50}, {20, 20}).set<Draggable>({.dropKind = "card", .returnUnlessDropped = true});
  box(root, {200, 50}, {60, 60}).set<plum::DropTarget>({});
  frame({50, 50}, true);
  frame({120, 150}, true);
  frame({120, 150}, false);
  EXPECT_EQ(positionOf(item), glm::vec2(50, 50));
  frame({50, 50}, true);
  frame({200, 50}, true);
  frame({200, 50}, false);
  EXPECT_EQ(positionOf(item), glm::vec2(200, 50));  // taken by the target: stays
}

TEST_F(DragTest, TheDraggedItemIsNotItsOwnDropTargetAndKindlessDragsIgnoreTargets) {
  const flecs::entity row = box(root, {50, 50}, {40, 20})
                                .set<Draggable>({.dropKind = "row"})
                                .set<plum::DropTarget>({.accepts = "row"});
  frame({50, 50}, true);
  frame({60, 52}, true);
  EXPECT_FALSE(row.has<plum::DropHovered>());
  frame({60, 52}, false);

  const flecs::entity plain = box(root, {300, 300}, {20, 20}).set<Draggable>({});
  const flecs::entity bin = box(root, {400, 300}, {60, 60}).set<plum::DropTarget>({});
  frame({300, 300}, true);
  frame({400, 300}, true);
  EXPECT_FALSE(bin.has<plum::DropHovered>());
  frame({400, 300}, false);
  (void)plain;
}

// Laid-out items can be dragged: layout keeps their slot but leaves their position to
// the drag, and reorders them when placeBefore/placeAfter change the scene order.
TEST_F(DragTest, LaidOutItemsDragAndReorder) {
  plum::registerLayoutComponents(world);
  ::testing::NiceMock<plum::testing_support::MockRenderer> renderer;
  const flecs::entity list = world.entity().child_of(root).set<Transform2D>({})
      .set<plum::LayoutContainer>({.direction = plum::LayoutDirection::Column});
  std::vector<flecs::entity> rows;
  for (int i = 0; i < 3; ++i) {
    rows.push_back(world.entity().child_of(list).set<Transform2D>({})
                       .set<plum::LayoutItem>({plum::SizeRule::fixed(100), plum::SizeRule::fixed(20)})
                       .set<BoxVisual>({})
                       .set<Draggable>({.dropKind = "row"})
                       .set<plum::DropTarget>({.accepts = "row"}));
  }
  // Dropping a row on another moves it after that one.
  for (const flecs::entity r : rows) {
    r.observe<plum::Drop>([r](plum::Drop& drop) { plum::placeAfter(drop.dragged, r); });
  }
  auto step = [&](glm::vec2 at, bool down) {
    plum::updateLayout(list, {500, 500}, renderer);
    frame(at, down);
  };
  step({10, 10}, false);
  step({10, 10}, true);    // row 0
  step({10, 52}, true);    // over row 2
  EXPECT_EQ(positionOf(rows[0]), glm::vec2(0, 42));  // follows the pointer...
  step({10, 52}, true);
  EXPECT_EQ(positionOf(rows[0]), glm::vec2(0, 42));  // ...and layout leaves it there
  EXPECT_EQ(positionOf(rows[1]), glm::vec2(0, 20));  // the others keep their slots
  step({10, 52}, false);
  step({10, 52}, false);
  EXPECT_EQ(positionOf(rows[1]), glm::vec2(0, 0));   // new order: 1, 2, 0
  EXPECT_EQ(positionOf(rows[2]), glm::vec2(0, 20));
  EXPECT_EQ(positionOf(rows[0]), glm::vec2(0, 40));
}

TEST_F(DragTest, PlaceBeforeAndAfterReorderSiblings) {
  const flecs::entity a = box(root, {0, 0});
  const flecs::entity b = box(root, {0, 0});
  const flecs::entity c = box(root, {0, 0});
  auto order = [&] {
    std::vector<flecs::entity> out;
    root.children([&](flecs::entity e) { out.push_back(e); });
    return out;
  };
  plum::placeBefore(c, a);
  EXPECT_EQ(order(), (std::vector<flecs::entity>{c, a, b}));
  plum::placeAfter(c, b);
  EXPECT_EQ(order(), (std::vector<flecs::entity>{a, b, c}));
  const flecs::entity other = world.entity().set<Transform2D>({});
  const flecs::entity d = box(other, {0, 0});
  plum::placeAfter(d, a);  // from another parent
  EXPECT_EQ(order(), (std::vector<flecs::entity>{a, d, b, c}));
}

// --- What a drag holds goes away while it runs ---

TEST_F(DragTest, APressWhoseReleaseWasLostStartsOver) {
  const flecs::entity a = box(root, {50, 50}).set<Draggable>({});
  const flecs::entity b = box(root, {200, 50}).add<plum::Interactive>();
  int clicks = 0;
  int ends = 0;
  a.observe<plum::Click>([&](plum::Click&) { ++clicks; });
  a.observe<plum::DragEnd>([&](plum::DragEnd&) { ++ends; });
  b.observe<plum::Click>([&](plum::Click&) { ++clicks; });
  frame({50, 50}, true);
  frame({80, 50}, true);
  ASSERT_TRUE(a.has<plum::Dragging>());
  // Two presses, no release between them.
  plum::updateWorldTransforms(root);
  interaction.update(root, PointerState{.position = {200, 50}, .primaryDown = true, .inside = true, .buttonEvents = {{.down = true, .position = {200, 50}}}});
  EXPECT_FALSE(a.has<plum::Pressed>());
  EXPECT_FALSE(a.has<plum::Dragging>());
  EXPECT_FALSE(a.has<plum::BeingDragged>());
  EXPECT_EQ(ends, 1);
  EXPECT_TRUE(b.has<plum::Pressed>());
  frame({200, 50}, false);
  EXPECT_FALSE(b.has<plum::Pressed>());
  EXPECT_EQ(clicks, 1) << "b's";
}

// Handlers may delete what is dragged, or the handle it is dragged by, at every step.
TEST_F(DragTest, HandlersMayDeleteTheTargetOrTheHandle) {
  enum class On : std::uint8_t { Held,
                                 Start,
                                 Move,
                                 Unsnapped,
                                 SnapEnter,
                                 DropEnter,
                                 Drop,
                                 End };
  for (const On when : {On::Held, On::Start, On::Move, On::Unsnapped, On::SnapEnter, On::DropEnter, On::Drop, On::End}) {
    for (const bool theHandle : {false, true}) {
      SCOPED_TRACE(::testing::Message() << "step " << static_cast<int>(when) << (theHandle ? ", handle" : ", target"));
      // Apart from each other: flecs cannot delete an ancestor of the entity an event is on.
      const flecs::entity target = box(root, {300, 300});
      const flecs::entity handle = box(root, {50, 50}).set<Draggable>({.target = target, .dropKind = "d"}).add<plum::TracksPointer>();
      const flecs::entity from = world.entity().child_of(root).set<Transform2D>({.position = {300, 300}}).set<plum::SnapPoint>({.radius = 5});
      const flecs::entity to = world.entity().child_of(root).set<Transform2D>({.position = {340, 300}}).set<plum::SnapPoint>({.radius = 5});
      const flecs::entity drop = box(root, {90, 50}, {30, 30}).set<plum::DropTarget>({.accepts = "d"});
      target.add<plum::SnappedTo>(from);
      int ran = 0;
      const auto at = [&, handle, target](On step, flecs::entity self) {
        if (step == when) {
          ++ran;
          const flecs::entity gone = theHandle ? handle : target;
          if (gone == self) {
            self.destruct();  // not by way of another handle: flecs is walking its observers
          } else if (gone.is_alive()) {
            gone.destruct();
          }
        }
      };
      handle.observe<plum::PointerHeld>([at](flecs::entity self, plum::PointerHeld&) { at(On::Held, self); });
      handle.observe<plum::DragStart>([at](flecs::entity self, plum::DragStart&) { at(On::Start, self); });
      handle.observe<plum::DragMove>([at](flecs::entity self, plum::DragMove&) { at(On::Move, self); });
      handle.observe<plum::DragEnd>([at](flecs::entity self, plum::DragEnd&) { at(On::End, self); });
      from.observe<plum::Unsnapped>([at](flecs::entity self, plum::Unsnapped&) { at(On::Unsnapped, self); });
      to.observe<plum::SnapEnter>([at](flecs::entity self, plum::SnapEnter&) { at(On::SnapEnter, self); });
      drop.observe<plum::DragEnter>([at](flecs::entity self, plum::DragEnter&) { at(On::DropEnter, self); });
      drop.observe<plum::Drop>([at](flecs::entity self, plum::Drop&) { at(On::Drop, self); });
      frame({50, 50}, true);
      frame({70, 50}, true);
      frame({90, 50}, true);
      frame({90, 50}, false);
      frame({90, 50}, false);
      EXPECT_GT(ran, 0);
      EXPECT_FALSE((theHandle ? handle : target).is_alive());
      const flecs::entity left = theHandle ? target : handle;
      EXPECT_TRUE(left.is_alive());
      EXPECT_FALSE(left.has<plum::Dragging>());
      EXPECT_FALSE(left.has<plum::BeingDragged>());
      EXPECT_FALSE(to.has<plum::SnapHovered>());
      EXPECT_FALSE(drop.has<plum::DropHovered>());
      // The next drag is one like any other.
      const flecs::entity next = box(root, {500, 500}).set<Draggable>({});
      frame({500, 500}, true);
      frame({520, 500}, true);
      frame({520, 500}, false);
      EXPECT_EQ(positionOf(next), glm::vec2(520, 500));
      for (const flecs::entity e : {left, from, to, drop, next}) {
        e.destruct();
      }
    }
  }
}

}  // namespace
