// SPDX-License-Identifier: MPL-2.0
// SplitPane: panes in proportion to their ratios, dividers that move them (pointer and keys).
#include <gtest/gtest.h>

#include <numbers>
#include <vector>

#include <glm/gtc/constants.hpp>

#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/render/affine2d.hpp"
#include "ui_fixture.hpp"

namespace {

using namespace plum;

class SplitPaneTest : public plum::testing_support::UiFixture {
 protected:
  SplitPaneTest() : UiFixture{{1000, 800}} { root.set<LayoutContainer>({}); }
  // A split of `size` at (100, 100), `placement` applied on top, with `count` panes.
  void make(SplitPane options, glm::vec2 size, int count, Transform2D placement = {}) {
    placement.position += glm::vec2{100, 100};
    split = spawn(root, placement, std::move(options), LayoutItem{SizeRule::fixed(size.x), SizeRule::fixed(size.y)});
    panes.clear();
    for (int i = 0; i < count; ++i) {
      panes.push_back(spawn(split, BoxVisual{}));
    }
    split.observe<SplitResized>([this](SplitResized& resized) { resizes.push_back(resized.before); });
    frame();
    frame();
  }
  [[nodiscard]] std::vector<flecs::entity> dividers() const {
    std::vector<flecs::entity> found;
    split.children([&found](flecs::entity c) {
      if (c.has<SplitDivider>()) {
        found.push_back(c);
      }
    });
    return found;
  }
  [[nodiscard]] static glm::vec2 size(flecs::entity e) { return e.get<LayoutRect>().size; }
  void drag(glm::vec2 from, glm::vec2 to) {
    frame({.position = from});
    frame({.position = from, .primaryDown = true});
    frame({.position = glm::mix(from, to, 0.5F), .primaryDown = true});
    frame({.position = to, .primaryDown = true});
    frame({.position = to});
    frame({.position = to});
  }

  flecs::entity split;
  std::vector<flecs::entity> panes;
  std::vector<int> resizes;
};

TEST_F(SplitPaneTest, PanesShareTheRoomWithoutTheDividersInTheirRatios) {
  make({.ratios = {1, 3}, .divider = 6}, {406, 200}, 2);
  ASSERT_EQ(dividers().size(), 1U);
  EXPECT_FLOAT_EQ(size(panes[0]).x, 100.0F);
  EXPECT_FLOAT_EQ(size(panes[1]).x, 300.0F);
  EXPECT_FLOAT_EQ(size(panes[0]).y, 200.0F);  // across: the split's height
  EXPECT_FLOAT_EQ(size(dividers()[0]).x, 6.0F);
  // In order: pane, divider, pane.
  std::vector<flecs::entity> order;
  split.children([&order](flecs::entity c) {
    if (c.has<Transform2D>()) {  // not the test's observer
      order.push_back(c);
    }
  });
  EXPECT_EQ(order, (std::vector<flecs::entity>{panes[0], dividers()[0], panes[1]}));
  EXPECT_FLOAT_EQ(panes[1].get<Transform2D>().position.x, 106.0F);
  // Missing ratios count 1; a pane with large content still gets its share.
  make({.vertical = true}, {200, 512}, 3);
  spawn(panes[0], LayoutItem{SizeRule::fixed(100), SizeRule::fixed(400)});
  frame();
  ASSERT_EQ(dividers().size(), 2U);
  for (const flecs::entity pane : panes) {
    EXPECT_FLOAT_EQ(size(pane).y, 500.0F / 3.0F);
  }
}

TEST_F(SplitPaneTest, ADividerDraggedMovesTheBoundaryWithThePointerOnATurnedSplit) {
  // Turned a quarter: the split's x axis points down the screen.
  make({.ratios = {1, 1}, .minPane = 50, .divider = 6}, {406, 100}, 2,
       {.rotation = std::numbers::pi_v<float> / 2.0F});
  const glm::vec2 at = center(dividers()[0]);
  drag(at, at + glm::vec2{8, 40});  // 40 along the split's axis (8 across: ignored)
  EXPECT_NEAR(size(panes[0]).x, 240.0F, 1.0e-3F);
  EXPECT_NEAR(size(panes[1]).x, 160.0F, 1.0e-3F);
  const SplitPane& s = split.get<SplitPane>();
  ASSERT_EQ(s.ratios.size(), 2U);
  EXPECT_NEAR(s.ratios[0] / s.ratios[1], 240.0F / 160.0F, 1.0e-4F);
  EXPECT_FALSE(resizes.empty());
  EXPECT_EQ(resizes.back(), 0);
  // Not past the other pane's minimum.
  drag(center(dividers()[0]), center(dividers()[0]) + glm::vec2{0, 300});
  EXPECT_NEAR(size(panes[1]).x, 50.0F, 1.0e-3F);
  EXPECT_NEAR(size(panes[0]).x, 350.0F, 1.0e-3F);
}

TEST_F(SplitPaneTest, ChangingItsDirectionLaysThePanesOutAnewInTheSameFrame) {
  make({.ratios = {1, 3}, .minPane = 20, .divider = 8}, {208, 108}, 2);
  EXPECT_EQ(size(panes[1]), glm::vec2(150, 108));
  split.ensure<SplitPane>().vertical = true;
  split.modified<SplitPane>();
  frame();
  EXPECT_EQ(size(panes[0]), glm::vec2(208, 25));
  EXPECT_EQ(size(panes[1]), glm::vec2(208, 75));
  EXPECT_EQ(size(dividers()[0]), glm::vec2(208, 8));
  split.ensure<SplitPane>().vertical = false;
  split.modified<SplitPane>();
  frame();
  EXPECT_EQ(size(panes[0]), glm::vec2(50, 108));
  EXPECT_EQ(size(panes[1]), glm::vec2(150, 108));
}

// The panes' smallest sizes are more than its height.
TEST_F(SplitPaneTest, ChangingItsDirectionKeepsThePanesSmallestSizes) {
  make({.minPane = 48, .divider = 8}, {200, 100}, 2);
  split.ensure<SplitPane>().vertical = true;
  split.modified<SplitPane>();
  frame();
  EXPECT_EQ(size(panes[0]), glm::vec2(200, 48));
  EXPECT_EQ(size(split), glm::vec2(200, 104));
}

TEST_F(SplitPaneTest, HiddenPanesTakeNoRoomAndKeepTheirShares) {
  make({.ratios = {1, 2, 1}, .divider = 4}, {408, 100}, 3);
  ASSERT_EQ(dividers().size(), 2U);
  panes[1].add<Hidden>();
  frame();
  frame();
  ASSERT_EQ(dividers().size(), 1U);
  EXPECT_EQ(dividers()[0].get<SplitDivider>().before, 0);
  EXPECT_EQ(dividers()[0].get<SplitDivider>().after, 2);
  EXPECT_FLOAT_EQ(size(panes[0]).x, 202.0F);
  EXPECT_FLOAT_EQ(size(panes[2]).x, 202.0F);
  // Moving that divider changes panes 0 and 2 only.
  drag(center(dividers()[0]), center(dividers()[0]) + glm::vec2{-42, 0});
  EXPECT_NEAR(split.get<SplitPane>().ratios[1], 2.0F, 1.0e-6F);
  panes[1].remove<Hidden>();
  frame();
  frame();
  ASSERT_EQ(dividers().size(), 2U);
  // Pane 0 keeps its share (2 x 160 / 404 of the two), pane 1 its 2 of now 4.
  EXPECT_NEAR(size(panes[0]).x, 400.0F * (320.0F / 404.0F) / 4.0F, 1.0e-3F);
  EXPECT_NEAR(size(panes[1]).x, 200.0F, 1.0e-3F);
}

// Drawing and picking go by the same clip; turned, it is cut along the pane's own edge.
TEST_F(SplitPaneTest, APaneTooSmallForItsContentCutsItOffAlsoWhenTurned) {
  make({.divider = 6}, {406, 200}, 2, {.rotation = 0.4F});
  panes[0].set<LayoutContainer>({});
  const flecs::entity wide = spawn(panes[0], BoxVisual{}, Interactive{}, LayoutItem{SizeRule::fixed(150), SizeRule::fixed(50), {150, 50}});
  frame();
  frame();
  const auto at = [&](glm::vec2 local) { return transformPoint(panes[0].get<WorldTransform2D>().matrix, local); };
  EXPECT_FALSE(visibleClip(wide)) << "with enough room nothing is clipped";
  EXPECT_EQ(pickTopmost(root, at({140, 25})), wide);
  split.set<LayoutItem>({SizeRule::fixed(206), SizeRule::fixed(200)});  // panes of 100
  frame();
  frame();
  ASSERT_FLOAT_EQ(size(panes[0]).x, 100.0F);
  ASSERT_FLOAT_EQ(size(wide).x, 150.0F);
  EXPECT_TRUE(visibleClip(wide));
  EXPECT_EQ(pickTopmost(root, at({90, 25})), wide);
  EXPECT_NE(pickTopmost(root, at({140, 25})), wide) << "that is the other pane";
}

TEST_F(SplitPaneTest, ArrowKeysMoveAFocusedDivider) {
  make({.ratios = {1, 1}, .divider = 6}, {406, 100}, 2);
  const flecs::entity divider = dividers()[0];
  ASSERT_TRUE(divider.has<Focusable>());
  ui.focus().focus(divider);
  frame({}, {KeyEvent{.key = Key::Right, .action = KeyAction::Press}});
  frame();
  EXPECT_NEAR(size(panes[0]).x, 216.0F, 1.0e-3F);
  frame({}, {KeyEvent{.key = Key::Left, .action = KeyAction::Press}});
  frame({}, {KeyEvent{.key = Key::Left, .action = KeyAction::Repeat}});
  frame();
  EXPECT_NEAR(size(panes[0]).x, 184.0F, 1.0e-3F);
  frame({}, {KeyEvent{.key = Key::Down, .action = KeyAction::Press}});  // across: nothing
  frame();
  EXPECT_NEAR(size(panes[0]).x, 184.0F, 1.0e-3F);
}

// A split at a time of its own choosing: clicks need a clock.
class SplitPaneClickTest : public SplitPaneTest {
 protected:
  void at(float seconds, PointerState p) {
    p.inside = true;
    ui.update(root, {.pointer = p, .seconds = seconds}, renderer);
  }
  // Pressed and released in place, 0.05 s apart.
  void click(float seconds, glm::vec2 where) {
    at(seconds, {.position = where});
    at(seconds + 0.02F, {.position = where, .primaryDown = true});
    at(seconds + 0.05F, {.position = where});
  }
  [[nodiscard]] std::vector<float> ratios() const { return split.get<SplitPane>().ratios; }
};

TEST_F(SplitPaneClickTest, ADoubleClickOnADividerBringsTheOriginalSharesBackOnATurnedSplit) {
  make({.ratios = {1, 2, 1}, .divider = 6}, {412, 100}, 3, {.rotation = std::numbers::pi_v<float> / 2.0F});
  drag(center(dividers()[0]), center(dividers()[0]) + glm::vec2{0, 30});
  drag(center(dividers()[1]), center(dividers()[1]) + glm::vec2{0, 20});
  const std::vector<float> moved = ratios();
  ASSERT_NE(moved, (std::vector<float>{1, 2, 1}));
  resizes.clear();
  click(10.0F, center(dividers()[1]));
  EXPECT_EQ(ratios(), moved);  // one click changes nothing
  click(11.0F, center(dividers()[1]));
  EXPECT_EQ(ratios(), moved);  // too late for a double click
  click(11.2F, center(dividers()[1]));
  EXPECT_EQ(ratios(), (std::vector<float>{1, 2, 1}));  // every pane's share
  EXPECT_EQ(resizes, (std::vector<int>{1}));
  at(11.4F, {});
  EXPECT_NEAR(size(panes[0]).x, 100.0F, 1.0e-3F);
}

TEST_F(SplitPaneClickTest, SharesSetByTheApplicationBecomeTheOriginalOnes) {
  make({.divider = 6}, {406, 100}, 2);
  split.ensure<SplitPane>().ratios = {1, 3};
  split.modified<SplitPane>();
  at(1.0F, {});
  drag(center(dividers()[0]), center(dividers()[0]) + glm::vec2{60, 0});
  ASSERT_GT(ratios()[0], 1.0F);
  click(10.0F, center(dividers()[0]));
  click(10.1F, center(dividers()[0]));
  EXPECT_EQ(ratios(), (std::vector<float>{1, 3}));
}

TEST_F(SplitPaneClickTest, AMoveIsNoClickButAWobbleIs) {
  make({.ratios = {1, 1}, .divider = 6}, {406, 100}, 2);
  const glm::vec2 where = center(dividers()[0]);
  at(1.0F, {.position = where});
  at(1.1F, {.position = where, .primaryDown = true});
  at(1.2F, {.position = where + glm::vec2{2, 0}, .primaryDown = true});
  at(1.25F, {.position = where + glm::vec2{2, 0}});
  EXPECT_EQ(ratios(), (std::vector<float>{1, 1}));  // within a click's wobble
  at(1.3F, {.position = where, .primaryDown = true});
  at(1.35F, {.position = where + glm::vec2{40, 0}, .primaryDown = true});
  at(1.4F, {.position = where + glm::vec2{40, 0}});
  EXPECT_GT(ratios()[0], ratios()[1]);  // the second press was a drag: it stays
}

}  // namespace
