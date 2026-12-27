// SPDX-License-Identifier: MPL-2.0
// Tabs, number field and progress bar.
#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

#include "plum/ecs/animation.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "mixed_number.hpp"
#include "ui_fixture.hpp"

namespace {

using plum::InputEvent;
using plum::Key;
using plum::KeyAction;
using plum::KeyEvent;
using plum::LayoutContainer;
using plum::LayoutItem;
using plum::LayoutRect;
using plum::SizeRule;
using plum::Transform2D;

class MoreWidgetsTest : public plum::testing_support::UiFixture {
 protected:
  flecs::entity window() {
    return world.entity().child_of(root)
        .set<Transform2D>({.position = {50, 50}})
        .set<LayoutContainer>({.direction = LayoutDirection::Column, .align = plum::LayoutAlign::Stretch})
        .set<LayoutItem>({SizeRule::fixed(300), SizeRule::fit()});
  }

  using LayoutDirection = plum::LayoutDirection;
};

// --- Tabs ---

class TabsTest : public MoreWidgetsTest {
 protected:
  void SetUp() override {
    MoreWidgetsTest::SetUp();
    tabs = world.entity().child_of(window()).set<plum::Tabs>({.labels = {"General", "Audio", "Video"}});
    for (int i = 0; i < 3; ++i) {
      pages.push_back(world.entity().child_of(tabs).set<LayoutItem>({SizeRule::fixed(100), SizeRule::fixed(static_cast<float>(40 + (10 * i)))}));
    }
    tabs.observe<plum::SelectionChanged>([this](plum::SelectionChanged& c) { changes.push_back(c.index); });
    frame();
    frame();
  }
  flecs::entity tab(int index) {
    flecs::entity found;
    tabs.children([&](flecs::entity bar) {
      if (bar.has<plum::TabBar>()) {
        bar.children([&](flecs::entity t) {
          if (t.has<plum::Tab>() && t.get<plum::Tab>().index == index) {
            found = t;
          }
        });
      }
    });
    return found;
  }

  flecs::entity tabs;
  std::vector<flecs::entity> pages;
  std::vector<int> changes;
};

TEST_F(TabsTest, TheBarComesFirstAndOnlyTheSelectedPageShows) {
  flecs::entity first;
  tabs.children([&](flecs::entity c) {
    if (!first.is_valid() && c.has<Transform2D>()) {
      first = c;
    }
  });
  EXPECT_TRUE(first.has<plum::TabBar>());
  EXPECT_FALSE(pages[0].has<plum::Hidden>());
  EXPECT_TRUE(pages[1].has<plum::Hidden>());
  EXPECT_TRUE(pages[2].has<plum::Hidden>());
  ASSERT_TRUE(tab(2).is_valid());
  // The page sits below the bar.
  EXPECT_GT(pages[0].get<Transform2D>().position.y, 0.0F);
}

TEST_F(TabsTest, AClickSelectsATabAndItsPageShowsInTheNextLayout) {
  click(center(tab(2)));
  EXPECT_EQ(tabs.get<plum::Tabs>().selected, 2);
  EXPECT_EQ(changes, std::vector<int>{2});
  EXPECT_TRUE(pages[0].has<plum::Hidden>());
  EXPECT_FALSE(pages[2].has<plum::Hidden>());
  frame();
  EXPECT_EQ(pages[2].get<LayoutRect>().size.y, 60.0F);
}

TEST_F(TabsTest, ANewlyShownPageIsLaidOutInTheFrameOfTheClick) {
  // Page 2 has never been shown: a child inside it has no layout yet.
  const flecs::entity inside = world.entity().child_of(pages[2]).set<LayoutItem>({SizeRule::fixed(20), SizeRule::fixed(10)});
  pages[2].set<LayoutContainer>({.padding = {7, 5, 0, 0}});
  frame();
  frame({.position = center(tab(2)), .primaryDown = true});
  frame({.position = center(tab(2))});  // the release selects the tab
  ASSERT_EQ(tabs.get<plum::Tabs>().selected, 2);
  // What this frame draws is already the final layout, not the never-laid-out page.
  ASSERT_TRUE(inside.has<LayoutRect>());
  const glm::mat3 drawn = inside.get<plum::WorldTransform2D>().matrix;
  const glm::vec2 pageAt{pages[2].get<plum::WorldTransform2D>().matrix[2]};
  EXPECT_EQ(glm::vec2(drawn[2]), pageAt + glm::vec2(7, 5));
  frame();
  EXPECT_EQ(inside.get<plum::WorldTransform2D>().matrix, drawn);  // nothing moves a frame later
}

TEST_F(TabsTest, ArrowKeysSelectAndMoveFocusAlongTheBar) {
  ui.focus().focus(tab(0));
  press(Key::Right);
  EXPECT_EQ(tabs.get<plum::Tabs>().selected, 1);
  frame();
  EXPECT_EQ(ui.focus().focused(), tab(1));
  press(Key::End);
  frame();
  EXPECT_EQ(tabs.get<plum::Tabs>().selected, 2);
  EXPECT_EQ(ui.focus().focused(), tab(2));
  press(Key::Right);  // stays at the end
  EXPECT_EQ(tabs.get<plum::Tabs>().selected, 2);
  EXPECT_EQ(changes, (std::vector<int>{1, 2}));
}

TEST_F(MoreWidgetsTest, VerticalTabsStackTheirBarLeftOfThePages) {
  const flecs::entity tabs = world.entity().child_of(window()).set<plum::Tabs>(
      {.labels = {"General", "Keyboard shortcuts"}, .vertical = true});
  const flecs::entity page = world.entity().child_of(tabs).set<LayoutItem>({SizeRule::fixed(100), SizeRule::fixed(40)});
  world.entity().child_of(tabs).set<LayoutItem>({SizeRule::fixed(100), SizeRule::fixed(40)});
  frame();
  frame();
  flecs::entity bar;
  tabs.children([&](flecs::entity c) { bar = c.has<plum::TabBar>() ? c : bar; });
  std::vector<flecs::entity> tabEntities;
  bar.children([&](flecs::entity c) {
    if (c.has<plum::Tab>()) {
      tabEntities.push_back(c);
    }
  });
  ASSERT_EQ(tabEntities.size(), 2U);
  // One above the other, equally wide; the page to the right of the bar, at the top.
  EXPECT_GT(tabEntities[1].get<Transform2D>().position.y, tabEntities[0].get<Transform2D>().position.y);
  EXPECT_EQ(tabEntities[0].get<Transform2D>().position.x, tabEntities[1].get<Transform2D>().position.x);
  EXPECT_EQ(tabEntities[0].get<LayoutRect>().size.x, tabEntities[1].get<LayoutRect>().size.x);
  EXPECT_GE(page.get<Transform2D>().position.x, bar.get<LayoutRect>().size.x);
  EXPECT_EQ(page.get<Transform2D>().position.y, bar.get<Transform2D>().position.y);
  // Down moves along the bar.
  ui.focus().focus(tabEntities[0]);
  press(Key::Down);
  frame();
  EXPECT_EQ(tabs.get<plum::Tabs>().selected, 1);
  EXPECT_EQ(ui.focus().focused(), tabEntities[1]);
  press(Key::Up);
  EXPECT_EQ(tabs.get<plum::Tabs>().selected, 0);
}

// Tabs made by the test itself: closable / reorderable ones.
class EditableTabsTest : public MoreWidgetsTest {
 protected:
  void make(plum::Tabs config) {
    tabs = world.entity().child_of(window()).set<plum::Tabs>(std::move(config));
    for (int i = 0; i < 3; ++i) {
      pages.push_back(world.entity().child_of(tabs).set<LayoutItem>({SizeRule::fixed(100), SizeRule::fixed(static_cast<float>(40 + (10 * i)))}));
    }
    tabs.observe<plum::TabCloseRequested>([this](plum::TabCloseRequested& r) { closeRequests.push_back(r.index); });
    tabs.observe<plum::TabMoved>([this](plum::TabMoved& m) { moves.emplace_back(m.from, m.to); });
    frame();
    frame();
  }
  std::vector<flecs::entity> tabEntities() {
    std::vector<flecs::entity> found;
    tabs.children([&](flecs::entity bar) {
      if (bar.has<plum::TabBar>()) {
        bar.children([&](flecs::entity t) {
          if (t.has<plum::Tab>()) {
            found.push_back(t);
          }
        });
      }
    });
    return found;
  }
  flecs::entity closeButton(flecs::entity tab) {
    flecs::entity found;
    tab.children([&](flecs::entity c) { found = c.has<plum::TabClose>() ? c : found; });
    return found;
  }

  flecs::entity tabs;
  std::vector<flecs::entity> pages;
  std::vector<int> closeRequests;
  std::vector<std::pair<int, int>> moves;
};

TEST_F(EditableTabsTest, CloseButtonsAskAndCloseTabClosesWithItsPage) {
  make({.labels = {"A", "B", "C"}, .selected = 1, .closable = true});
  ASSERT_EQ(tabEntities().size(), 3U);
  ASSERT_TRUE(closeButton(tabEntities()[2]).is_valid());
  click(center(closeButton(tabEntities()[2])));
  EXPECT_EQ(closeRequests, std::vector<int>{2});
  EXPECT_EQ(tabs.get<plum::Tabs>().selected, 1);  // the click did not select tab 2
  EXPECT_EQ(tabs.get<plum::Tabs>().labels.size(), 3U);  // nothing closes by itself
  plum::closeTab(tabs, 2);
  frame();
  EXPECT_EQ(tabs.get<plum::Tabs>().labels, (std::vector<std::string>{"A", "B"}));
  EXPECT_FALSE(pages[2].is_alive());
  EXPECT_EQ(tabEntities().size(), 2U);
  EXPECT_EQ(tabs.get<plum::Tabs>().selected, 1);
  // Closing the selected last tab selects the one before it.
  plum::closeTab(tabs, 1);
  EXPECT_EQ(tabs.get<plum::Tabs>().selected, 0);
  EXPECT_FALSE(pages[0].has<plum::Hidden>());
}

TEST_F(EditableTabsTest, AMiddleClickAsksToCloseATab) {
  make({.labels = {"A", "B", "C"}, .closable = true});
  // Turned: what is under the pointer counts, not an upright box around it.
  tabs.parent().set<Transform2D>({.position = {200, 50}, .rotation = 0.6F});
  frame();
  const glm::vec2 b = center(tabEntities()[1]);
  const glm::vec2 c = center(tabEntities()[2]);
  const auto middle = [this](glm::vec2 down, glm::vec2 up) {
    frame({.position = down, .middleDown = true, .middleEvents = {{.down = true, .position = down}}});
    frame({.position = up, .middleEvents = {{.down = false, .position = up}}});
  };
  middle(b, b);
  EXPECT_EQ(closeRequests, std::vector<int>{1});
  EXPECT_EQ(tabs.get<plum::Tabs>().selected, 0) << "it selects nothing";
  EXPECT_FALSE(ui.focus().focused().is_valid());
  middle(b, c);  // moved to another tab before letting go
  EXPECT_EQ(closeRequests.size(), 1U);
  // On the x, and shorter than a frame.
  const glm::vec2 x = center(closeButton(tabEntities()[2]));
  frame({.position = x, .middleEvents = {{.down = true, .position = x}, {.down = false, .position = x}}});
  EXPECT_EQ(closeRequests, (std::vector<int>{1, 2}));
}

TEST_F(EditableTabsTest, TheRebuiltBarIsLaidOutInTheFrameOfTheClose) {
  make({.labels = {"A", "B", "C"}, .closable = true});
  tabs.observe<plum::TabCloseRequested>([](flecs::entity self, plum::TabCloseRequested& request) {
    plum::closeTab(self, request.index);
  });
  const glm::vec2 at = center(closeButton(tabEntities()[0]));
  frame({.position = at, .primaryDown = true});
  frame({.position = at});  // the release closes tab A; the bar is rebuilt with B and C
  const std::vector<flecs::entity> now = tabEntities();
  ASSERT_EQ(now.size(), 2U);
  // What this frame draws is the final layout: the new tabs side by side, not at the origin.
  std::vector<glm::mat3> drawn;
  for (const flecs::entity tab : now) {
    ASSERT_TRUE(tab.has<LayoutRect>());
    drawn.push_back(tab.get<plum::WorldTransform2D>().matrix);
  }
  EXPECT_NE(drawn[0][2], drawn[1][2]);
  frame();
  for (std::size_t i = 0; i < now.size(); ++i) {
    EXPECT_EQ(now[i].get<plum::WorldTransform2D>().matrix, drawn[i]) << "tab " << i << " moved a frame later";
  }
}

TEST_F(EditableTabsTest, ClosingMovesTheSelectionAndFocusSensibly) {
  make({.labels = {"A", "B", "C"}, .selected = 2, .closable = true});
  plum::closeTab(tabs, 0);  // before the selected one: it keeps its page
  EXPECT_EQ(tabs.get<plum::Tabs>().selected, 1);
  EXPECT_FALSE(pages[2].has<plum::Hidden>());
  frame();
  ASSERT_EQ(tabEntities().size(), 2U);
  // Delete on the focused, selected tab asks; closing it selects and focuses the one left.
  ui.focus().focus(tabEntities()[1]);
  press(Key::Delete);
  EXPECT_EQ(closeRequests, std::vector<int>{1});
  plum::closeTab(tabs, 1);
  frame();
  frame();
  EXPECT_EQ(tabs.get<plum::Tabs>().selected, 0);
  ASSERT_EQ(tabEntities().size(), 1U);
  EXPECT_FALSE(pages[1].has<plum::Hidden>());
  EXPECT_EQ(ui.focus().focused(), tabEntities()[0]);
}

TEST_F(EditableTabsTest, DraggingATabReordersLabelsPagesAndSelection) {
  make({.labels = {"A", "B", "C"}, .selected = 0, .reorderable = true});
  std::vector<flecs::entity> before = tabEntities();
  const glm::vec2 from = center(before[0]);
  const glm::vec2 to = center(before[2]) + glm::vec2{before[2].get<LayoutRect>().size.x * 0.4F, 0.0F};
  frame({.position = from, .primaryDown = true});
  frame({.position = (from + to) * 0.5F, .primaryDown = true});
  frame({.position = to + glm::vec2{0, 30}, .primaryDown = true});  // the drag stays on the bar's axis
  EXPECT_EQ(before[0].get<Transform2D>().position.y, before[1].get<Transform2D>().position.y);
  frame({.position = to});
  frame();
  EXPECT_EQ(tabs.get<plum::Tabs>().labels, (std::vector<std::string>{"B", "C", "A"}));
  EXPECT_EQ(tabs.get<plum::Tabs>().selected, 2);  // still A's page
  EXPECT_EQ(moves, (std::vector<std::pair<int, int>>{{0, 2}}));
  std::vector<flecs::entity> order;
  tabs.children([&](flecs::entity c) {
    if (c.has<LayoutItem>() && !c.has<plum::TabBar>()) {
      order.push_back(c);
    }
  });
  EXPECT_EQ(order, (std::vector<flecs::entity>{pages[1], pages[2], pages[0]}));
  EXPECT_FALSE(pages[0].has<plum::Hidden>());
  // The tabs were renumbered: a click on the first one now selects B.
  click(center(tabEntities()[0]));
  EXPECT_EQ(tabs.get<plum::Tabs>().selected, 0);
  EXPECT_TRUE(pages[0].has<plum::Hidden>());
  EXPECT_FALSE(pages[1].has<plum::Hidden>());
}

TEST_F(EditableTabsTest, CtrlShiftArrowsMoveTheFocusedTab) {
  make({.labels = {"A", "B", "C"}, .selected = 0, .reorderable = true, .keys = {"a", "b", "c"}});
  const flecs::entity moved = tabEntities()[0];
  ui.focus().focus(moved);
  constexpr plum::KeyModifiers kMove{.shift = true, .control = true};
  const auto labels = [this] { return tabs.get<plum::Tabs>().labels; };
  press(Key::Left, kMove);  // already first
  EXPECT_TRUE(moves.empty());
  press(Key::Down, kMove);  // not along this bar
  EXPECT_TRUE(moves.empty());
  press(Key::Right, kMove);
  EXPECT_EQ(labels(), (std::vector<std::string>{"B", "A", "C"}));
  EXPECT_EQ(tabs.get<plum::Tabs>().keys, (std::vector<std::string>{"b", "a", "c"}));
  EXPECT_EQ(tabs.get<plum::Tabs>().selected, 1);
  EXPECT_FALSE(pages[0].has<plum::Hidden>()) << "still A's page";
  frame();
  EXPECT_EQ(ui.focus().focused(), moved);
  EXPECT_LT(tabEntities()[0].get<Transform2D>().position.x, moved.get<Transform2D>().position.x);
  // Two presses in one frame move two places; one more at the end does nothing.
  const KeyEvent left{.key = Key::Left, .action = KeyAction::Press, .modifiers = kMove};
  const KeyEvent right{.key = Key::Right, .action = KeyAction::Press, .modifiers = kMove};
  frame({}, {right, right});
  EXPECT_EQ(labels(), (std::vector<std::string>{"B", "C", "A"}));
  frame({}, {left, left});
  EXPECT_EQ(labels(), (std::vector<std::string>{"A", "B", "C"}));
  EXPECT_EQ(moves, (std::vector<std::pair<int, int>>{{0, 1}, {1, 2}, {2, 1}, {1, 0}}));
}

TEST_F(EditableTabsTest, CtrlShiftUpAndDownMoveATabOfAVerticalBar) {
  make({.labels = {"A", "B", "C"}, .selected = 1, .vertical = true, .reorderable = true});
  ui.focus().focus(tabEntities()[1]);
  press(Key::Up, {.shift = true, .control = true});
  EXPECT_EQ(tabs.get<plum::Tabs>().labels, (std::vector<std::string>{"B", "A", "C"}));
  press(Key::Down, {.shift = true, .control = true});
  EXPECT_EQ(tabs.get<plum::Tabs>().labels, (std::vector<std::string>{"A", "B", "C"}));
}

TEST_F(EditableTabsTest, TabsThatCannotBeReorderedStayWhereTheyAre) {
  make({.labels = {"A", "B", "C"}});
  ui.focus().focus(tabEntities()[0]);
  press(Key::Right, {.shift = true, .control = true});
  EXPECT_EQ(tabs.get<plum::Tabs>().labels, (std::vector<std::string>{"A", "B", "C"}));
  EXPECT_TRUE(moves.empty());
  const glm::vec2 at = center(tabEntities()[1]);
  frame({.position = at, .middleEvents = {{.down = true, .position = at}, {.down = false, .position = at}}});
  EXPECT_TRUE(closeRequests.empty()) << "not closable either";
}

TEST_F(EditableTabsTest, ADraggedTabStaysInsideItsBar) {
  make({.labels = {"A", "B", "C"}, .reorderable = true});
  const flecs::entity tab = tabEntities()[1];
  const flecs::entity bar = tab.parent();
  const float barWidth = bar.get<LayoutRect>().size.x;
  const float width = tab.get<LayoutRect>().size.x;
  const glm::vec2 from = center(tab);
  frame({.position = from, .primaryDown = true});
  frame({.position = from + glm::vec2{500, 0}, .primaryDown = true});  // far past the right end
  EXPECT_NEAR(tab.get<Transform2D>().position.x, barWidth - width, 0.01F);
  frame({.position = from - glm::vec2{500, 0}, .primaryDown = true});  // far past the left end
  EXPECT_NEAR(tab.get<Transform2D>().position.x, 0.0F, 0.01F);
  frame({.position = from - glm::vec2{500, 0}});
  frame();
}

TEST_F(TabsTest, UpAndDownAreNotTakenByAHorizontalBar) {
  ui.focus().focus(tab(0));
  press(Key::Down);
  frame();
  EXPECT_EQ(tabs.get<plum::Tabs>().selected, 0);
  EXPECT_EQ(ui.focus().focused(), tab(0));
}

TEST_F(TabsTest, SeveralArrowKeysInOneFrameEachMoveOneTab) {
  // Focus follows the selection only in the next frame, so the second key still comes from
  // the first tab (slow frames in a browser: the CI test's six Downs moved two tabs).
  ui.focus().focus(tab(0));
  const KeyEvent right{.key = Key::Right, .action = KeyAction::Press};
  frame({}, {right, right});
  EXPECT_EQ(tabs.get<plum::Tabs>().selected, 2);
  EXPECT_EQ(changes, (std::vector<int>{1, 2}));
  frame();
  EXPECT_EQ(ui.focus().focused(), tab(2));
}

TEST_F(TabsTest, OnlyTheSelectedTabIsATabStop) {
  EXPECT_FALSE(tab(0).has<plum::OutOfTabOrder>());
  EXPECT_TRUE(tab(1).has<plum::OutOfTabOrder>());
  EXPECT_TRUE(tab(2).has<plum::OutOfTabOrder>());
  press(Key::Tab);
  EXPECT_EQ(ui.focus().focused(), tab(0));
  press(Key::Tab);
  EXPECT_NE(ui.focus().focused(), tab(1));  // the other tabs are passed over
  tabs.ensure<plum::Tabs>().selected = 2;
  frame();
  EXPECT_TRUE(tab(0).has<plum::OutOfTabOrder>());
  EXPECT_FALSE(tab(2).has<plum::OutOfTabOrder>());
}

TEST_F(TabsTest, SelectionAndLabelsFollowChangesFromCode) {
  tabs.ensure<plum::Tabs>().selected = 1;
  frame();
  EXPECT_FALSE(pages[1].has<plum::Hidden>());
  EXPECT_TRUE(pages[0].has<plum::Hidden>());
  tabs.ensure<plum::Tabs>().labels.push_back("Network");
  frame();
  EXPECT_TRUE(tab(3).is_valid());
}

// --- Number field ---

class NumberFieldTest : public MoreWidgetsTest {
 protected:
  void SetUp() override {
    MoreWidgetsTest::SetUp();
    number = world.entity().child_of(window()).set<plum::NumberField>({.value = 5, .min = 0, .max = 10, .step = 2});
    number.observe<plum::ValueChanged>([this](plum::ValueChanged& v) { values.push_back(static_cast<float>(v.value)); });
    frame();
    frame();
  }
  const plum::NumberField& options() { return number.get<plum::NumberField>(); }
  const plum::NumberFieldState& state() { return number.get<plum::NumberFieldState>(); }
  std::string text() { return state().field.get<plum::TextField>().text; }

  flecs::entity number;
  std::vector<float> values;
};

TEST_F(NumberFieldTest, StartsSnappedAndShowsItsValue) {
  EXPECT_EQ(options().value, 6.0F);  // 5 snapped to steps of 2 from 0 (round half away from zero)
  EXPECT_EQ(text(), "6");
}

TEST_F(NumberFieldTest, ButtonsAndKeysStepWithinTheLimits) {
  click(center(state().plus));
  EXPECT_EQ(options().value, 8.0F);
  click(center(state().plus));
  click(center(state().plus));  // clamped at 10
  EXPECT_EQ(options().value, 10.0F);
  EXPECT_EQ(text(), "10");
  ui.focus().focus(state().field);
  press(Key::Down);
  EXPECT_EQ(options().value, 8.0F);
  for (int i = 0; i < 6; ++i) {
    press(Key::Down);  // clamped at 0
  }
  EXPECT_EQ(options().value, 0.0F);
  EXPECT_EQ(values, (std::vector<float>{8, 10, 8, 6, 4, 2, 0}));
}

TEST_F(NumberFieldTest, TypedTextAppliesOnEnterAndInvalidTextGoesBack) {
  click(center(state().field));
  ASSERT_EQ(ui.focus().focused(), state().field);
  press(Key::End);
  press(Key::Backspace);
  type(U"3");
  press(Key::Enter);
  EXPECT_EQ(options().value, 4.0F);  // 3 snaps to 4
  EXPECT_EQ(text(), "4");
  press(Key::Backspace);
  type(U"-");
  press(Key::Enter);  // "-" is not a number
  EXPECT_EQ(options().value, 4.0F);
  EXPECT_EQ(text(), "4");
}

TEST_F(NumberFieldTest, DecimalsAndChangesFromCode) {
  const flecs::entity other = world.entity().child_of(window()).set<plum::NumberField>(
      {.value = 0.25F, .step = 0.05F, .decimals = 2});
  frame();
  frame();
  const plum::NumberFieldState& n = other.get<plum::NumberFieldState>();
  EXPECT_EQ(n.field.get<plum::TextField>().text, "0.25");
  other.ensure<plum::NumberField>().value = 1.5F;
  frame();
  EXPECT_EQ(n.field.get<plum::TextField>().text, "1.50");
}

TEST_F(NumberFieldTest, KeepsLargeWholeNumbersAndExactDecimals) {
  const auto typed = [this](const plum::NumberField& options, const std::u32string& entered) {
    const flecs::entity other = world.entity().child_of(window()).set<plum::NumberField>(options);
    frame();
    frame();
    const flecs::entity field = other.get<plum::NumberFieldState>().field;
    ui.focus().focus(field);
    field.ensure<plum::TextField>().text.clear();
    field.modified<plum::TextField>();
    type(entered);
    press(Key::Enter);
    return std::pair{other.get<plum::NumberField>().value, field.get<plum::TextField>().text};
  };
  EXPECT_EQ(typed({}, U"123456789"), (std::pair{123456789.0, std::string{"123456789"}}));
  EXPECT_EQ(typed({.step = 0, .decimals = 2}, U"1234567.89"), (std::pair{1234567.89, std::string{"1234567.89"}}));
  EXPECT_EQ(typed({.step = 0.1, .decimals = 1}, U"0.3"), (std::pair{0.3, std::string{"0.3"}}));
  // As long as a number gets.
  EXPECT_EQ(typed({.step = 0, .decimals = 30}, std::u32string(300, U'9')).first, std::stod(std::string(300, '9')));
}

TEST_F(NumberFieldTest, DraggingSidewaysChangesTheValueUnlessTheTextIsEdited) {
  number.ensure<plum::NumberField>().scrub = true;
  number.modified<plum::NumberField>();
  number.parent().set<Transform2D>({.position = {200, 200}, .rotation = 0.6F, .scale = {1.5F, 1.5F}});
  const flecs::entity field = state().field;
  field.set<LayoutItem>({SizeRule::fixed(72), SizeRule::fixed(24)});  // no font here gives it a height
  frame();
  // A point of the text field, in its own coordinates from its middle.
  const auto at = [field](float x, float y = 0.0F) {
    return glm::vec2{field.get<plum::WorldTransform2D>().matrix *
                     glm::vec3{(field.get<LayoutRect>().size * 0.5F) + glm::vec2{x, y}, 1.0F}};
  };
  const auto hold = [&](glm::vec2 p, plum::KeyModifiers modifiers = {}) {
    frame({.position = p, .primaryDown = true, .modifiers = modifiers});
  };
  hold(at(0));
  hold(at(2, 12));  // hardly sideways
  EXPECT_TRUE(values.empty());
  hold(at(5));   // the drag starts at 4
  hold(at(13));  // two steps of 2 (4 px each)
  EXPECT_EQ(options().value, 10.0F);
  hold(at(60));
  hold(at(56));  // turning back acts at once
  EXPECT_EQ(options().value, 8.0F);
  EXPECT_EQ(text(), "8");
  frame({.position = at(56)});
  EXPECT_EQ(options().value, 8.0F);
  EXPECT_FALSE(ui.focus().focused().is_valid());
  EXPECT_EQ(values, (std::vector<float>{10, 8}));

  // Again, slower with Alt; Escape brings back what it was, whatever follows until the release.
  hold(at(0));
  hold(at(-5));
  hold(at(-13), {.alt = true});  // a fifth of a step
  EXPECT_EQ(options().value, 8.0F);
  hold(at(-32));
  EXPECT_LT(options().value, 6.0F);
  frame({.position = at(-32), .primaryDown = true}, {KeyEvent{.key = Key::Escape, .action = KeyAction::Press}});
  EXPECT_EQ(options().value, 8.0F);
  hold(at(-60));
  frame({.position = at(-60)});
  EXPECT_EQ(options().value, 8.0F);

  // A click edits; a drag then selects text and changes nothing.
  click(at(0));
  ASSERT_EQ(ui.focus().focused(), field);
  hold(at(-30));
  hold(at(35));
  EXPECT_EQ(options().value, 8.0F);
  frame({.position = at(35)});
  EXPECT_EQ(ui.focus().focused(), field);
}

TEST_F(NumberFieldTest, AMixedNumberShowsADashAndTakesWhateverIsEntered) {
  using plum::detail::MixedNumber;
  const flecs::entity field = state().field;
  number.add<MixedNumber>();
  frame();
  EXPECT_EQ(text(), "");
  EXPECT_EQ(field.get<plum::TextField>().placeholder, "\u2013");
  // Looked at, not changed.
  ui.focus().focus(field);
  press(Key::Enter);
  EXPECT_TRUE(values.empty());
  EXPECT_TRUE(number.has<MixedNumber>());
  // The value it stood for is a change too.
  type(U"6");
  press(Key::Enter);
  EXPECT_EQ(values, std::vector<float>{6});
  EXPECT_FALSE(number.has<MixedNumber>());
  EXPECT_EQ(text(), "6");
  EXPECT_EQ(field.get<plum::TextField>().placeholder, "");
  // Keys step from there.
  number.add<MixedNumber>();
  press(Key::Up);
  EXPECT_EQ(options().value, 8.0F);
}

TEST_F(NumberFieldTest, ADragSelectsTextWithoutScrub) {
  const glm::vec2 middle = center(state().field);
  frame({.position = middle - glm::vec2{30, 0}, .primaryDown = true});
  frame({.position = middle, .primaryDown = true});
  frame({.position = middle + glm::vec2{35, 0}, .primaryDown = true});
  frame({.position = middle + glm::vec2{35, 0}});
  EXPECT_TRUE(values.empty());
  EXPECT_EQ(ui.focus().focused(), state().field);
}

// --- Progress bar ---

TEST_F(MoreWidgetsTest, AProgressBarFillsToItsValue) {
  const flecs::entity bar = world.entity().child_of(window()).set<plum::ProgressBar>({.value = 0.25F});
  frame();
  frame();
  EXPECT_EQ(bar.get<LayoutRect>().size, glm::vec2(300, 6));  // grows across, 6 high
  const plum::ProgressBarState& p = bar.get<plum::ProgressBarState>();
  EXPECT_EQ(p.fill.get<plum::BoxVisual>().size, glm::vec2(75, 6));
  bar.ensure<plum::ProgressBar>().value = 2.0F;  // clamped
  frame();
  EXPECT_EQ(p.fill.get<plum::BoxVisual>().size.x, 300.0F);
  bar.ensure<plum::ProgressBar>().value = 0.0F;
  frame();
  EXPECT_TRUE(p.fill.has<plum::Hidden>());
}

TEST_F(MoreWidgetsTest, AnIndeterminateBarSweepsInsideItsTrack) {
  const flecs::entity bar = world.entity().child_of(window()).set<plum::ProgressBar>({.indeterminate = true});
  frame({}, {}, 0.0F);
  std::vector<float> starts;
  for (float t = 0.1F; t < 1.4F; t += 0.2F) {
    frame({}, {}, t);
    const flecs::entity fill = bar.get<plum::ProgressBarState>().fill;
    if (fill.has<plum::Hidden>()) {
      continue;
    }
    const float x = fill.get<Transform2D>().position.x;
    const float w = fill.get<plum::BoxVisual>().size.x;
    EXPECT_GE(x, 0.0F);
    EXPECT_LE(x + w, 300.0F + 1e-3F);
    starts.push_back(x);
  }
  ASSERT_GE(starts.size(), 3U);
  EXPECT_LT(starts.front(), starts.back());  // it moves to the right
}

// A Tabs shrunk to nothing has no place to drop on: a tab let go over it is torn off, not
// moved into it.
TEST_F(MoreWidgetsTest, ATabIsNotDroppedOnABarAtScaleZero) {
  const flecs::entity from = world.entity().child_of(window()).set<plum::Tabs>(
      {.labels = {"One", "Two"}, .detachable = true, .group = "docs"});
  const flecs::entity shrunk = window();
  shrunk.ensure<plum::Transform2D>() = {.position = {500, 400}, .scale = {0, 0}};
  world.entity().child_of(shrunk).set<plum::Tabs>({.labels = {"Other"}, .detachable = true, .group = "docs"});
  int moves = 0;
  int detaches = 0;
  from.observe<plum::TabMoveRequested>([&](plum::TabMoveRequested&) { ++moves; });
  from.observe<plum::TabDetachRequested>([&](plum::TabDetachRequested&) { ++detaches; });
  frame();
  frame();
  flecs::entity tab;
  from.children([&](flecs::entity bar) {
    if (bar.has<plum::TabBar>()) {
      bar.children([&](flecs::entity c) { tab = c.has<plum::Tab>() && !tab.is_valid() ? c : tab; });
    }
  });
  ASSERT_TRUE(tab.is_valid());
  const glm::vec2 at = center(tab);
  frame({.position = at});
  frame({.position = at, .primaryDown = true});
  for (int i = 1; i <= 4; ++i) {
    frame({.position = glm::mix(at, glm::vec2{500, 400}, static_cast<float>(i) / 4.0F), .primaryDown = true});
  }
  frame({.position = {500, 400}, .primaryDown = true});
  frame({.position = {500, 400}});
  frame({.position = {500, 400}});
  EXPECT_EQ(moves, 0);
  EXPECT_EQ(detaches, 1);
}

}  // namespace
