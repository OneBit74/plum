#include <gtest/gtest.h>

#include <algorithm>
#include <numbers>
#include <span>
#include <string>
#include <vector>

#include "engine/ecs/components.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/ui.hpp"
#include "mocks.hpp"

namespace {

using engine::BoxVisual;
using engine::Draggable;
using engine::PointerState;
using engine::SnapPoint;
using engine::Transform2D;

constexpr float kQuarterTurn = std::numbers::pi_v<float> * 0.5F;

class SnapTest : public ::testing::Test {
 protected:
  void SetUp() override {
    engine::registerSceneComponents(world);
    engine::registerInteractionComponents(world);
    root = world.entity().set<Transform2D>({});
  }

  // A 20 x 20 box centred on `position` (its anchor is its origin), draggable as a "peg".
  flecs::entity peg(flecs::entity parent, glm::vec2 position, Draggable drag = {.dropKind = "peg"}) {
    return world.entity()
        .child_of(parent)
        .set<Transform2D>({.position = position})
        .set<BoxVisual>({.size = {20, 20}})
        .set<Draggable>(drag);
  }
  flecs::entity point(flecs::entity parent, glm::vec2 position, SnapPoint snap = {.accepts = "peg"}) {
    return world.entity().child_of(parent).set<Transform2D>({.position = position}).set<SnapPoint>(snap);
  }
  flecs::entity holder(flecs::entity parent, Transform2D transform) {
    return world.entity().child_of(parent).set<Transform2D>(transform);
  }

  void frame(glm::vec2 position, bool down) {
    engine::updateWorldTransforms(root);
    interaction.update(root, PointerState{.position = position, .primaryDown = down, .inside = true});
  }
  // Presses at `from`, moves to `to` and, when `release`, lets go there.
  void drag(glm::vec2 from, glm::vec2 to, bool release = true) {
    frame(from, true);
    frame(to, true);
    if (release) {
      frame(to, false);
    }
  }

  static glm::vec2 positionOf(flecs::entity e) { return e.get<Transform2D>().position; }
  static glm::vec2 worldOf(flecs::entity e, glm::vec2 local = {0, 0}) {
    return glm::vec2{e.get<engine::WorldTransform2D>().matrix * glm::vec3{local, 1.0F}};
  }
  static void expectNear(glm::vec2 actual, glm::vec2 expected) {
    EXPECT_NEAR(actual.x, expected.x, 1e-3F);
    EXPECT_NEAR(actual.y, expected.y, 1e-3F);
  }

  flecs::world world;
  flecs::entity root;
  engine::PointerInteraction interaction;
};

TEST_F(SnapTest, TheAnchorSnapsOntoAPointInReachAndLetsGoOutOfReach) {
  const flecs::entity a = peg(root, {50, 50});
  const flecs::entity p = point(root, {200, 50});
  std::vector<std::string> events;
  p.observe<engine::SnapEnter>([&](engine::SnapEnter& e) {
    EXPECT_EQ(e.dragged, a);
    events.push_back("enter");
  });
  p.observe<engine::SnapLeave>([&](engine::SnapLeave&) { events.push_back("leave"); });
  flecs::entity moveSnap;
  a.observe<engine::DragMove>([&](engine::DragMove& move) { moveSnap = move.snapPoint; });

  drag({50, 50}, {190, 58}, false);  // 12.8 px away, radius 16
  EXPECT_EQ(positionOf(a), glm::vec2(200, 50));
  expectNear(worldOf(a), {200, 50});  // shown in the same frame
  EXPECT_TRUE(p.has<engine::SnapHovered>());
  EXPECT_EQ(moveSnap, p);
  frame({230, 50}, true);  // 30 px away: back under the pointer
  EXPECT_EQ(positionOf(a), glm::vec2(230, 50));
  EXPECT_FALSE(p.has<engine::SnapHovered>());
  EXPECT_FALSE(moveSnap.is_valid());
  frame({230, 50}, false);
  EXPECT_FALSE(a.has<engine::SnappedTo>(flecs::Wildcard));
  EXPECT_EQ(events, (std::vector<std::string>{"enter", "leave"}));
}

TEST_F(SnapTest, ReleasedOnAPointTheItemIsSnappedToIt) {
  const flecs::entity a = peg(root, {50, 50}, {.dropKind = "peg", .returnUnlessDropped = true});
  const flecs::entity p = point(root, {200, 50});
  std::vector<std::string> events;
  p.observe<engine::SnapLeave>([&](engine::SnapLeave&) { events.push_back("leave"); });
  p.observe<engine::Snapped>([&](engine::Snapped& e) {
    EXPECT_EQ(e.dragged, a);
    EXPECT_EQ(e.handle, a);
    events.push_back("snapped");
  });
  a.observe<engine::DragEnd>([&](engine::DragEnd& end) {
    EXPECT_EQ(end.snapPoint, p);
    EXPECT_EQ(end.position, glm::vec2(200, 50));
    events.push_back("end");
  });
  drag({50, 50}, {195, 45});
  EXPECT_TRUE(a.has<engine::SnappedTo>(p));
  EXPECT_EQ(a.target<engine::SnappedTo>(), p);
  EXPECT_EQ(a.parent(), root);  // moved onto the point, not reparented
  EXPECT_EQ(positionOf(a), glm::vec2(200, 50));  // a snap counts as taken: no return
  EXPECT_FALSE(p.has<engine::SnapHovered>());
  EXPECT_EQ(events, (std::vector<std::string>{"snapped", "end"}));
}

TEST_F(SnapTest, OnlyAcceptedKindsSnap) {
  const flecs::entity a = peg(root, {50, 50}, {.dropKind = "card"});
  const flecs::entity kindless = peg(root, {50, 150}, {});
  point(root, {200, 50});
  const flecs::entity any = point(root, {200, 150}, {.accepts = ""});
  drag({50, 50}, {195, 50});
  EXPECT_EQ(positionOf(a), glm::vec2(195, 50));
  drag({50, 150}, {195, 150});
  EXPECT_EQ(positionOf(kindless), glm::vec2(195, 150));  // no dropKind: nothing snaps
  const flecs::entity card = peg(root, {50, 250}, {.dropKind = "card"});
  drag({50, 250}, {195, 155});
  EXPECT_TRUE(card.has<engine::SnappedTo>(any));  // empty accepts: any kind
}

TEST_F(SnapTest, TheNearestPointWins) {
  const flecs::entity a = peg(root, {50, 50});
  point(root, {200, 50});
  const flecs::entity near = point(root, {215, 50});
  drag({50, 50}, {210, 50});
  EXPECT_TRUE(a.has<engine::SnappedTo>(near));
  EXPECT_EQ(positionOf(a), glm::vec2(215, 50));
}

// The radius is in the point's own units: a parent scaled 2x across (turned a quarter, so
// its x axis points down) doubles the reach downwards only.
TEST_F(SnapTest, TheRadiusIsMeasuredInTheTurnedAndScaledPointsOwnCoordinates) {
  const flecs::entity board = holder(root, {.position = {200, 50}, .rotation = kQuarterTurn, .scale = {2, 1}});
  const flecs::entity p = point(board, {0, 0});
  const flecs::entity a = peg(root, {50, 50});
  drag({50, 50}, {225, 50}, false);  // 25 px along the point's y: 25 units, out of reach
  EXPECT_EQ(positionOf(a), glm::vec2(225, 50));
  frame({200, 75}, true);  // 25 px along its x: 12.5 units, in reach
  EXPECT_TRUE(p.has<engine::SnapHovered>());
  expectNear(positionOf(a), {200, 50});
  frame({200, 75}, false);
}

// The item's parent is turned and its anchor is off-centre on a turned item: the anchor
// still lands exactly on the point.
TEST_F(SnapTest, AnOwnAnchorOfATurnedItemUnderATurnedParentLandsOnThePoint) {
  const flecs::entity tray = holder(root, {.position = {100, 100}, .rotation = kQuarterTurn});
  const flecs::entity a = peg(tray, {0, 0});
  a.ensure<Transform2D>().rotation = 0.3F;
  a.set<engine::SnapAnchor>({{10, 0}});
  const flecs::entity p = point(root, {200, 50});
  engine::updateWorldTransforms(root);
  const glm::vec2 grab = worldOf(a);
  const glm::vec2 anchor = worldOf(a, {10, 0});
  drag(grab, grab + (glm::vec2{204, 47} - anchor));  // the free anchor 5 px from the point
  ASSERT_TRUE(a.has<engine::SnappedTo>(p));
  expectNear(worldOf(a, {10, 0}), {200, 50});
  EXPECT_FLOAT_EQ(a.get<Transform2D>().rotation, 0.3F);  // keeps its own turn
}

// The anchor can be a point of a descendant at any depth, here the tip of a turned arm.
TEST_F(SnapTest, ADescendantsPointIsTheAnchor) {
  const flecs::entity a = peg(root, {50, 50});
  const flecs::entity arm = holder(a, {.position = {10, 0}, .rotation = kQuarterTurn});
  const flecs::entity tip = holder(arm, {.position = {20, 0}});
  a.set<engine::SnapAnchor>({.local = {2, 0}, .entity = tip});
  const flecs::entity p = point(root, {200, 50});
  engine::updateWorldTransforms(root);
  expectNear(engine::snapAnchorOf(a), {10, 22});  // (10, 0) + quarter turn of (22, 0)
  const glm::vec2 grab = worldOf(a);
  drag(grab, grab + (glm::vec2{204, 47} - worldOf(tip, {2, 0})));
  ASSERT_TRUE(a.has<engine::SnappedTo>(p));
  expectNear(worldOf(tip, {2, 0}), {200, 50});
  expectNear(positionOf(a), {190, 28});

  // The arm turns back after the snap: following keeps the tip on the point, the item moves.
  arm.ensure<Transform2D>().rotation = 0.0F;
  engine::updateWorldTransforms(root);
  engine::updateSnapAttachments(world);
  expectNear(worldOf(tip, {2, 0}), {200, 50});
  expectNear(positionOf(a), {168, 50});
}

TEST_F(SnapTest, AnAnchorEntityOutsideTheItemFallsBackToTheCentre) {
  const flecs::entity a = peg(root, {50, 50});
  const flecs::entity elsewhere = holder(root, {.position = {300, 300}});
  a.set<engine::SnapAnchor>({.local = {5, 5}, .entity = elsewhere});
  engine::updateWorldTransforms(root);
  EXPECT_EQ(engine::snapAnchorOf(a), glm::vec2(0, 0));  // the box's centre
  a.set<engine::SnapAnchor>({.local = {5, 5}, .entity = a});  // the item itself: its own point
  EXPECT_EQ(engine::snapAnchorOf(a), glm::vec2(5, 5));
}

TEST_F(SnapTest, AConfinedItemDoesNotSnapOutOfItsArea) {
  const flecs::entity area = holder(root, {}).set<engine::ClipsChildren>({.size = {200, 100}});
  point(area, {195, 50});  // the 20 x 20 peg there would reach x 205
  const flecs::entity inside = point(area, {160, 50}, {.accepts = "peg", .radius = 40});
  const flecs::entity a = peg(area, {50, 50}, {.dropKind = "peg", .confine = true});
  drag({50, 50}, {200, 50});
  EXPECT_TRUE(a.has<engine::SnappedTo>(inside));  // the farther point that keeps it inside
}

TEST_F(SnapTest, TheDefaultAnchorIsTheCentre) {
  const flecs::entity a = world.entity()
                              .child_of(root)
                              .set<Transform2D>({.position = {40, 40}})
                              .set<BoxVisual>({.size = {20, 10}, .pivot = {0, 0}})
                              .set<Draggable>({.dropKind = "peg"});
  EXPECT_EQ(engine::snapAnchorOf(a), glm::vec2(10, 5));
  point(root, {200, 50});
  drag({45, 45}, {193, 48});  // the centre 2 px off the point
  EXPECT_EQ(positionOf(a), glm::vec2(190, 45));
}

TEST_F(SnapTest, AFullPointDoesNotCapture) {
  const flecs::entity p = point(root, {200, 50});
  const flecs::entity a = peg(root, {50, 50});
  const flecs::entity b = peg(root, {50, 150});
  drag({50, 50}, {200, 50});
  ASSERT_TRUE(a.has<engine::SnappedTo>(p));
  drag({50, 150}, {195, 55});
  EXPECT_FALSE(b.has<engine::SnappedTo>(p));
  EXPECT_EQ(positionOf(b), glm::vec2(195, 55));

  p.ensure<SnapPoint>().capacity = 0;  // no limit
  drag({195, 55}, {198, 52});
  EXPECT_TRUE(b.has<engine::SnappedTo>(p));
}

TEST_F(SnapTest, DraggingASnappedItemAwayUnsnapsIt) {
  const flecs::entity p = point(root, {200, 50});
  const flecs::entity a = peg(root, {50, 50});
  drag({50, 50}, {200, 50});
  int unsnapped = 0;
  p.observe<engine::Unsnapped>([&](engine::Unsnapped& e) {
    EXPECT_EQ(e.dragged, a);
    ++unsnapped;
  });
  drag({200, 50}, {300, 80});
  EXPECT_FALSE(a.has<engine::SnappedTo>(flecs::Wildcard));
  EXPECT_EQ(unsnapped, 1);
  EXPECT_EQ(positionOf(a), glm::vec2(300, 80));
}

TEST_F(SnapTest, HiddenAndClippedAwayPointsDoNotCapture) {
  const flecs::entity clipper =
      holder(root, {.position = {300, 0}}).set<engine::ClipsChildren>({.size = {50, 50}});
  point(clipper, {60, 25});  // outside the clip: (360, 25)
  const flecs::entity inside = point(clipper, {25, 25});
  point(root, {200, 50}).add<engine::Hidden>();
  const flecs::entity a = peg(root, {50, 50});
  drag({50, 50}, {200, 50});
  EXPECT_FALSE(a.has<engine::SnappedTo>(flecs::Wildcard));
  drag({200, 50}, {358, 25});
  EXPECT_FALSE(a.has<engine::SnappedTo>(flecs::Wildcard));
  drag({358, 25}, {330, 25});
  EXPECT_TRUE(a.has<engine::SnappedTo>(inside));
}

TEST_F(SnapTest, PositionsBreakingAxisLocksOrLimitsAreLeftOut) {
  point(root, {200, 60});
  const flecs::entity a = peg(root, {50, 50}, {.vertical = false, .dropKind = "peg"});
  drag({50, 50}, {200, 50});
  EXPECT_EQ(positionOf(a), glm::vec2(200, 50));
  const flecs::entity b = peg(root, {50, 150}, {.max = {300, 100}, .dropKind = "peg"});
  drag({50, 150}, {200, 70});
  EXPECT_EQ(positionOf(b), glm::vec2(200, 60));  // within the limits
  point(root, {300, 112});
  drag({200, 60}, {300, 100});
  EXPECT_EQ(positionOf(b), glm::vec2(300, 100));  // in reach, but y 112 is past max.y: no snap
}

TEST_F(SnapTest, TheItemIsNotItsOwnSnapPoint) {
  const flecs::entity a = peg(root, {50, 50});
  point(a, {30, 0});
  drag({50, 50}, {60, 50});
  EXPECT_EQ(positionOf(a), glm::vec2(60, 50));
}

TEST_F(SnapTest, ASnappedItemFollowsItsPoint) {
  const flecs::entity board = holder(root, {.position = {150, 0}});
  const flecs::entity p = point(board, {50, 50});
  const flecs::entity a = peg(root, {50, 50});
  drag({50, 50}, {200, 50});
  ASSERT_TRUE(a.has<engine::SnappedTo>(p));
  board.ensure<Transform2D>() = {.position = {150, 100}, .rotation = kQuarterTurn};
  engine::updateWorldTransforms(root);
  engine::updateSnapAttachments(world);
  expectNear(positionOf(a), {100, 150});
  expectNear(worldOf(a), {100, 150});
  // Deleting the point ends the attachment.
  p.destruct();
  EXPECT_FALSE(a.has<engine::SnappedTo>(flecs::Wildcard));
  engine::updateSnapAttachments(world);
  expectNear(positionOf(a), {100, 150});
}

// A point on a moving item (a socket on a node) carries what is snapped to it, through a
// chain of attachments.
TEST_F(SnapTest, ChainsOfAttachmentsSettleInOnePass) {
  const flecs::entity p = point(root, {100, 100});
  const flecs::entity node = peg(root, {0, 0});
  const flecs::entity socket = point(node, {30, 0}, {.accepts = "other"});
  const flecs::entity wire = peg(root, {0, 0});
  node.add<engine::SnappedTo>(p);
  wire.add<engine::SnappedTo>(socket);
  engine::updateWorldTransforms(root);
  engine::updateSnapAttachments(world);
  expectNear(positionOf(node), {100, 100});
  expectNear(positionOf(wire), {130, 100});
}

// Through UiSystem: dragging a node carries the item snapped to its socket in the same
// frame, though the item is no child of the node.
TEST(SnapUiTest, DraggingANodeCarriesItsSnappedItemsInTheSameFrame) {
  flecs::world world;
  engine::UiSystem ui{world};
  ::testing::NiceMock<engine::testing_support::MockRenderer> renderer;
  ON_CALL(renderer, viewportSize()).WillByDefault(::testing::Return(glm::vec2{800, 600}));
  const flecs::entity root = world.entity().set<Transform2D>({});
  const flecs::entity node = world.entity()
                                 .child_of(root)
                                 .set<Transform2D>({.position = {100, 100}})
                                 .set<BoxVisual>({.size = {40, 40}})
                                 .set<Draggable>({});
  const flecs::entity socket =
      world.entity().child_of(node).set<Transform2D>({.position = {20, 0}}).set<SnapPoint>({.accepts = "wire"});
  const flecs::entity end = world.entity()
                                .child_of(root)
                                .set<Transform2D>({.position = {0, 0}})
                                .set<BoxVisual>({.size = {8, 8}})
                                .set<Draggable>({.dropKind = "wire"});
  end.add<engine::SnappedTo>(socket);
  ui.update(root, {.pointer = {.inside = true}}, renderer);
  EXPECT_EQ(end.get<Transform2D>().position, glm::vec2(120, 100));

  ui.update(root, {.pointer = {.position = {95, 100}, .primaryDown = true, .inside = true}}, renderer);
  ui.update(root, {.pointer = {.position = {145, 130}, .primaryDown = true, .inside = true}}, renderer);
  EXPECT_EQ(node.get<Transform2D>().position, glm::vec2(150, 130));
  EXPECT_EQ(end.get<Transform2D>().position, glm::vec2(170, 130));
  EXPECT_EQ(glm::vec2(end.get<engine::WorldTransform2D>().matrix[2]), glm::vec2(170, 130));
}

// A laid-out descendant: its place comes from layout, and that place is what snaps.
TEST(SnapUiTest, ALaidOutDescendantCanBeTheAnchor) {
  flecs::world world;
  engine::UiSystem ui{world};
  ::testing::NiceMock<engine::testing_support::MockRenderer> renderer;
  ON_CALL(renderer, viewportSize()).WillByDefault(::testing::Return(glm::vec2{800, 600}));
  const flecs::entity root = world.entity().set<Transform2D>({});
  const flecs::entity point = world.entity().child_of(root).set<Transform2D>({.position = {300, 300}}).set<SnapPoint>({});
  const flecs::entity item = world.entity()
                                 .child_of(root)
                                 .set<Transform2D>({.position = {100, 100}})
                                 .set<engine::LayoutContainer>({.direction = engine::LayoutDirection::Row,
                                                                .padding = {4, 4, 4, 4}, .gap = 6})
                                 .set<engine::LayoutItem>({});
  const auto cell = [&] {
    return world.entity().child_of(item).set<engine::LayoutItem>(
        {engine::SizeRule::fixed(20), engine::SizeRule::fixed(20)});
  };
  cell();
  const flecs::entity plug = cell();  // at (30, 4) in the item
  item.set<engine::SnapAnchor>({.local = {10, 10}, .entity = plug});  // the plug's centre
  item.add<engine::SnappedTo>(point);
  ui.update(root, {.pointer = {.inside = true}}, renderer);
  EXPECT_EQ(plug.get<Transform2D>().position, glm::vec2(30, 4));
  EXPECT_EQ(item.get<Transform2D>().position, glm::vec2(260, 286));
  EXPECT_EQ(glm::vec2(plug.get<engine::WorldTransform2D>().matrix * glm::vec3{10, 10, 1}), glm::vec2(300, 300));
}

// While a node is dragged it draws above its siblings; what it carries (an end snapped to
// its socket, an item snapped onto that end, the wire through the end) rises with it, so
// the node never covers them. Unrelated items stay where they are.
TEST(SnapUiTest, WhatADragCarriesDrawsLiftedWithIt) {
  flecs::world world;
  engine::UiSystem ui{world};
  ::testing::NiceMock<engine::testing_support::MockRenderer> renderer;
  ON_CALL(renderer, viewportSize()).WillByDefault(::testing::Return(glm::vec2{800, 600}));
  std::vector<engine::Box> boxes;
  std::vector<float> pathZ;
  ON_CALL(renderer, drawBox(::testing::_)).WillByDefault([&](const engine::Box& box) { boxes.push_back(box); });
  ON_CALL(renderer, drawPath(::testing::_)).WillByDefault([&](const engine::PathDraw& path) { pathZ.push_back(path.z); });
  const auto zOfBox = [&](float width) {
    for (const engine::Box& box : boxes) {
      if (box.size.x == width) {
        return box.z;
      }
    }
    return -1.0F;
  };
  const flecs::entity root = world.entity().set<Transform2D>({});
  const flecs::entity node = world.entity()
                                 .child_of(root)
                                 .set<Transform2D>({.position = {100, 100}})
                                 .set<BoxVisual>({.size = {40, 40}})
                                 .set<Draggable>({});
  const flecs::entity socket = world.entity().child_of(node).set<Transform2D>({.position = {20, 0}});
  const flecs::entity end = world.entity()
                                .child_of(root)
                                .set<Transform2D>({})
                                .set<BoxVisual>({.size = {8, 8}})
                                .set<engine::DrawOrder>({.z = 2});
  const flecs::entity cap = world.entity().child_of(end).set<Transform2D>({.position = {0, 3}});
  const flecs::entity onCap = world.entity().child_of(root).set<Transform2D>({}).set<BoxVisual>({.size = {6, 6}});
  const flecs::entity other = world.entity().child_of(root).set<Transform2D>({.position = {10, 10}}).set<BoxVisual>({.size = {7, 7}});
  end.add<engine::SnappedTo>(socket);
  onCap.add<engine::SnappedTo>(cap);
  const auto line = [](std::span<const glm::vec2> p) {
    engine::Path path;
    path.moveTo(p.front()).lineTo(p.back() + glm::vec2{1, 0});
    return engine::PathVisual{.path = path, .stroke = engine::Stroke{.width = 2}};
  };
  const flecs::entity wire = world.entity().child_of(root).set<engine::PathThrough>({.points = {other, end}, .build = line});
  const flecs::entity unrelated = world.entity().child_of(root).set<engine::PathThrough>({.points = {other}, .build = line});
  ui.update(root, {.pointer = {.inside = true}}, renderer);
  ui.update(root, {.pointer = {.position = {95, 100}, .primaryDown = true, .inside = true}}, renderer);
  ui.update(root, {.pointer = {.position = {145, 130}, .primaryDown = true, .inside = true}}, renderer);
  ASSERT_TRUE(node.has<engine::BeingDragged>());
  for (const flecs::entity carried : {end, onCap, wire}) {
    EXPECT_TRUE(carried.has<engine::CarriedByDrag>());
  }
  EXPECT_FALSE(other.has<engine::CarriedByDrag>());
  EXPECT_FALSE(unrelated.has<engine::CarriedByDrag>());
  EXPECT_FALSE(cap.has<engine::CarriedByDrag>());  // lifted as part of its carried parent
  ui.draw(root, renderer);
  EXPECT_GT(zOfBox(8), zOfBox(40));  // the end over the dragged node
  EXPECT_GT(zOfBox(6), zOfBox(7));   // carried further down the chain
  ASSERT_EQ(pathZ.size(), 2U);
  // The wire is lifted level with the node (both z 0), so scene order puts it on top.
  EXPECT_GE(std::max(pathZ[0], pathZ[1]), zOfBox(40));
  EXPECT_LT(std::min(pathZ[0], pathZ[1]), zOfBox(40));  // the unrelated path stays below

  ui.update(root, {.pointer = {.position = {145, 130}, .inside = true}}, renderer);
  for (const flecs::entity carried : {end, onCap, wire}) {
    EXPECT_FALSE(carried.has<engine::CarriedByDrag>());
  }
  boxes.clear();
  ui.draw(root, renderer);
  EXPECT_EQ(zOfBox(8), 2.0F);
}

}  // namespace
