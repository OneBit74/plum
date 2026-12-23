// SPDX-License-Identifier: MPL-2.0
#include <vector>

#include <gtest/gtest.h>

#include "plum/platform/window.hpp"

namespace plum {
namespace {

// A laptop screen (menu bar 25, Dock 80 tall) and a monitor to its right.
std::vector<Monitor> setup() {
  return {{.name = "Built-in", .position = {0, 0}, .size = {1512, 982}, .workPosition = {0, 25},
           .workSize = {1512, 877}, .contentScale = 2.0F, .primary = true},
          {.name = "External", .position = {1512, -200}, .size = {2560, 1440}, .workPosition = {1512, -200},
           .workSize = {2560, 1440}, .contentScale = 1.0F, .primary = false}};
}

TEST(KeepOnScreen, AWindowInsideAWorkAreaStaysWhereItIs) {
  const ScreenRect rect{.position = {2000, 100}, .size = {800, 600}};
  EXPECT_EQ(keepOnScreen(rect, setup()), rect);
  EXPECT_EQ(keepOnScreen(rect, {}), rect);  // nothing known: unchanged
}

TEST(KeepOnScreen, AWindowOnAMonitorThatIsGoneMovesOntoThePrimary) {
  // Saved on the external monitor, which is unplugged now.
  const std::vector<Monitor> laptop{setup().front()};
  const ScreenRect kept = keepOnScreen({.position = {2000, 100}, .size = {800, 600}}, laptop);
  EXPECT_EQ(kept.size, (glm::vec2{800, 600}));
  EXPECT_EQ(kept.position, (glm::vec2{1512 - 800, 100}));
}

TEST(KeepOnScreen, PartlyUnderTheDockOrMenuBarItMovesInAndShrinksWhenTooLarge) {
  EXPECT_EQ(keepOnScreen({.position = {100, 500}, .size = {400, 500}}, setup()),
            (ScreenRect{.position = {100, 902 - 500}, .size = {400, 500}}));
  EXPECT_EQ(keepOnScreen({.position = {100, 0}, .size = {400, 300}}, setup()).position, (glm::vec2{100, 25}));
  const std::vector<Monitor> laptop{setup().front()};
  EXPECT_EQ(keepOnScreen({.position = {-50, 10}, .size = {3000, 2000}}, laptop),
            (ScreenRect{.position = {0, 25}, .size = {1512, 877}}));
}

TEST(KeepOnScreen, AcrossTwoMonitorsItMovesOntoTheOneShowingMostOfIt) {
  const ScreenRect kept = keepOnScreen({.position = {1312, 100}, .size = {800, 600}}, setup());
  EXPECT_EQ(kept.position, (glm::vec2{1512, 100}));  // 600 of 800 px were on the external one
}

TEST(TitleBarInReach, NeedsAPieceToTakeHoldOfInsideAWorkArea) {
  const auto inReach = [](glm::vec2 position) {
    return titleBarInReach({.position = position, .size = {400, 28}}, setup());
  };
  EXPECT_TRUE(inReach({100, 100}));
  EXPECT_TRUE(inReach({-370, 100}));   // 30 px of it show at the left edge
  EXPECT_FALSE(inReach({-380, 100}));  // only 20 are too narrow
  EXPECT_FALSE(inReach({100, 0}));     // under the menu bar
  EXPECT_TRUE(inReach({100, 880}));    // most of its height above the Dock
  EXPECT_FALSE(inReach({100, 895}));
  EXPECT_TRUE(inReach({1312, 100}));   // across two monitors
  EXPECT_FALSE(inReach({5000, 100}));
  EXPECT_TRUE(titleBarInReach({.position = {5000, 100}, .size = {400, 28}}, {}));  // nothing known
  EXPECT_TRUE(titleBarInReach({}, setup()));                                         // a canvas
  EXPECT_TRUE(titleBarInReach({.position = {0, 100}, .size = {10, 28}}, setup()));   // all of a narrow one
}

}  // namespace
}  // namespace plum
