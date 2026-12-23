// SPDX-License-Identifier: MPL-2.0
// Scrolling for screen readers: what scroll containers tell, what they do when asked, and how a
// reader gets past the last row there is in a tree, a list and a table with rows for the view only.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "accessibility_fixture.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/table_view.hpp"
#include "plum/ecs/widgets.hpp"

namespace {

using namespace plum;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::IsSupersetOf;
using ::testing::Not;

class AccessScrollTest : public testing_support::AccessibilityTest {
 protected:
  // A list 200 by 100 of ten rows of 40 by 300.
  flecs::entity makeList(ScrollContainer scroll = {.horizontal = true, .smooth = false}) {
    list = spawn(root, Transform2D{}, LayoutContainer{.direction = LayoutDirection::Column},
                 LayoutItem{SizeRule::fixed(200), SizeRule::fixed(100)}, scroll);
    for (int i = 0; i < 10; ++i) {
      const flecs::entity row = makeButton(list, "Row " + std::to_string(i));
      row.set<LayoutItem>({SizeRule::fixed(300), SizeRule::fixed(40)});
      rows.push_back(row);
    }
    access.connect();
    frame();
    frame();
    return list;
  }
  AccessNode& of(flecs::entity e) { return access.tree.at(e.id()); }
  void ask(AccessActionRequest request) {
    access.actions = {std::move(request)};
    frame();
    frame();
  }
  [[nodiscard]] glm::vec2 offset() const { return list.get<ScrollContainer>().offset; }

  flecs::entity list;
  std::vector<flecs::entity> rows;
};

TEST_F(AccessScrollTest, AContainerTellsHowFarItIsScrolledAndTheWaysItCanStillGo) {
  makeList();
  EXPECT_EQ(of(list).role, AccessRole::ScrollView);
  EXPECT_EQ(of(list).scroll, (AccessScroll{.offset = {0, 0}, .range = {100, 300}}));
  EXPECT_THAT(of(list).actions, IsSupersetOf({AccessAction::ScrollDown, AccessAction::ScrollRight, AccessAction::SetScrollOffset}));
  EXPECT_THAT(of(list).actions, Not(Contains(AccessAction::ScrollUp)));
  EXPECT_THAT(of(list).actions, Not(Contains(AccessAction::ScrollLeft)));
  EXPECT_THAT(of(rows[7]).actions, Contains(AccessAction::ScrollIntoView));
  EXPECT_THAT(of(list).actions, Not(Contains(AccessAction::ScrollIntoView))) << "in no container itself";

  ask({.action = AccessAction::SetScrollOffset, .target = list.id(), .offset = glm::vec2{500, 300}});
  EXPECT_EQ(of(list).scroll, (AccessScroll{.offset = {100, 300}, .range = {100, 300}}));
  EXPECT_THAT(of(list).actions, IsSupersetOf({AccessAction::ScrollUp, AccessAction::ScrollLeft}));
  EXPECT_THAT(of(list).actions, Not(Contains(AccessAction::ScrollDown)));
}

TEST_F(AccessScrollTest, WhatFitsOrDoesNotScrollThatWayOffersNothing) {
  makeList({.smooth = false});  // up and down only, though the rows are wider
  EXPECT_EQ(of(list).scroll, (AccessScroll{.offset = {0, 0}, .range = {0, 300}}));
  EXPECT_THAT(of(list).actions, Not(Contains(AccessAction::ScrollRight)));
  for (const flecs::entity row : rows) {
    row.destruct();
  }
  frame();
  EXPECT_FALSE(of(list).scroll.has_value());
  EXPECT_THAT(of(list).actions, Not(Contains(AccessAction::SetScrollOffset)));
}

TEST_F(AccessScrollTest, PagesStepsAndPlacesAsAsked) {
  makeList();
  ask({.action = AccessAction::ScrollDown, .target = list.id()});
  EXPECT_FLOAT_EQ(offset().y, 87.5F) << "a page as PageDown's";
  ask({.action = AccessAction::ScrollUp, .target = list.id(), .byStep = true});
  EXPECT_FLOAT_EQ(offset().y, 39.5F) << "a step of the wheel";
  ask({.action = AccessAction::ScrollRight, .target = list.id(), .byStep = true});
  EXPECT_EQ(offset().x, 48.0F);
  ask({.action = AccessAction::ScrollLeft, .target = list.id()});
  EXPECT_EQ(offset().x, 0.0F);
  ask({.action = AccessAction::SetScrollOffset, .target = list.id(), .offset = glm::vec2{10, 120}});
  EXPECT_EQ(offset(), glm::vec2(10, 120));
  ask({.action = AccessAction::SetScrollOffset, .target = list.id()});  // to nowhere
  EXPECT_EQ(offset(), glm::vec2(10, 120));
  ask({.action = AccessAction::ScrollDown, .target = rows[2].id()});  // no scroll container
  EXPECT_EQ(offset(), glm::vec2(10, 120));
}

TEST_F(AccessScrollTest, WhatIsAskedForComesIntoViewInATurnedListToo) {
  makeList();
  ask({.action = AccessAction::ScrollIntoView, .target = rows[7].id()});
  EXPECT_EQ(offset().y, 220.0F);  // its lower edge at the list's
  list.set<Transform2D>({.position = {300, 100}, .rotation = 1.5707964F});
  frame();
  ask({.action = AccessAction::ScrollIntoView, .target = rows[1].id()});
  EXPECT_NEAR(offset().y, 40.0F, 0.01F);
}

TEST_F(AccessScrollTest, BehindAModalNothingScrolls) {
  makeList();
  spawn(root, Transform2D{}, LayoutContainer{}, LayoutItem{SizeRule::fixed(100), SizeRule::fixed(50)}, Modal{});
  frame();
  ask({.action = AccessAction::ScrollDown, .target = list.id()});
  ask({.action = AccessAction::ScrollIntoView, .target = rows[9].id()});
  EXPECT_EQ(offset().y, 0.0F);
}

// Where a list scrolls smoothly, the node tells where it is.
TEST_F(AccessScrollTest, ASmoothListTellsWholePixelsOnTheWay) {
  makeList({});
  float seconds = 1.0F;
  const auto tick = [&] {
    ui.update(root, {.pointer = {.inside = true}, .seconds = seconds += 0.016F}, renderer);
  };
  tick();
  access.actions = {{.action = AccessAction::ScrollDown, .target = list.id()}};
  tick();
  tick();
  const float underway = of(list).scroll->offset.y;
  EXPECT_GT(underway, 0.0F);
  EXPECT_LT(underway, 87.0F);
  EXPECT_EQ(underway, std::round(underway));
  for (int i = 0; i < 100; ++i) {
    tick();
  }
  EXPECT_EQ(of(list).scroll->offset.y, 88.0F);
}

// A reader goes on by asking for the last row there is, as VoiceOver does with each element its
// cursor comes to: behind it new ones are made, and it is still the same node.
class PastTheLastRowTest : public testing_support::AccessibilityTest {
 protected:
  // Six frames of a tenth of a second each: what scrolls smoothly gets there.
  void frames() {
    for (int i = 0; i < 6; ++i) {
      ui.update(root, {.pointer = {.inside = true}, .seconds = seconds += 0.1F}, renderer);
    }
  }
  // `rowsIn`: the nodes of the rows, in order. Goes on until item `goal` has one.
  void walk(int goal, const std::function<std::vector<AccessNode>()>& rowsIn,
            const std::function<int(const AccessNode&)>& numberOf) {
    access.connect();
    frames();
    int last = 0;
    for (int step = 0; step < 200 && last < goal; ++step) {
      const std::vector<AccessNode> now = rowsIn();
      ASSERT_FALSE(now.empty());
      ASSERT_LT(now.size(), 100U) << "rows for the view only";
      const AccessNode& end = now.back();
      ASSERT_THAT(end.actions, Contains(AccessAction::ScrollIntoView));
      ASSERT_TRUE(step == 0 || numberOf(end) > last) << "stuck at " << last;
      last = numberOf(end);
      access.actions = {{.action = AccessAction::ScrollIntoView, .target = end.id}};
      frames();
      ASSERT_TRUE(access.tree.contains(end.id));
      EXPECT_TRUE(world.is_alive(end.id)) << "what the reader stands on";
      EXPECT_EQ(numberOf(access.tree.at(end.id)), last);
    }
    EXPECT_GE(last, goal);
  }
  std::vector<AccessNode> nodesOf(AccessRole role) {
    std::vector<AccessNode> found;
    for (const AccessNode& n : tree()) {
      if (n.role == role) {
        found.push_back(n);
      }
    }
    return found;
  }
  State<std::vector<int>> numbers(int count) {
    const State<std::vector<int>> items;
    items.mutate([count](std::vector<int>& v) {
      for (int i = 0; i < count; ++i) {
        v.push_back(i);
      }
    });
    return items;
  }

  float seconds{1.0F};
};

TEST_F(PastTheLastRowTest, InATree) {
  const flecs::entity scroll = spawn(root, Transform2D{}, LayoutContainer{.direction = LayoutDirection::Column},
                                     LayoutItem{SizeRule::fixed(300), SizeRule::fixed(200)}, ScrollContainer{.smooth = false});
  TreeView view;
  for (int i = 0; i < 300; ++i) {
    view.items.push_back({.key = static_cast<std::uint64_t>(i + 1), .label = "Item " + std::to_string(i + 1)});
  }
  spawn(scroll, view, LayoutContainer{.direction = LayoutDirection::Column});
  walk(300, [this] { return nodesOf(AccessRole::TreeItem); }, [](const AccessNode& n) { return n.setPosition.value_or(0); });
}

TEST_F(PastTheLastRowTest, InAList) {
  const flecs::entity list =
      spawn(root, Transform2D{}, LayoutContainer{.direction = LayoutDirection::Column},
            LayoutItem{SizeRule::fixed(300), SizeRule::fixed(200)}, ScrollContainer{.smooth = false}, ListView{.rowHeight = 20.0F});
  bindList(list, numbers(300), [](int i) { return i; }, [](flecs::entity parent, const State<int>& item) {
    const flecs::entity row = spawn(parent, LayoutContainer{});
    makeLabel(row, "Name " + std::to_string(item.peek() + 1));
    return row; });
  walk(300, [this] { return nodesOf(AccessRole::ListItem); }, [](const AccessNode& n) { return n.setPosition.value_or(0); });
}

// The part of a table that scrolls is no node: the table's own tells and does it.
TEST_F(PastTheLastRowTest, InATable) {
  const flecs::entity table = spawn(root, Transform2D{}, LayoutItem{SizeRule::fixed(300), SizeRule::fixed(200)},
                                    TableView{.columns = {{.title = "Name"}}, .rowHeight = 20.0F});
  bindTable(table, numbers(300), [](int i) { return i; }, [](int i) { return "Name " + std::to_string(i + 1); });
  const auto rowsIn = [this] {
    std::vector<AccessNode> found = nodesOf(AccessRole::Row);
    std::erase_if(found, [](const AccessNode& n) { return n.rowIndex == 1; });  // the header
    return found;
  };
  walk(301, rowsIn, [](const AccessNode& n) { return n.rowIndex.value_or(0); });
  const AccessNode& whole = access.tree.at(table.id());
  ASSERT_TRUE(whole.scroll.has_value());
  EXPECT_EQ(whole.scroll->offset.y, whole.scroll->range.y);
  EXPECT_THAT(whole.actions, Contains(AccessAction::ScrollUp));
  access.actions = {{.action = AccessAction::SetScrollOffset, .target = table.id(), .offset = glm::vec2{0.0F}}};
  frames();
  EXPECT_EQ(rowsIn().front().rowIndex, 2);
}

}  // namespace
