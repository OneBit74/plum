// DockSpace: tabs docked beside or into stacks (dockTab, and by dragging with a preview),
// emptied stacks removed and one-pane splits collapsed.
#include <gtest/gtest.h>

#include <map>
#include <numbers>
#include <string>
#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/render/affine2d.hpp"
#include "mocks.hpp"

namespace {

using namespace plum;
using ::testing::NiceMock;
using ::testing::Return;

class DockSpaceTest : public ::testing::Test {
 protected:
  void SetUp() override { ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{1200, 900})); }

  // A dock of 606 x 400 at (100, 100): stack A (a1, a2) beside stack B (b1).
  void make(Transform2D placement = {}) {
    placement.position += glm::vec2{100, 100};
    dock = spawn(root, placement, DockSpace{.group = "d"}, LayoutItem{SizeRule::fixed(606), SizeRule::fixed(400)});
    const flecs::entity split = spawn(dock, SplitPane{.ratios = {1, 1}});
    a = stack(split, {"a1", "a2"});
    b = stack(split, {"b1"});
    // The requests of every stack (also of stacks made by docking) arrive at the dock.
    dock.observe<TabDockRequested>([this](TabDockRequested& r) {
      requests.push_back(r);
      dockTab(r.tabs, r.index, r.stack, r.side);
    });
    frame();
    frame();
  }
  flecs::entity stack(flecs::entity parent, std::vector<std::string> labels) {
    const flecs::entity s = spawn(parent, Tabs{.labels = labels, .detachable = true, .group = "d"});
    for (const std::string& label : labels) {
      pages[label] = spawn(s, LayoutItem{SizeRule::grow(), SizeRule::grow()}, BoxVisual{});
    }
    return s;
  }
  void frame(PointerState p = {}) {
    p.inside = true;
    ui.update(root, {.pointer = p}, renderer);
  }
  [[nodiscard]] static std::vector<std::string> labels(flecs::entity tabs) { return tabs.get<Tabs>().labels; }
  [[nodiscard]] flecs::entity treeRoot() const {
    flecs::entity found;
    dock.children([&found](flecs::entity c) {
      if (c.has<SplitPane>() || c.has<Tabs>()) {
        found = c;
      }
    });
    return found;
  }
  [[nodiscard]] static std::vector<flecs::entity> panes(flecs::entity split) {
    std::vector<flecs::entity> found;
    split.children([&found](flecs::entity c) {
      if ((c.has<SplitPane>() || c.has<Tabs>()) && !c.has<SplitDivider>()) {
        found.push_back(c);
      }
    });
    return found;
  }
  [[nodiscard]] static flecs::entity tabOf(flecs::entity tabs, int index) {
    flecs::entity found;
    tabs.children([&](flecs::entity bar) {
      if (bar.has<TabBar>()) {
        bar.children([&](flecs::entity t) {
          if (t.has<Tab>() && t.get<Tab>().index == index) {
            found = t;
          }
        });
      }
    });
    return found;
  }

  flecs::world world;
  UiSystem ui{world};
  NiceMock<testing_support::MockRenderer> renderer;
  flecs::entity root = world.entity().set<Transform2D>({}).set<LayoutContainer>({});
  flecs::entity dock;
  flecs::entity a;
  flecs::entity b;
  std::map<std::string, flecs::entity> pages;
  std::vector<TabDockRequested> requests;
};

TEST_F(DockSpaceTest, DockingBesideAStackSplitsItAndEmptiedStacksGo) {
  make();
  const flecs::entity split = treeRoot();
  // Below B: a column split in B's place holds B and the new stack.
  ASSERT_TRUE(dockTab(a, 1, b, DockSide::Bottom));
  frame();
  frame();
  EXPECT_EQ(labels(a), (std::vector<std::string>{"a1"}));
  const std::vector<flecs::entity> top = panes(split);
  ASSERT_EQ(top.size(), 2U);
  EXPECT_EQ(top[0], a);
  ASSERT_TRUE(top[1].has<SplitPane>());
  EXPECT_TRUE(top[1].get<SplitPane>().vertical);
  const std::vector<flecs::entity> column = panes(top[1]);
  ASSERT_EQ(column.size(), 2U);
  EXPECT_EQ(column[0], b);
  EXPECT_EQ(labels(column[1]), (std::vector<std::string>{"a2"}));
  EXPECT_EQ(pages["a2"].parent(), column[1]);
  EXPECT_NEAR(b.get<LayoutRect>().size.y + column[1].get<LayoutRect>().size.y, 400.0F - 6.0F, 1.0e-3F);
  EXPECT_NEAR(b.get<LayoutRect>().size.x, 300.0F, 1.0e-3F);  // B keeps its width

  // a1 into B: A is empty and goes; the row split is left with one pane, which takes its
  // place (the column split now fills the dock).
  ASSERT_TRUE(dockTab(a, 0, b, DockSide::Center));
  frame();
  frame();
  EXPECT_FALSE(a.is_alive());
  EXPECT_FALSE(split.is_alive());
  EXPECT_EQ(treeRoot(), top[1]);
  EXPECT_EQ(labels(b), (std::vector<std::string>{"b1", "a1"}));
  EXPECT_NEAR(b.get<LayoutRect>().size.x, 606.0F, 1.0e-3F);
  // Its own last tab cannot be docked beside itself; the last stack stays when emptied.
  EXPECT_FALSE(dockTab(column[1], 0, column[1], DockSide::Left));
}

TEST_F(DockSpaceTest, DockingAlongTheSplitsAxisSharesTheStacksRoom) {
  make();
  ASSERT_TRUE(dockTab(a, 1, a, DockSide::Right));  // beside itself, in the same row
  frame();
  frame();
  const std::vector<flecs::entity> row = panes(treeRoot());
  ASSERT_EQ(row.size(), 3U);
  EXPECT_EQ(row[0], a);
  EXPECT_EQ(labels(row[1]), (std::vector<std::string>{"a2"}));
  EXPECT_EQ(row[2], b);
  EXPECT_EQ(treeRoot().get<SplitPane>().ratios, (std::vector<float>{0.5F, 0.5F, 1.0F}));
  EXPECT_NEAR(a.get<LayoutRect>().size.x, 148.5F, 1.0e-3F);  // a quarter of 606 - 2 x 6
  EXPECT_NEAR(b.get<LayoutRect>().size.x, 297.0F, 1.0e-3F);
}

TEST_F(DockSpaceTest, ATabDraggedOverAStacksEdgeShowsWhereItGoesAndDocksThere) {
  make({.rotation = std::numbers::pi_v<float> / 2.0F});  // turned: B's right edge points down
  const flecs::entity tab = tabOf(a, 1);
  ASSERT_TRUE(tab.is_valid());
  const glm::vec2 from = transformPoint(tab.get<WorldTransform2D>().matrix, tab.get<LayoutRect>().size * 0.5F);
  const glm::mat3& onB = b.get<WorldTransform2D>().matrix;
  const glm::vec2 size = b.get<LayoutRect>().size;
  const glm::vec2 to = transformPoint(onB, {size.x * 0.92F, size.y * 0.6F});  // B's right edge
  frame({.position = from});
  frame({.position = from, .primaryDown = true});
  for (int i = 1; i <= 4; ++i) {
    frame({.position = glm::mix(from, to, static_cast<float>(i) / 4.0F), .primaryDown = true});
  }
  frame({.position = to, .primaryDown = true});
  // The preview covers B's right half, drawn over B.
  flecs::entity preview;
  dock.children([&preview](flecs::entity e) {  // a tag: found by has(), not by each()
    if (e.has<DockPreview>()) {
      preview = e;
    }
  });
  ASSERT_TRUE(preview.is_valid());
  EXPECT_FALSE(preview.has<Hidden>());
  // Where B's right half is drawn (the preview hangs on the dock, placed through B).
  const glm::vec2 corner = transformPoint(preview.get<WorldTransform2D>().matrix, {0, 0});
  EXPECT_NEAR(glm::distance(corner, transformPoint(onB, {size.x * 0.5F, 0.0F})), 0.0F, 1.0e-3F);
  EXPECT_EQ(preview.get<BoxVisual>().size, glm::vec2(size.x * 0.5F, size.y));
  frame({.position = to});
  frame({.position = to});
  frame({.position = to});
  ASSERT_EQ(requests.size(), 1U);
  EXPECT_EQ(requests[0].stack, b);
  EXPECT_EQ(requests[0].side, DockSide::Right);
  EXPECT_EQ(requests[0].tabs, a);
  EXPECT_TRUE(preview.has<Hidden>());
  // Docked: a new stack with a2 to B's right, in the same row (the row's axis).
  const flecs::entity row = b.parent();
  ASSERT_TRUE(row.has<SplitPane>());
  EXPECT_FALSE(row.get<SplitPane>().vertical);
  const std::vector<flecs::entity> three = panes(row);
  ASSERT_EQ(three.size(), 3U);
  EXPECT_EQ(three[0], a);
  EXPECT_EQ(three[1], b);
  EXPECT_EQ(labels(three[2]), (std::vector<std::string>{"a2"}));
}

TEST_F(DockSpaceTest, TabsTornOffUntilTheDockIsEmptyCanBeDockedBack) {
  make();
  std::vector<flecs::entity> windows;
  dock.observe<TabDetachRequested>([&windows](TabDetachRequested& r) {
    windows.push_back(detachTab(r.tabs, r.index, r.screenPosition));
  });
  // Every tab into a window of its own, by the API (as the dock's handler does).
  windows.push_back(detachTab(a, 1, {900, 100}));
  frame();
  windows.push_back(detachTab(a, 0, {900, 300}));
  frame();
  windows.push_back(detachTab(b, 0, {900, 500}));
  for (int i = 0; i < 3; ++i) {
    frame();
  }
  ASSERT_TRUE(treeRoot().is_valid());
  ASSERT_TRUE(treeRoot().has<Tabs>());  // the last stack stays, empty
  EXPECT_TRUE(treeRoot().get<Tabs>().labels.empty());
  const auto torn = [](flecs::entity window) {
    flecs::entity found;
    window.children([&found](flecs::entity c) {
      if (c.has<Tabs>()) {
        found = c;
      }
    });
    return found;
  };
  // Back by dragging the first window's tab into the middle of the empty stack.
  const flecs::entity copy = torn(windows[0]);
  ASSERT_TRUE(copy.is_valid());
  const flecs::entity tab = tabOf(copy, 0);
  ASSERT_TRUE(tab.is_valid());
  const glm::vec2 from = transformPoint(tab.get<WorldTransform2D>().matrix, tab.get<LayoutRect>().size * 0.5F);
  const flecs::entity empty = treeRoot();
  const glm::vec2 to = transformPoint(empty.get<WorldTransform2D>().matrix, empty.get<LayoutRect>().size * 0.5F);
  frame({.position = from});
  frame({.position = from, .primaryDown = true});
  for (int i = 1; i <= 4; ++i) {
    frame({.position = glm::mix(from, to, static_cast<float>(i) / 4.0F), .primaryDown = true});
  }
  frame({.position = to, .primaryDown = true});
  // The preview covers the whole empty stack: dropped there, the tab goes into it.
  flecs::entity preview;
  dock.children([&preview](flecs::entity e) {
    if (e.has<DockPreview>()) {
      preview = e;
    }
  });
  ASSERT_TRUE(preview.is_valid());
  EXPECT_FALSE(preview.has<Hidden>());
  EXPECT_EQ(preview.get<BoxVisual>().size, empty.get<LayoutRect>().size);
  frame({.position = to});
  for (int i = 0; i < 3; ++i) {
    frame({.position = to});
  }
  ASSERT_FALSE(requests.empty());
  EXPECT_EQ(requests.back().side, DockSide::Center);
  EXPECT_EQ(treeRoot().get<Tabs>().labels, std::vector<std::string>{"a2"});
  // The others by the API: beside and into.
  ASSERT_TRUE(dockTab(torn(windows[1]), 0, treeRoot(), DockSide::Left));
  for (int i = 0; i < 3; ++i) {
    frame();
  }
  ASSERT_TRUE(treeRoot().has<SplitPane>());
  const flecs::entity right = panes(treeRoot()).back();
  ASSERT_TRUE(dockTab(torn(windows[2]), 0, right, DockSide::Center));
  for (int i = 0; i < 3; ++i) {
    frame();
  }
  EXPECT_EQ(right.get<Tabs>().labels, (std::vector<std::string>{"a2", "b1"}));
}

}  // namespace
