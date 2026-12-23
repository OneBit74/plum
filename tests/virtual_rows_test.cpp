// SPDX-License-Identifier: MPL-2.0
// Rows only for what a scroll container shows (plum/ecs/src/widgets/virtual_rows.hpp), as a
// list with arbitrary rows uses them; the tree view's use is in tree_view_test.cpp.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <map>
#include <string>
#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "ui_fixture.hpp"
#include "widgets/virtual_rows.hpp"

namespace {

using namespace plum;
using namespace plum::detail;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

struct ItemRow {
  std::string key;
};

constexpr float kHeight = 20.0F;
constexpr float kGap = 5.0F;
constexpr float kPitch = kHeight + kGap;

// A list of named items in a scroll container 100 px high: four rows in view.
class VirtualRowsTest : public testing_support::UiFixture {
 protected:
  void SetUp() override {
    scroll = spawn(root, Transform2D{.position = {40, 30}, .rotation = 0.0F}, LayoutContainer{.direction = LayoutDirection::Column},
                   LayoutItem{SizeRule::fixed(200), SizeRule::fixed(100)}, ScrollContainer{.smooth = false});
    list = spawn(scroll, LayoutContainer{.direction = LayoutDirection::Column, .gap = kGap});
    for (int i = 0; i < 200; ++i) {
      items.push_back("item " + std::to_string(i));
    }
    step();
    step();
  }

  // What a list's step in updateWidgets() does.
  VirtualRows build(RowReuse reuse = RowReuse::Never) {
    KeyedRows<std::string> existing;
    std::vector<flecs::entity> laidOut;
    list.children([&](flecs::entity child) {
      if (const ItemRow* row = child.try_get<ItemRow>()) {
        existing.emplace_back(row->key, child);
        laidOut.push_back(child);
      }
    });
    const float height = measuredRowHeight(laidOut);
    const RowsWanted<std::string> wanted{.count = items.size(), .slots = slotsInView(list, height), .keep = keep, .rowHeight = height, .gap = kGap, .reuse = reuse};
    return buildVirtualRows(
        list, wanted, existing, [&](std::size_t slot) { return items[slot]; },
        [&](std::size_t slot) {
          ++made;
          return spawn(list, ItemRow{items[slot]}, LayoutContainer{},
                       LayoutItem{SizeRule::fixed(150), SizeRule::fixed(kHeight)});
        },
        [&](flecs::entity row, std::size_t slot) { row.set<ItemRow>({items[slot]}); });
  }
  void step(RowReuse reuse = RowReuse::Never) {
    placeVirtualRows(list, build(reuse));
    frame();
  }
  void scrollTo(float slots) {
    scroll.ensure<ScrollContainer>().offset.y = slots * kPitch;
    scroll.modified<ScrollContainer>();
    frame();
  }
  std::vector<std::string> keys() {
    std::vector<std::string> found;
    list.children([&](flecs::entity child) {
      if (const ItemRow* row = child.try_get<ItemRow>()) {
        found.push_back(row->key);
      }
    });
    return found;
  }
  flecs::entity row(const std::string& key) {
    flecs::entity found;
    list.children([&](flecs::entity child) {
      if (const ItemRow* r = child.try_get<ItemRow>(); r != nullptr && r->key == key) {
        found = child;
      }
    });
    return found;
  }

  flecs::entity scroll;
  flecs::entity list;
  std::vector<std::string> items;
  std::vector<std::string> keep;
  int made{0};
};

TEST_F(VirtualRowsTest, OnlyItemsInViewHaveRowsEachInItsPlaceInTheFullHeight) {
  EXPECT_LE(keys().size(), 4U + kOverscanRows + 1U);
  scrollTo(100);
  step();
  EXPECT_EQ(keys().front(), "item 92");
  EXPECT_LE(keys().size(), 4U + (2U * kOverscanRows) + 1U);
  EXPECT_FLOAT_EQ(list.get<LayoutRect>().size.y, (200.0F * kPitch) - kGap);
  // In the list's own coordinates, scrolling taken out.
  EXPECT_FLOAT_EQ(row("item 100").get<Transform2D>().position.y, 100.0F * kPitch);
}

TEST_F(VirtualRowsTest, RowsBelongToTheirItemUnlessTheyMayBeUsedForOthers) {
  const flecs::entity first = row("item 0");
  scrollTo(100);
  step();
  EXPECT_FALSE(first.is_alive());
  const std::vector<std::string> before = keys();
  const flecs::entity old = row(before.front());
  made = 0;
  scrollTo(50);
  step(RowReuse::ForOtherItems);
  EXPECT_TRUE(old.is_alive()) << "shows another item now";
  EXPECT_EQ(made, 0);
  EXPECT_EQ(keys().front(), "item 42");
}

TEST_F(VirtualRowsTest, ARowWhoseFieldHasTheFocusStaysAsDoTheKeptOnes) {
  const flecs::entity field = spawn(row("item 1"), TextField{}, LayoutItem{SizeRule::fixed(80), SizeRule::fixed(15)});
  frame();
  requestFocus(world, field);
  frame();
  ASSERT_TRUE(field.has<Focused>());
  EXPECT_EQ(childWithFocus(list), row("item 1"));
  keep = {"item 150", "no such item"};
  for (const RowReuse reuse : {RowReuse::Never, RowReuse::ForOtherItems}) {
    scrollTo(100);
    step(reuse);
    ASSERT_TRUE(field.is_alive());
    EXPECT_EQ(field.parent(), row("item 1"));
    EXPECT_TRUE(field.has<Focused>());
    EXPECT_FLOAT_EQ(row("item 1").get<Transform2D>().position.y, kPitch);
    EXPECT_FLOAT_EQ(row("item 150").get<Transform2D>().position.y, 150.0F * kPitch);
    scrollTo(0);
    step(reuse);
  }
}

TEST_F(VirtualRowsTest, AFocusedRowWhoseItemIsGoneIsReported) {
  const flecs::entity second = row("item 1");
  second.add<Interactive>().add<Focusable>();
  requestFocus(world, second);
  frame();
  items.erase(items.begin() + 1);
  const VirtualRows built = build();
  EXPECT_TRUE(built.focusLost);
  EXPECT_THAT(built.removed, ::testing::Contains(second));
  placeVirtualRows(list, built);
  EXPECT_FALSE(second.is_alive());
}

TEST_F(VirtualRowsTest, TwoItemsWithOneKeyLeaveNoRowsBehind) {
  items = {"a", "b", "a"};
  step();
  step();
  EXPECT_THAT(keys(), ElementsAre("a", "b", "a"));
  items = {"b"};
  step();
  EXPECT_THAT(keys(), ElementsAre("b"));
  items.clear();
  step();
  EXPECT_THAT(keys(), IsEmpty());
}

TEST_F(VirtualRowsTest, ATurnedListMakesTheSameRows) {
  scrollTo(100);
  step();
  const std::vector<std::string> upright = keys();
  scroll.ensure<Transform2D>().rotation = 0.7F;
  frame();
  step();
  EXPECT_EQ(keys(), upright);
}

TEST_F(VirtualRowsTest, OutsideAScrollContainerEveryItemHasARow) {
  scroll.remove<ScrollContainer>();
  step();
  EXPECT_EQ(keys(), items);
}

}  // namespace
