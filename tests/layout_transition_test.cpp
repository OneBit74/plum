// SPDX-License-Identifier: MPL-2.0
// LayoutTransition: children ease to where layout moves them, and to the size it gives them.
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "plum/core/state.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/template_file.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/text/font_face.hpp"
#include "plum/text/text_layout.hpp"
#include "ui_fixture.hpp"
#include "test_paths.hpp"

namespace {

using plum::BoxVisual;
using plum::LayoutContainer;
using plum::LayoutDirection;
using plum::LayoutItem;
using plum::LayoutTransition;
using plum::SizeRule;
using plum::spawn;
using plum::Transform2D;

// One second, linear: how far a child is on its way is the time that passed.
class LayoutTransitionTest : public plum::testing_support::UiFixture {
 protected:
  LayoutTransitionTest() { plum::registerReflection(world); }

  flecs::entity column(flecs::entity parent, float width = 100.0F) const {
    return spawn(parent, LayoutItem{.width = SizeRule::fixed(width)}, LayoutContainer{},
                 LayoutTransition{.seconds = 1.0F, .ease = plum::ease::linear});
  }
  static flecs::entity row(flecs::entity parent, float height = 20.0F, float width = 100.0F) {
    return spawn(parent, LayoutItem{SizeRule::fixed(width), SizeRule::fixed(height)}, BoxVisual{});
  }
  void at(float seconds, plum::PointerState pointer = {}) {
    uiSeconds = seconds;
    frame(std::move(pointer));
  }
  /// Where layout put it, and where it is seen, in its parent.
  static glm::vec2 place(flecs::entity e) { return e.get<Transform2D>().position; }
  static glm::vec2 seen(flecs::entity e) {
    const glm::mat3 parent = e.parent().get<plum::WorldTransform2D>().matrix;
    return glm::vec2{(glm::inverse(parent) * e.get<plum::WorldTransform2D>().matrix)[2]};
  }
  /// How large it is seen.
  static glm::vec2 size(flecs::entity e) { return plum::seenSize(e).value_or(glm::vec2{-1.0F}); }
  static bool idle(const flecs::world& world) { return std::isinf(plum::UiSystem::nextFrameIn(world)); }
};

#define EXPECT_SEEN(entity, x_, y_)              \
  do {                                           \
    const glm::vec2 seenAt = seen(entity);       \
    EXPECT_NEAR(seenAt.x, x_, 0.02F) << #entity; \
    EXPECT_NEAR(seenAt.y, y_, 0.02F) << #entity; \
  } while (false)

TEST_F(LayoutTransitionTest, ChildrenEaseToTheirNewPlaces) {
  const flecs::entity list = column(root);
  const flecs::entity a = row(list);
  const flecs::entity b = row(list);
  at(0.0F);
  EXPECT_SEEN(b, 0, 20);  // the first place is there at once
  EXPECT_TRUE(idle(world));

  const flecs::entity c = row(list);
  plum::placeBefore(c, a);
  at(5.0F);
  EXPECT_EQ(place(a), glm::vec2(0, 20));  // layout's place is the truth from the start
  EXPECT_SEEN(a, 0, 0);
  EXPECT_SEEN(b, 0, 20);
  EXPECT_SEEN(c, 0, 0);
  at(5.25F);
  EXPECT_SEEN(a, 0, 5);
  EXPECT_SEEN(b, 0, 25);
  EXPECT_SEEN(c, 0, 0);
  EXPECT_EQ(plum::UiSystem::nextFrameIn(world), 0.0F);
  at(6.0F);
  EXPECT_SEEN(a, 0, 20);
  EXPECT_SEEN(b, 0, 40);
  at(6.1F);
  (void)plum::UiSystem::nextFrameIn(world);
  at(6.2F);
  EXPECT_TRUE(idle(world));  // arrived: no more frames
}

TEST_F(LayoutTransitionTest, WithoutTheComponentChildrenJump) {
  const flecs::entity list = spawn(root, LayoutContainer{});
  const flecs::entity a = row(list);
  at(0.0F);
  plum::placeBefore(row(list), a);
  at(1.0F);
  EXPECT_SEEN(a, 0, 20);
  EXPECT_TRUE(idle(world));
}

TEST_F(LayoutTransitionTest, TheCurveAndTheTimeAreTheComponents) {
  const flecs::entity list = column(root);
  list.set<LayoutTransition>({.seconds = 0.5F, .ease = plum::ease::inQuad});
  const flecs::entity a = row(list);
  at(0.0F);
  plum::placeBefore(row(list), a);
  at(1.0F);
  at(1.25F);
  EXPECT_SEEN(a, 0, 5);  // a quarter of the way at half the time
  at(1.5F);
  EXPECT_SEEN(a, 0, 20);
}

TEST_F(LayoutTransitionTest, AChangeOnTheWayStartsFromWhereTheChildIsSeen) {
  const flecs::entity list = column(root);
  const flecs::entity a = row(list);
  at(0.0F);
  plum::placeBefore(row(list), a);
  at(1.0F);
  at(1.5F);
  EXPECT_SEEN(a, 0, 10);
  const flecs::entity third = row(list);
  plum::placeBefore(third, a);
  at(1.5F);
  EXPECT_EQ(place(a), glm::vec2(0, 40));
  EXPECT_SEEN(a, 0, 10);  // no jump
  at(2.0F);
  EXPECT_SEEN(a, 0, 25);
  third.destruct();
  at(2.0F);
  EXPECT_SEEN(a, 0, 25);
  at(3.0F);
  EXPECT_SEEN(a, 0, 20);
}

TEST_F(LayoutTransitionTest, AnyChangeInsideCounts) {
  const flecs::entity list = column(root);
  const flecs::entity a = row(list);
  const flecs::entity b = row(list);
  at(0.0F);
  a.ensure<LayoutItem>().height = SizeRule::fixed(40);  // a sibling's size
  at(1.0F);
  EXPECT_SEEN(b, 0, 20);
  at(2.0F);
  list.ensure<LayoutContainer>().gap = 10;
  at(3.0F);
  EXPECT_SEEN(b, 0, 40);
  at(4.0F);
  EXPECT_SEEN(b, 0, 50);
  list.ensure<LayoutContainer>().direction = LayoutDirection::Row;
  at(5.0F);
  EXPECT_SEEN(b, 0, 50);
  at(5.5F);
  EXPECT_SEEN(b, 55, 25);
}

TEST_F(LayoutTransitionTest, AChildShownAgainIsInItsPlaceAndTheOthersEase) {
  const flecs::entity list = column(root);
  const flecs::entity a = row(list);
  const flecs::entity b = row(list);
  at(0.0F);
  a.add<plum::Hidden>();
  at(1.0F);
  EXPECT_SEEN(b, 0, 20);
  at(2.0F);
  EXPECT_SEEN(b, 0, 0);
  row(list, 7).add<plum::Hidden>();
  plum::placeBefore(row(list, 30), a);
  a.remove<plum::Hidden>();
  at(3.0F);
  EXPECT_SEEN(a, 0, 30);  // its place while it was away does not count
  EXPECT_SEEN(b, 0, 0);
}

TEST_F(LayoutTransitionTest, WhatChangesWhileTheContainerIsHiddenIsInPlaceWhenItIsShown) {
  const flecs::entity window = spawn(root, LayoutContainer{});
  const flecs::entity list = column(window);
  const flecs::entity a = row(list);
  at(0.0F);
  plum::placeBefore(row(list), a);
  at(1.0F);
  EXPECT_SEEN(a, 0, 0);
  window.add<plum::Hidden>();
  at(1.1F);
  (void)plum::UiSystem::nextFrameIn(world);
  at(1.2F);
  EXPECT_TRUE(idle(world));  // nobody sees it move
  plum::placeBefore(row(list), a);
  at(1.3F);
  window.remove<plum::Hidden>();
  at(1.4F);
  EXPECT_SEEN(a, 0, 40);
}

TEST_F(LayoutTransitionTest, ScrollingIsNotEased) {
  const flecs::entity list = column(root);
  list.ensure<LayoutItem>().height = SizeRule::fixed(50);
  list.set<plum::ScrollContainer>({.smooth = false});
  std::vector<flecs::entity> rows;
  for (int i = 0; i < 10; ++i) {
    rows.push_back(row(list));
  }
  at(0.0F);
  list.ensure<plum::ScrollState>().offset.y = 30;
  at(1.0F);
  EXPECT_SEEN(rows[2], 0, 10);
  // Scrolled while others are on their way: they keep their distance.
  plum::placeBefore(row(list), rows[0]);
  at(2.0F);
  EXPECT_SEEN(rows[2], 0, 10);
  list.ensure<plum::ScrollState>().offset.y = 40;
  at(2.5F);
  EXPECT_SEEN(rows[2], 0, 10);  // half of the 20 left, 10 further up
  at(3.0F);
  EXPECT_SEEN(rows[2], 0, 20);
}

// At the end of a list the content gets shorter than what is scrolled away: the rows after a removed
// one stay where they are seen, the ones before it come down.
TEST_F(LayoutTransitionTest, AShorterContentAtTheEndMovesWhatIsBeforeIt) {
  const flecs::entity list = column(root);
  list.ensure<LayoutItem>().height = SizeRule::fixed(60);
  list.set<plum::ScrollContainer>({.smooth = false});
  std::vector<flecs::entity> rows;
  for (int i = 0; i < 10; ++i) {
    rows.push_back(row(list));
  }
  at(0.0F);
  list.ensure<plum::ScrollState>().offset.y = 140;
  at(1.0F);
  EXPECT_SEEN(rows[7], 0, 0);
  rows[8].destruct();
  at(2.0F);
  EXPECT_SEEN(rows[7], 0, 0);
  EXPECT_SEEN(rows[9], 0, 40);
  at(2.5F);
  EXPECT_SEEN(rows[7], 0, 10);
  EXPECT_SEEN(rows[9], 0, 40);
  at(3.0F);
  EXPECT_SEEN(rows[7], 0, 20);
}

TEST_F(LayoutTransitionTest, AResizedWindowOrContainerIsNotEased) {
  const flecs::entity bar = spawn(root, LayoutItem{.width = SizeRule::grow()},
                                  LayoutContainer{.direction = LayoutDirection::Row, .wrap = true},
                                  LayoutTransition{.seconds = 1.0F, .ease = plum::ease::linear});
  std::vector<flecs::entity> chips;
  for (int i = 0; i < 4; ++i) {
    chips.push_back(row(bar));
  }
  at(0.0F);
  EXPECT_SEEN(chips[3], 300, 0);
  ON_CALL(renderer, viewportSize()).WillByDefault(::testing::Return(glm::vec2{250, 600}));
  at(1.0F);
  EXPECT_SEEN(chips[3], 100, 20);
  EXPECT_TRUE(idle(world));
  // Its own size, also while something in it changes every frame.
  bar.ensure<LayoutItem>().width = SizeRule::fixed(150);
  chips[0].ensure<LayoutItem>().height = SizeRule::fixed(21);
  at(2.0F);
  EXPECT_SEEN(chips[3], 0, 61);
  EXPECT_TRUE(idle(world));
}

TEST_F(LayoutTransitionTest, ARoomASiblingTakesIsNotEased) {
  const flecs::entity outer = spawn(root, LayoutItem{SizeRule::fixed(300), SizeRule::fixed(40)}, LayoutContainer{.direction = LayoutDirection::Row});
  const flecs::entity sibling = row(outer, 20, 50);
  const flecs::entity bar = spawn(outer, LayoutItem{.width = SizeRule::grow()},
                                  LayoutContainer{.direction = LayoutDirection::Row, .justify = plum::LayoutJustify::End},
                                  LayoutTransition{.seconds = 1.0F, .ease = plum::ease::linear});
  const flecs::entity a = row(bar);
  at(0.0F);
  EXPECT_SEEN(a, 150, 0);
  sibling.ensure<LayoutItem>().width = SizeRule::fixed(80);
  at(1.0F);
  EXPECT_SEEN(a, 120, 0);
}

TEST_F(LayoutTransitionTest, AResizeDuringAMoveLeavesWhatIsLeftOfIt) {
  const flecs::entity bar = spawn(root, LayoutItem{SizeRule::fixed(300), SizeRule::fixed(20)},
                                  LayoutContainer{.direction = LayoutDirection::Row, .justify = plum::LayoutJustify::End},
                                  LayoutTransition{.seconds = 1.0F, .ease = plum::ease::linear});
  const flecs::entity a = row(bar);
  at(0.0F);
  row(bar);
  at(1.0F);
  at(1.5F);
  EXPECT_SEEN(a, 150, 0);
  bar.ensure<LayoutItem>().width = SizeRule::fixed(260);
  at(1.5F);
  EXPECT_EQ(place(a), glm::vec2(60, 0));
  EXPECT_SEEN(a, 110, 0);  // by 40, as the edge
  at(2.0F);
  EXPECT_SEEN(a, 60, 0);
}

TEST_F(LayoutTransitionTest, WrappedRowsEaseToOtherLines) {
  const flecs::entity bar = spawn(root, LayoutItem{.width = SizeRule::fixed(220)},
                                  LayoutContainer{.direction = LayoutDirection::Row, .wrap = true},
                                  LayoutTransition{.seconds = 1.0F, .ease = plum::ease::linear});
  std::vector<flecs::entity> chips;
  for (int i = 0; i < 3; ++i) {
    chips.push_back(row(bar));
  }
  at(0.0F);
  EXPECT_SEEN(chips[1], 100, 0);
  // To the next line, which makes the container higher: its own content did that.
  plum::placeBefore(row(bar), chips[0]);
  row(bar);
  at(1.0F);
  EXPECT_SEEN(chips[1], 100, 0);
  at(1.5F);
  EXPECT_SEEN(chips[1], 50, 10);
  at(2.0F);
  EXPECT_SEEN(chips[1], 0, 20);
}

// Its width follows its lines, although it has as much room as before.
TEST_F(LayoutTransitionTest, AWrappedRowAsWideAsItsLinesEases) {
  root.set<LayoutContainer>({}).set<LayoutItem>({SizeRule::fixed(220), SizeRule::fixed(300)});
  const flecs::entity bar = spawn(root, LayoutContainer{.direction = LayoutDirection::Row, .wrap = true},
                                  LayoutTransition{.seconds = 1.0F, .ease = plum::ease::linear});
  const flecs::entity a = row(bar);
  const flecs::entity b = row(bar);
  const flecs::entity small = row(bar, 20, 60);
  at(0.0F);
  EXPECT_EQ(bar.get<plum::LayoutRect>().size, glm::vec2(200, 40));
  plum::placeBefore(small, a);
  at(1.0F);
  EXPECT_EQ(bar.get<plum::LayoutRect>().size, glm::vec2(160, 40));
  EXPECT_EQ(place(b), glm::vec2(0, 20));
  EXPECT_SEEN(a, 0, 0);
  EXPECT_SEEN(b, 100, 0);
  EXPECT_SEEN(small, 0, 20);
  at(1.5F);
  EXPECT_SEEN(b, 50, 10);
}

TEST_F(LayoutTransitionTest, WrappedColumnsEase) {
  const flecs::entity bar = spawn(root, LayoutItem{.height = SizeRule::fixed(50)}, LayoutContainer{.wrap = true},
                                  LayoutTransition{.seconds = 1.0F, .ease = plum::ease::linear});
  row(bar);
  const flecs::entity b = row(bar);
  at(0.0F);
  plum::placeBefore(row(bar), b);  // a second column: the container gets wider
  at(1.0F);
  EXPECT_EQ(place(b), glm::vec2(100, 0));
  at(1.5F);
  EXPECT_SEEN(b, 50, 10);
}

TEST_F(LayoutTransitionTest, GridsEase) {
  const flecs::entity grid = spawn(root, LayoutContainer{.columns = {SizeRule::fit(), SizeRule::fit()}},
                                   LayoutTransition{.seconds = 1.0F, .ease = plum::ease::linear});
  const flecs::entity a = row(grid);
  const flecs::entity b = row(grid);
  at(0.0F);
  plum::placeBefore(row(grid, 20, 40), a);
  at(1.0F);
  at(1.5F);
  EXPECT_SEEN(a, 50, 0);
  EXPECT_SEEN(b, 50, 10);
}

TEST_F(LayoutTransitionTest, NestedTransitionsAddUp) {
  const flecs::entity outer = column(root);
  const flecs::entity first = row(outer);
  const flecs::entity inner = column(outer);
  const flecs::entity a = row(inner);
  at(0.0F);
  plum::placeBefore(row(inner, 10), a);
  first.ensure<LayoutItem>().height = SizeRule::fixed(60);
  at(1.0F);
  const auto worldY = [](flecs::entity e) { return e.get<plum::WorldTransform2D>().matrix[2].y; };
  EXPECT_NEAR(worldY(a), 20.0F, 0.02F);
  at(1.5F);
  EXPECT_NEAR(worldY(inner), 40.0F, 0.02F);
  EXPECT_NEAR(worldY(a), 45.0F, 0.02F);
  at(2.0F);
  EXPECT_NEAR(worldY(a), 70.0F, 0.02F);
}

TEST_F(LayoutTransitionTest, AChildFromAnotherContainerIsInItsPlaceAtOnce) {
  const flecs::entity left = column(root);
  const flecs::entity right = column(root);
  const flecs::entity a = row(left);
  const flecs::entity b = row(left);
  row(right);
  at(0.0F);
  a.child_of(right);
  at(1.0F);
  EXPECT_SEEN(a, 0, 20);
  EXPECT_SEEN(b, 0, 20);  // its old neighbour closes the gap
  at(1.5F);
  EXPECT_SEEN(b, 0, 10);
  b.child_of(right);  // in the middle of its way
  at(1.5F);
  EXPECT_SEEN(b, 0, 40);
}

TEST_F(LayoutTransitionTest, FollowsKeyedLists) {
  const flecs::entity list = column(root);
  plum::State<std::vector<int>> items{{1, 2, 3}};
  std::vector<std::pair<int, flecs::entity>> made;
  plum::bindEach(list, items, [](int item) { return item; }, [&](flecs::entity rows, const plum::State<int>& item) {
                   made.emplace_back(item.get(), row(rows));
                   return made.back().second; });
  const auto of = [&](int key) { return std::ranges::find(made, key, &std::pair<int, flecs::entity>::first)->second; };
  at(0.0F);
  EXPECT_SEEN(of(3), 0, 40);
  items.set({3, 1, 2});
  at(1.0F);
  at(1.5F);
  EXPECT_SEEN(of(3), 0, 20);
  EXPECT_SEEN(of(1), 0, 10);
  at(2.0F);
  EXPECT_SEEN(of(3), 0, 0);
  items.set({4, 1, 2});  // 3 goes, 4 comes
  at(3.0F);
  EXPECT_SEEN(of(4), 0, 0);
  EXPECT_SEEN(of(1), 0, 20);
  items.set({2});
  at(4.0F);
  at(4.5F);
  EXPECT_SEEN(of(2), 0, 20);
  at(5.0F);
  EXPECT_SEEN(of(2), 0, 0);
}

// --- Sizes ---

TEST_F(LayoutTransitionTest, AGrowingChildAndItsNeighbourStayTogether) {
  const flecs::entity list = column(root);
  list.set<LayoutContainer>({.gap = 5}).ensure<LayoutTransition>().ease = plum::ease::outBack;
  const flecs::entity a = row(list);
  const flecs::entity b = row(list);
  const flecs::entity c = row(list, 60);
  const auto together = [&] {
    EXPECT_NEAR(seen(a).y + size(a).y + 5.0F, seen(b).y, 0.02F);
    EXPECT_NEAR(seen(b).y + size(b).y + 5.0F, seen(c).y, 0.02F);
  };
  at(0.0F);
  a.ensure<LayoutItem>().height = SizeRule::fixed(120);
  at(1.0F);
  EXPECT_EQ(a.get<plum::LayoutRect>().size, glm::vec2(100, 120));  // layout's is the new one at once
  EXPECT_NEAR(size(a).y, 20.0F, 0.02F);
  together();
  at(1.3F);
  EXPECT_NEAR(size(a).y, 20.0F + (100.0F * plum::ease::outBack(0.3F)), 0.02F);
  together();
  // Another change on the way, of something else: all go on together from where they are.
  const float before = size(a).y;
  b.ensure<LayoutItem>().height = SizeRule::fixed(50);
  at(1.4F);
  together();
  EXPECT_GT(size(a).y, before);
  b.ensure<LayoutItem>().height = SizeRule::fixed(10);
  const float a14 = size(a).y;
  const float b14 = size(b).y;
  at(1.4F);
  EXPECT_NEAR(size(a).y, a14, 0.02F);
  EXPECT_NEAR(size(b).y, b14, 0.02F);
  for (float t = 1.5F; t < 2.4F; t += 0.1F) {
    at(t);
    together();
  }
  at(2.5F);
  EXPECT_EQ(size(a), glm::vec2(100, 120));
  EXPECT_EQ(size(b), glm::vec2(100, 10));
  at(2.6F);
  (void)plum::UiSystem::nextFrameIn(world);
  at(2.7F);
  EXPECT_TRUE(idle(world));
}

// Its neighbours are not held up by one that changes in every frame.
TEST_F(LayoutTransitionTest, OthersArriveWhileOneGrowsBitByBit) {
  const flecs::entity list = column(root);
  list.ensure<LayoutTransition>().ease = plum::ease::outCubic;
  const flecs::entity a = row(list);
  const flecs::entity b = row(list, 200);
  const flecs::entity c = row(list);
  at(0.0F);
  b.ensure<LayoutItem>().height = SizeRule::fixed(20);
  at(1.0F);
  for (int i = 1; i <= 120; ++i) {
    a.ensure<LayoutItem>().height = SizeRule::fixed(20.0F + static_cast<float>(i));
    at(1.0F + (static_cast<float>(i) / 60.0F));
  }
  EXPECT_NEAR(size(b).y, 20.0F, 1.0F);
  EXPECT_NEAR(seen(c).y - seen(b).y, size(b).y, 0.02F);
}

TEST_F(LayoutTransitionTest, NoSizeIsEverNegative) {
  const flecs::entity list = column(root);
  list.ensure<LayoutTransition>().ease = plum::ease::outBack;
  const flecs::entity a = row(list, 200);
  at(0.0F);
  a.ensure<LayoutItem>().height = SizeRule::fixed(2);
  float smallest = 200.0F;
  for (float t = 1.0F; t < 2.1F; t += 0.05F) {
    at(t);
    smallest = std::min(smallest, size(a).y);
    EXPECT_GE(size(a).y, 0.0F);
  }
  EXPECT_EQ(smallest, 0.0F);  // the curve goes past it
  EXPECT_EQ(size(a).y, 2.0F);
}

TEST_F(LayoutTransitionTest, SizesCanBeLeftOut) {
  const flecs::entity list = column(root);
  list.ensure<LayoutTransition>().sizes = false;
  const flecs::entity a = row(list);
  const flecs::entity b = row(list);
  at(0.0F);
  a.ensure<LayoutItem>().height = SizeRule::fixed(120);
  at(1.0F);
  EXPECT_EQ(size(a).y, 120.0F);
  EXPECT_SEEN(b, 0, 20);
  // Turned off on the way.
  list.ensure<LayoutTransition>().sizes = true;
  a.ensure<LayoutItem>().height = SizeRule::fixed(20);
  at(3.0F);
  EXPECT_EQ(size(a).y, 120.0F);
  list.ensure<LayoutTransition>().sizes = false;
  at(3.5F);
  EXPECT_EQ(size(a).y, 20.0F);
}

TEST_F(LayoutTransitionTest, SizesFromOutsideAreNotEased) {
  const flecs::entity side = spawn(root, LayoutItem{SizeRule::fixed(300), SizeRule::fixed(200)},
                                   LayoutContainer{.align = plum::LayoutAlign::Stretch}, LayoutTransition{.seconds = 1.0F});
  const flecs::entity a = spawn(side, LayoutItem{.height = SizeRule::grow()}, BoxVisual{});
  at(0.0F);
  side.set<LayoutItem>({SizeRule::fixed(200), SizeRule::fixed(500)});
  at(1.0F);
  EXPECT_EQ(size(a), glm::vec2(200, 500));
  a.add<plum::Hidden>();
  at(2.0F);
  a.remove<plum::Hidden>();
  a.set<LayoutItem>({.height = SizeRule::fixed(40)});
  at(3.0F);
  EXPECT_EQ(size(a), glm::vec2(200, 40));  // shown again: its first size
}

TEST_F(LayoutTransitionTest, AResizeByHandStaysUnderThePointer) {
  const flecs::entity list = column(root);
  const flecs::entity a = row(list, 50);
  const flecs::entity b = row(list);
  const flecs::entity grip = spawn(a, plum::ResizeHandle{.vertical = true, .min = {20, 20}, .max = {400, 400}});
  at(0.0F);
  at(0.0F);
  const glm::vec2 from = plum::transformPoint(grip.get<plum::WorldTransform2D>().matrix, {4, 4});
  at(1.0F, {.position = from, .primaryDown = true});
  at(1.1F, {.position = from + glm::vec2{30, 40}, .primaryDown = true});
  EXPECT_EQ(size(a), glm::vec2(130, 90));
  EXPECT_SEEN(b, 0, 90);
  at(1.2F, {.position = from + glm::vec2{30, 60}, .primaryDown = true});
  EXPECT_EQ(size(a), glm::vec2(130, 110));
  EXPECT_SEEN(b, 0, 110);
  at(1.3F, {.position = from + glm::vec2{30, 60}});
  EXPECT_EQ(size(a), glm::vec2(130, 110));
  // The next change of the program's eases again.
  a.ensure<LayoutItem>().height = SizeRule::fixed(10);
  at(2.0F);
  EXPECT_EQ(size(a).y, 110.0F);
}

TEST_F(LayoutTransitionTest, ADraggedDividerStaysUnderThePointer) {
  const flecs::entity split = spawn(root, plum::SplitPane{}, LayoutItem{SizeRule::fixed(400), SizeRule::fixed(100)},
                                    LayoutTransition{.seconds = 1.0F, .ease = plum::ease::linear});
  const flecs::entity left = spawn(split, BoxVisual{});
  const flecs::entity right = spawn(split, BoxVisual{});
  at(0.0F);
  at(0.0F);
  const float width = left.get<plum::LayoutRect>().size.x;
  const glm::vec2 middle{(width + seen(right).x) * 0.5F, 50.0F};
  at(1.0F, {.position = middle, .primaryDown = true});
  at(1.1F, {.position = middle + glm::vec2{60, 0}, .primaryDown = true});
  at(1.1F, {.position = middle + glm::vec2{60, 0}, .primaryDown = true});
  EXPECT_NEAR(left.get<plum::LayoutRect>().size.x, width + 60.0F, 1.0F);
  EXPECT_EQ(size(left), left.get<plum::LayoutRect>().size);
  EXPECT_EQ(seen(right).x, place(right).x);
}

TEST_F(LayoutTransitionTest, ThePointerHitsTheSizeThatIsSeenInATurnedAndScaledContainer) {
  const flecs::entity stage = spawn(root, Transform2D{.position = {400, 300}, .rotation = std::numbers::pi_v<float> / 3.0F, .scale = {2.0F, 0.5F}});
  const flecs::entity list = column(stage);
  // A panel with a button at its bottom, which it uncovers.
  const flecs::entity panel = spawn(list, LayoutItem{.width = SizeRule::fixed(100), .height = SizeRule::fixed(20), .minSize = {0, 0}}, LayoutContainer{},
                                    BoxVisual{.cornerRadii = plum::CornerRadii{8.0F}}, plum::Interactive{});
  spawn(panel, LayoutItem{SizeRule::fixed(100), SizeRule::fixed(80)}, BoxVisual{});
  const flecs::entity button = row(panel).add<plum::Interactive>();
  const flecs::entity next = row(list).add<plum::Interactive>();
  at(0.0F);
  panel.ensure<LayoutItem>().height = SizeRule::fit();  // 100
  at(1.0F);
  at(1.5F);
  EXPECT_EQ(size(panel), glm::vec2(100, 60));
  const glm::mat3 inWindow = list.get<plum::WorldTransform2D>().matrix;
  const auto hit = [&](glm::vec2 inList) { return plum::pick(root, plum::transformPoint(inWindow, inList)); };
  EXPECT_EQ(hit({50, 58}), panel);
  EXPECT_NE(hit({1, 59}), panel);  // the round corner is where it is seen
  EXPECT_EQ(hit({50, 61}), next);
  EXPECT_FALSE(hit({50, 85}).is_valid());  // the button does not show yet
  const glm::vec2 local = plum::toLocal(panel, plum::transformPoint(inWindow, {50, 60})).value();
  EXPECT_NEAR(local.y, plum::seenSize(panel).value().y, 0.01F);
  at(1.9F);  // 92: the button shows from 80 on
  EXPECT_EQ(hit({50, 85}), button);
  EXPECT_NE(hit({50, 94}), button);
  int clicks = 0;
  button.observe<plum::Click>([&](plum::Click&) { ++clicks; });
  const glm::vec2 point = plum::transformPoint(inWindow, {50, 85});
  at(1.9F, {.position = point, .primaryDown = true});
  at(1.9F, {.position = point});
  EXPECT_EQ(clicks, 1);
  // Smaller again: seen, and hit, where it still is.
  panel.ensure<LayoutItem>().height = SizeRule::fixed(12);
  at(3.0F);
  at(3.5F);
  EXPECT_NE(hit({50, 50}), next);
  EXPECT_EQ(hit({50, 57}), next);
  EXPECT_EQ(size(panel), glm::vec2(100, 56));  // half the way from 100 to 12
}

TEST_F(LayoutTransitionTest, AGrowingChildUncoversItsContent) {
  std::vector<plum::Box> boxes;
  ON_CALL(renderer, drawBox(::testing::_)).WillByDefault([&](const plum::Box& box) { boxes.push_back(box); });
  const auto draw = [&] {
    boxes.clear();
    ui.draw(root, renderer);
  };
  // By their colors.
  const auto of = [&](float red) {
    const auto found = std::ranges::find_if(boxes, [red](const plum::Box& box) { return box.color.r == red; });
    return found != boxes.end() ? *found : plum::Box{};
  };
  const flecs::entity list = column(root);
  const flecs::entity panel = spawn(list, LayoutItem{.width = SizeRule::fixed(100), .height = SizeRule::fixed(20), .minSize = {0, 0}}, LayoutContainer{},
                                    BoxVisual{.color = {0.1F, 0, 0, 1}}, plum::ShadowVisual{.color = glm::vec4{0.4F, 0, 0, 1}});
  const flecs::entity content = spawn(panel, LayoutItem{SizeRule::fixed(100), SizeRule::fixed(100)}, BoxVisual{.color = {0.2F, 0, 0, 1}});
  spawn(panel, plum::Floating{}, Transform2D{.position = {-5, -5}}, BoxVisual{.size = {10, 10}, .color = {0.3F, 0, 0, 1}, .pivot = {0, 0}});
  at(0.0F);
  draw();
  EXPECT_FALSE(of(0.2F).clip.has_value());  // it does not clip
  panel.ensure<LayoutItem>().height = SizeRule::fixed(100);
  at(1.0F);
  at(1.5F);
  draw();
  EXPECT_EQ(of(0.1F).size, glm::vec2(100, 60));  // the box and its shadow as far as it is
  EXPECT_EQ(of(0.4F).size, glm::vec2(100, 60));
  EXPECT_EQ(of(0.2F).size, glm::vec2(100, 100));  // the content at its size, cut off there
  ASSERT_TRUE(of(0.2F).clip.has_value());
  EXPECT_NEAR(of(0.2F).clip->max.y, 60.0F, 0.01F);
  EXPECT_LT(of(0.3F).clip->min.x, -5.0F);  // what sticks out at the other edges stays
  EXPECT_LT(of(0.3F).clip->min.y, -5.0F);
  EXPECT_GT(of(0.3F).clip->max.x, 1000.0F);
  at(2.0F);
  draw();
  EXPECT_FALSE(of(0.2F).clip.has_value());
  // Smaller: what still is in it was laid out for less, and one that clips clips where it is seen.
  panel.add<plum::ClipsChildren>();
  panel.ensure<LayoutItem>().height = SizeRule::fixed(20);
  at(3.0F);
  at(3.5F);
  draw();
  EXPECT_EQ(of(0.1F).size, glm::vec2(100, 60));
  EXPECT_NEAR(of(0.2F).clip->max.y, 60.0F, 0.01F);
  EXPECT_NEAR(content.get<plum::LayoutRect>().size.y, 100.0F, 0.01F);
}

TEST_F(LayoutTransitionTest, TheFocusRingGoesAroundWhatIsSeen) {
  std::vector<std::pair<glm::vec2, std::optional<plum::ClipRect>>> rings;
  ON_CALL(renderer, drawBox(::testing::_)).WillByDefault([&](const plum::Box& box) {
    if (box.borderWidth > 0.0F) {
      rings.emplace_back(box.size, box.clip);
    }
  });
  const flecs::entity list = column(root);
  const flecs::entity a = row(list).add<plum::Interactive>().add<plum::Focusable>();
  at(0.0F);
  plum::requestFocus(world, a);
  at(0.0F);
  a.ensure<LayoutItem>().height = SizeRule::fixed(120);
  at(1.0F);
  at(1.5F);
  rings.clear();
  ui.draw(root, renderer);
  ASSERT_EQ(rings.size(), 1U);
  EXPECT_GT(rings[0].first.y, 70.0F);
  EXPECT_LT(rings[0].first.y, 82.0F);
  EXPECT_FALSE(rings[0].second.has_value());  // not cut off with the content
}

TEST_F(LayoutTransitionTest, NestedSizesEaseInTheirContainers) {
  const flecs::entity outer = column(root);
  const flecs::entity inner = spawn(outer, LayoutContainer{}, LayoutTransition{.seconds = 1.0F, .ease = plum::ease::linear}, BoxVisual{});
  row(inner);
  const flecs::entity after = row(outer);
  at(0.0F);
  const flecs::entity more = row(inner, 40);
  const flecs::entity last = row(inner);
  at(1.0F);
  at(1.5F);
  EXPECT_NEAR(size(inner).y, 50.0F, 0.02F);  // 20 to 80
  EXPECT_SEEN(after, 0, 50);
  EXPECT_SEEN(more, 0, 20);
  more.destruct();
  at(1.5F);
  EXPECT_NEAR(size(inner).y, 50.0F, 0.02F);
  at(2.0F);
  EXPECT_NEAR(size(inner).y, 45.0F, 0.02F);
  EXPECT_SEEN(last, 0, 40);
  EXPECT_SEEN(after, 0, 45);
}

class LayoutTransitionTextTest : public LayoutTransitionTest {
 protected:
  LayoutTransitionTextTest() {
    ON_CALL(renderer, font(::testing::_)).WillByDefault(::testing::Return(font));
    ON_CALL(renderer, contentScale()).WillByDefault(::testing::Return(1.0F));
    ON_CALL(renderer, drawText(::testing::_)).WillByDefault([this](const plum::Text& text) {
      const glm::vec2 left = plum::transformPoint(text.transform, text.position);
      drawn.push_back({.text = std::string{text.utf8}, .left = left.x, .right = left.x + width(std::string{text.utf8}), .clip = text.clip});
    });
  }
  struct Drawn {
    std::string text;
    float left{};
    float right{};
    std::optional<plum::ClipRect> clip;
  };
  [[nodiscard]] float width(const std::string& text) const { return plum::measureText(*font, text, 20.0F).width; }
  Drawn draw() {
    drawn.clear();
    ui.draw(root, renderer);
    return drawn.empty() ? Drawn{} : drawn.front();
  }
  static void setText(flecs::entity label, const std::string& text) {
    label.ensure<plum::TextVisual>().text = text;
    label.modified<plum::TextVisual>();
  }

  std::shared_ptr<plum::SlugFont> font =
      std::make_shared<plum::SlugFont>(plum::FontFace{plum::testing_support::testAssets() / "fonts/Inter-Regular.ttf"}, U"0123456789 items");
  std::vector<Drawn> drawn;
};

TEST_F(LayoutTransitionTextTest, ANumberAtTheRightEdgeStandsInItsPlaceAndIsUncovered) {
  const flecs::entity bar = spawn(root, LayoutItem{.width = SizeRule::fixed(200)}, LayoutContainer{.direction = LayoutDirection::Row},
                                  LayoutTransition{.seconds = 1.0F, .ease = plum::ease::linear});
  spawn(bar, LayoutItem{.width = SizeRule::grow()});
  const flecs::entity number = spawn(bar, plum::TextVisual{.text = "99", .size = 20.0F});
  at(0.0F);
  EXPECT_NEAR(draw().right, 200.0F, 1.0F);
  setText(number, "10000");
  at(1.0F);
  const float more = width("10000") - width("99");
  const Drawn begins = draw();
  EXPECT_EQ(begins.text, "10000");
  EXPECT_NEAR(begins.right, 200.0F, 1.0F);  // not beyond the edge
  ASSERT_TRUE(begins.clip.has_value());
  EXPECT_NEAR(begins.clip->min.x, 200.0F - width("99"), 1.5F);  // as much of it as there was
  at(1.5F);
  const Drawn half = draw();
  EXPECT_NEAR(half.right, 200.0F, 1.0F);
  EXPECT_NEAR(half.clip->min.x, 200.0F - width("99") - (more * 0.5F), 1.5F);
  at(2.0F);
  EXPECT_FALSE(draw().clip.has_value());
}

TEST_F(LayoutTransitionTextTest, ATextAtTheLeftIsUncoveredAndPushesTheNextOne) {
  const flecs::entity bar = spawn(root, LayoutContainer{.direction = LayoutDirection::Row, .gap = 10},
                                  LayoutTransition{.seconds = 1.0F, .ease = plum::ease::linear});
  const flecs::entity number = spawn(bar, plum::TextVisual{.text = "9", .size = 20.0F});
  const flecs::entity unit = spawn(bar, plum::TextVisual{.text = "items", .size = 20.0F});
  at(0.0F);
  setText(number, "10000");
  at(1.0F);
  at(1.5F);
  const Drawn first = draw();
  EXPECT_NEAR(first.left, 0.0F, 0.02F);
  EXPECT_NEAR(first.clip->max.x + 10.0F, seen(unit).x, 0.02F);  // the gap stays
}

TEST_F(LayoutTransitionTextTest, ACenteredTextGrowsBothWays) {
  const flecs::entity box = spawn(root, LayoutItem{.width = SizeRule::fixed(200)}, LayoutContainer{.align = plum::LayoutAlign::Center},
                                  LayoutTransition{.seconds = 1.0F, .ease = plum::ease::linear});
  const flecs::entity number = spawn(box, plum::TextVisual{.text = "99", .size = 20.0F});
  at(0.0F);
  setText(number, "10000");
  at(1.0F);
  at(1.5F);
  const Drawn half = draw();
  EXPECT_NEAR((half.left + half.right) * 0.5F, 100.0F, 1.0F);
  EXPECT_NEAR((half.clip->min.x + half.clip->max.x) * 0.5F, 100.0F, 1.0F);
}

TEST_F(LayoutTransitionTextTest, ATextInARoomOfItsOwnKeepsToTheEdgesThatAreSeen) {
  const flecs::entity bar = spawn(root, LayoutItem{.width = SizeRule::fixed(300)}, LayoutContainer{.direction = LayoutDirection::Row},
                                  LayoutTransition{.seconds = 1.0F, .ease = plum::ease::linear});
  const flecs::entity a = row(bar, 20, 100);
  const flecs::entity text = spawn(bar, LayoutItem{.width = SizeRule::grow()}, plum::TextVisual{.text = "items", .size = 20.0F});
  at(0.0F);
  a.ensure<LayoutItem>().width = SizeRule::fixed(40);  // the text's right edge stays
  at(1.0F);
  at(1.5F);
  EXPECT_NEAR(draw().left, 70.0F, 0.02F);  // it moves with its left one
  text.ensure<plum::TextVisual>().align = plum::TextAlign::End;
  EXPECT_NEAR(draw().right, 300.0F, 0.02F);
}

// --- Pointer and what follows an entity ---

TEST_F(LayoutTransitionTest, ThePointerHitsWhatIsSeenInATurnedAndScaledContainer) {
  const flecs::entity stage = spawn(root, Transform2D{.position = {400, 300}, .rotation = std::numbers::pi_v<float> / 3.0F, .scale = {2.0F, 0.5F}});
  const flecs::entity list = column(stage);
  const flecs::entity a = row(list).add<plum::Interactive>();
  at(0.0F);
  const flecs::entity b = row(list, 60).add<plum::Interactive>();
  plum::placeBefore(b, a);
  at(1.0F);
  at(1.5F);
  EXPECT_EQ(place(a), glm::vec2(0, 60));
  const glm::mat3 inWindow = list.get<plum::WorldTransform2D>().matrix;
  const auto hit = [&](glm::vec2 inList) { return plum::pick(root, plum::transformPoint(inWindow, inList)); };
  // `a` is seen from 30 to 50, over `b`, which is there from 0 to 60.
  EXPECT_EQ(hit({50, 40}), a);
  EXPECT_EQ(hit({50, 31}), a);
  EXPECT_EQ(hit({50, 29}), b);
  EXPECT_EQ(hit({50, 51}), b);
  EXPECT_NE(hit({50, 70}), a);  // not yet in its place
  const glm::vec2 local = plum::toLocal(a, plum::transformPoint(inWindow, {50, 40})).value();
  EXPECT_NEAR(local.x, 50.0F, 0.01F);
  EXPECT_NEAR(local.y, 10.0F, 0.01F);
  // A click through the whole frame.
  int clicks = 0;
  a.observe<plum::Click>([&](plum::Click&) { ++clicks; });
  const glm::vec2 point = plum::transformPoint(inWindow, {50, 40});
  at(1.5F, {.position = point, .primaryDown = true});
  at(1.5F, {.position = point});
  EXPECT_EQ(clicks, 1);
  at(2.0F);
  EXPECT_EQ(hit({50, 70}), a);
  EXPECT_EQ(hit({50, 40}), b);
}

TEST_F(LayoutTransitionTest, AGrabbedChildStaysUnderThePointerAndEasesBackFromIt) {
  const flecs::entity stage = spawn(root, Transform2D{.position = {400, 100}, .rotation = 0.5F, .scale = {1.5F, 1.5F}});
  const flecs::entity list = column(stage);
  const flecs::entity a = row(list).set<plum::Draggable>({});
  const flecs::entity b = row(list);
  at(0.0F);
  plum::placeBefore(row(list), a);
  at(1.0F);
  at(1.5F);
  const auto inWindow = [&](glm::vec2 inList) { return plum::transformPoint(list.get<plum::WorldTransform2D>().matrix, inList); };
  // Grabbed on its way, seen from 10 to 30: the point 12 px below its top.
  at(1.5F, {.position = inWindow({40, 22}), .primaryDown = true});
  at(1.5F, {.position = inWindow({60, 102}), .primaryDown = true});
  EXPECT_TRUE(a.has<plum::Dragging>());
  EXPECT_SEEN(a, 20, 90);
  at(1.75F, {.position = inWindow({60, 102}), .primaryDown = true});
  EXPECT_SEEN(a, 20, 90);  // the drag's alone
  EXPECT_SEEN(b, 0, 35);   // the others go on
  // The list changes around it.
  const flecs::entity more = row(list);
  plum::placeBefore(more, a);
  at(2.0F, {.position = inWindow({60, 102}), .primaryDown = true});
  EXPECT_SEEN(a, 20, 90);
  // Let go a little further on: from there to its place.
  at(3.0F, {.position = inWindow({60, 112})});
  EXPECT_EQ(place(a), glm::vec2(0, 40));
  EXPECT_SEEN(a, 20, 100);
  at(3.5F);
  EXPECT_SEEN(a, 10, 70);
  at(4.0F);
  EXPECT_SEEN(a, 0, 40);
}

TEST_F(LayoutTransitionTest, AReturnedDragEasesToo) {
  const flecs::entity list = column(root);
  const flecs::entity a = row(list).set<plum::Draggable>({.returnUnlessDropped = true});
  at(0.0F);
  at(1.0F, {.position = {10, 10}, .primaryDown = true});
  at(1.0F, {.position = {50, 70}, .primaryDown = true});
  EXPECT_SEEN(a, 40, 60);
  at(1.0F, {.position = {50, 70}});
  EXPECT_EQ(place(a), glm::vec2(0, 0));
  EXPECT_SEEN(a, 40, 60);
  at(1.5F);
  EXPECT_SEEN(a, 20, 30);
}

TEST_F(LayoutTransitionTest, ReorderableChildrenEaseOnDrop) {
  const flecs::entity list = column(root);
  list.set<plum::ReorderableChildren>({});
  std::vector<flecs::entity> rows;
  for (int i = 0; i < 3; ++i) {
    rows.push_back(row(list));
  }
  at(0.0F);
  at(0.0F, {.position = {50, 10}, .primaryDown = true});
  at(0.0F, {.position = {50, 56}, .primaryDown = true});
  EXPECT_SEEN(rows[0], 0, 46);
  EXPECT_SEEN(rows[1], 0, 20);  // nothing moves before the drop
  at(1.0F, {.position = {50, 56}});
  EXPECT_EQ(place(rows[0]), glm::vec2(0, 40));
  EXPECT_SEEN(rows[0], 0, 46);
  EXPECT_SEEN(rows[1], 0, 20);
  EXPECT_SEEN(rows[2], 0, 40);
  at(1.5F);
  EXPECT_SEEN(rows[0], 0, 43);
  EXPECT_SEEN(rows[1], 0, 10);
  EXPECT_SEEN(rows[2], 0, 30);
}

TEST_F(LayoutTransitionTest, PopupsAndScreenReadersFollowWhatIsSeen) {
  const flecs::entity list = column(root, 200);
  const flecs::entity a = row(list);
  const flecs::entity dropdown = spawn(list, LayoutItem{SizeRule::fixed(100), SizeRule::fixed(20)}, plum::Dropdown{.options = {"one", "two"}});
  at(0.0F);
  at(0.0F, {.position = {50, 30}, .primaryDown = true});
  at(0.0F, {.position = {50, 30}});
  const flecs::entity popup = dropdown.get<plum::DropdownState>().popup;
  ASSERT_TRUE(popup.is_alive());
  a.ensure<LayoutItem>().height = SizeRule::fixed(120);
  at(1.0F);
  const auto top = [](flecs::entity e) { return e.get<plum::WorldTransform2D>().matrix[2].y; };
  EXPECT_NEAR(top(popup), 42.0F, 0.02F);
  at(1.5F);
  const std::vector<plum::AccessNode> nodes = plum::buildAccessTree(root, 1.0F, {});
  const auto node = std::ranges::find(nodes, dropdown.id(), &plum::AccessNode::id);
  ASSERT_NE(node, nodes.end());
  EXPECT_NEAR(node->min.y, 70.0F, 0.02F);
  // It follows a frame later, also at the end: as many frames as that takes are asked for.
  float seconds = 1.5F;
  while (plum::UiSystem::nextFrameIn(world) == 0.0F && seconds < 5.0F) {
    seconds += 0.1F;
    at(seconds);
  }
  EXPECT_NEAR(top(dropdown), 120.0F, 0.02F);
  EXPECT_NEAR(top(popup), 142.0F, 0.02F);
}

TEST_F(LayoutTransitionTest, ScrollingIntoViewGoesToThePlace) {
  const flecs::entity list = column(root);
  list.ensure<LayoutItem>().height = SizeRule::fixed(50);
  list.set<plum::ScrollContainer>({.smooth = false});
  std::vector<flecs::entity> rows;
  for (int i = 0; i < 10; ++i) {
    rows.push_back(row(list));
  }
  at(0.0F);
  plum::placeAfter(rows[0], rows[9]);
  at(1.0F);
  EXPECT_SEEN(rows[0], 0, 0);  // still on its way
  plum::scrollIntoView(rows[0]);
  at(1.0F);
  EXPECT_NEAR(list.get<plum::ScrollState>().offset.y, 150.0F, 0.02F);
}

// A tree's rows are used again for other items while it scrolls: they are not on their way from
// the last item's place.
TEST_F(LayoutTransitionTest, ReusedRowsDoNotFly) {
  const flecs::entity scroll = spawn(root, LayoutItem{SizeRule::fixed(200), SizeRule::fixed(100)}, LayoutContainer{}, plum::ScrollContainer{.smooth = false});
  std::vector<plum::TreeItem> items;
  for (std::uint64_t i = 0; i < 300; ++i) {
    items.push_back({.key = i + 1, .label = "item"});
  }
  const flecs::entity tree = spawn(scroll, plum::TreeView{.items = items}, LayoutTransition{.seconds = 1.0F, .ease = plum::ease::linear});
  at(0.0F);
  at(0.0F);
  for (int step = 1; step < 20; ++step) {
    scroll.ensure<plum::ScrollState>().offset.y = static_cast<float>(step) * 97.0F;
    at(static_cast<float>(step) * 0.01F);
    tree.children([](flecs::entity child) {
      if (child.has<plum::WorldTransform2D>() && child.has<BoxVisual>()) {
        EXPECT_NEAR(seen(child).y, place(child).y, 0.02F);
      }
    });
  }
}

// --- The component itself ---

TEST_F(LayoutTransitionTest, AddedToAListItWorksFromTheNextChangeOn) {
  const flecs::entity list = spawn(root, LayoutContainer{});
  const flecs::entity a = row(list);
  at(0.0F);
  list.set<LayoutTransition>({.seconds = 1.0F, .ease = plum::ease::linear});
  at(1.0F);
  EXPECT_TRUE(idle(world));
  plum::placeBefore(row(list), a);
  at(2.0F);
  EXPECT_SEEN(a, 0, 0);
  list.remove<LayoutTransition>();  // everything is where it belongs
  at(2.5F);
  EXPECT_SEEN(a, 0, 20);
  (void)plum::UiSystem::nextFrameIn(world);
  at(2.6F);
  EXPECT_TRUE(idle(world));
}

TEST_F(LayoutTransitionTest, WithoutAClockOrTimeChildrenJump) {
  const flecs::entity list = column(root);
  const flecs::entity a = row(list);
  at(0.0F);
  ui.update(root, {.seconds = std::numeric_limits<double>::quiet_NaN()}, renderer);
  plum::placeBefore(row(list), a);
  ui.update(root, {.seconds = std::numeric_limits<double>::quiet_NaN()}, renderer);
  EXPECT_SEEN(a, 0, 20);
  list.set<LayoutTransition>({.seconds = 0.0F});
  plum::placeBefore(row(list), a);
  at(1.0F);
  EXPECT_SEEN(a, 0, 40);
}

TEST_F(LayoutTransitionTest, ChildrenAndContainersMayGoOnTheWay) {
  const flecs::entity list = column(root);
  const flecs::entity a = row(list);
  const flecs::entity b = row(list);
  at(0.0F);
  plum::placeBefore(row(list), a);
  at(1.0F);
  a.destruct();
  at(1.5F);
  EXPECT_EQ(place(b), glm::vec2(0, 20));
  list.destruct();
  at(1.6F);
  (void)plum::UiSystem::nextFrameIn(world);
  at(1.7F);
  EXPECT_TRUE(idle(world));
}

TEST_F(LayoutTransitionTest, IsDescribedWithItsTime) {
  const flecs::entity list = column(root);
  EXPECT_TRUE(plum::writeField<LayoutTransition>(list, "seconds", "0.5"));
  EXPECT_EQ(list.get<LayoutTransition>().seconds, 0.5F);
  EXPECT_TRUE(plum::writeField<LayoutTransition>(list, "sizes", "false"));
  EXPECT_FALSE(list.get<LayoutTransition>().sizes);
  EXPECT_TRUE(list.get<LayoutTransition>().ease);  // the curve stays the program's
}

TEST_F(LayoutTransitionTest, ComesFromATemplateFile) {
  const auto templ = plum::readTemplate(world, R"(node("list",
  LayoutContainer{.gap = 2},
  LayoutTransition{.seconds = 1}))");
  ASSERT_TRUE(templ) << templ.error().message;
  const flecs::entity list = plum::instantiate(root, *templ);
  EXPECT_EQ(list.get<LayoutTransition>().seconds, 1.0F);
  const flecs::entity a = row(list);
  at(0.0F);
  plum::placeBefore(row(list), a);
  at(1.0F);
  at(1.5F);
  EXPECT_NEAR(seen(a).y, 22.0F * plum::ease::outCubic(0.5F), 0.02F);
}

}  // namespace
