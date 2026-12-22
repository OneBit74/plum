// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <string>

#include "plum/core/slot_map.hpp"

namespace {

TEST(SlotMapTest, FindsInsertedValuesUntilRemoved) {
  plum::SlotMap<std::string> map;
  const std::uint32_t a = *map.insert("a");
  const std::uint32_t b = *map.insert("b");
  ASSERT_NE(map.find(a), nullptr);
  EXPECT_EQ(*map.find(b), "b");

  EXPECT_EQ(map.remove(a), "a");
  EXPECT_EQ(map.find(a), nullptr);
  EXPECT_FALSE(map.remove(a).has_value());  // not twice
  EXPECT_EQ(*map.find(b), "b");
}

TEST(SlotMapTest, StaleIdsDoNotSeeTheNextValueInTheirSlot) {
  plum::SlotMap<int> map;
  const std::uint32_t first = *map.insert(1);
  map.remove(first);
  const std::uint32_t second = *map.insert(2);

  EXPECT_EQ(first & 0xFFFFU, second & 0xFFFFU);  // the slot is reused...
  EXPECT_NE(first, second);                      // ...under a new generation
  EXPECT_EQ(map.find(first), nullptr);
  EXPECT_EQ(*map.find(second), 2);
  EXPECT_FALSE(map.remove(first).has_value());
  EXPECT_EQ(*map.find(second), 2);
}

TEST(SlotMapTest, UnknownIdsFindNothing) {
  plum::SlotMap<int> map;
  EXPECT_EQ(map.find(12345), nullptr);
  EXPECT_FALSE(map.remove(0).has_value());
}

}  // namespace
