// Tabs, number field and progress bar.
#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

#include "engine/ecs/animation.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/text_field.hpp"
#include "engine/ecs/ui.hpp"
#include "engine/ecs/widgets.hpp"
#include "mocks.hpp"

namespace {

using engine::InputEvent;
using engine::Key;
using engine::KeyAction;
using engine::KeyEvent;
using engine::LayoutContainer;
using engine::LayoutItem;
using engine::LayoutRect;
using engine::SizeRule;
using engine::Transform2D;
using ::testing::NiceMock;
using ::testing::Return;

class MoreWidgetsTest : public ::testing::Test {
 protected:
  void SetUp() override { ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600})); }

  void frame(engine::PointerState p = {}, std::vector<InputEvent> events = {}, float seconds = 0.0F) {
    p.inside = true;
    ui.update(root, {.pointer = p, .events = events, .seconds = seconds}, renderer);
  }
  void click(glm::vec2 at) {
    frame({.position = at, .primaryDown = true});
    frame({.position = at});
  }
  void press(Key key) { frame({}, {KeyEvent{.key = key, .action = KeyAction::Press}}); }
  void type(const std::u32string& text) {
    std::vector<InputEvent> events;
    for (const char32_t c : text) {
      events.emplace_back(engine::TextEvent{c});
    }
    frame({}, events);
  }
  static glm::vec2 center(flecs::entity e) {
    return glm::vec2{e.get<engine::WorldTransform2D>().matrix * glm::vec3{e.get<LayoutRect>().size * 0.5F, 1.0F}};
  }
  flecs::entity window() {
    return world.entity().child_of(root)
        .set<Transform2D>({.position = {50, 50}})
        .set<LayoutContainer>({.direction = LayoutDirection::Column, .align = engine::LayoutAlign::Stretch})
        .set<LayoutItem>({SizeRule::fixed(300), SizeRule::fit()});
  }

  using LayoutDirection = engine::LayoutDirection;
  flecs::world world;
  engine::UiSystem ui{world};
  NiceMock<engine::testing_support::MockRenderer> renderer;
  flecs::entity root = world.entity().set<Transform2D>({});
};

// --- Tabs ---

class TabsTest : public MoreWidgetsTest {
 protected:
  void SetUp() override {
    MoreWidgetsTest::SetUp();
    tabs = world.entity().child_of(window()).set<engine::Tabs>({.labels = {"General", "Audio", "Video"}});
    for (int i = 0; i < 3; ++i) {
      pages.push_back(world.entity().child_of(tabs).set<LayoutItem>({SizeRule::fixed(100), SizeRule::fixed(40 + (10 * i))}));
    }
    tabs.observe<engine::SelectionChanged>([this](engine::SelectionChanged& c) { changes.push_back(c.index); });
    frame();
    frame();
  }
  flecs::entity tab(int index) {
    flecs::entity found;
    tabs.children([&](flecs::entity bar) {
      if (bar.has<engine::TabBar>()) {
        bar.children([&](flecs::entity t) {
          if (t.has<engine::Tab>() && t.get<engine::Tab>().index == index) {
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
  EXPECT_TRUE(first.has<engine::TabBar>());
  EXPECT_FALSE(pages[0].has<engine::Hidden>());
  EXPECT_TRUE(pages[1].has<engine::Hidden>());
  EXPECT_TRUE(pages[2].has<engine::Hidden>());
  ASSERT_TRUE(tab(2).is_valid());
  // The page sits below the bar.
  EXPECT_GT(pages[0].get<Transform2D>().position.y, 0.0F);
}

TEST_F(TabsTest, AClickSelectsATabAndItsPageShowsInTheNextLayout) {
  click(center(tab(2)));
  EXPECT_EQ(tabs.get<engine::Tabs>().selected, 2);
  EXPECT_EQ(changes, std::vector<int>{2});
  EXPECT_TRUE(pages[0].has<engine::Hidden>());
  EXPECT_FALSE(pages[2].has<engine::Hidden>());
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
  ASSERT_EQ(tabs.get<engine::Tabs>().selected, 2);
  // What this frame draws is already the final layout, not the never-laid-out page.
  ASSERT_TRUE(inside.has<LayoutRect>());
  const glm::mat3 drawn = inside.get<engine::WorldTransform2D>().matrix;
  const glm::vec2 pageAt{pages[2].get<engine::WorldTransform2D>().matrix[2]};
  EXPECT_EQ(glm::vec2(drawn[2]), pageAt + glm::vec2(7, 5));
  frame();
  EXPECT_EQ(inside.get<engine::WorldTransform2D>().matrix, drawn);  // nothing moves a frame later
}

TEST_F(TabsTest, ArrowKeysSelectAndMoveFocusAlongTheBar) {
  ui.focus().focus(tab(0));
  press(Key::Right);
  EXPECT_EQ(tabs.get<engine::Tabs>().selected, 1);
  frame();
  EXPECT_EQ(ui.focus().focused(), tab(1));
  press(Key::End);
  frame();
  EXPECT_EQ(tabs.get<engine::Tabs>().selected, 2);
  EXPECT_EQ(ui.focus().focused(), tab(2));
  press(Key::Right);  // stays at the end
  EXPECT_EQ(tabs.get<engine::Tabs>().selected, 2);
  EXPECT_EQ(changes, (std::vector<int>{1, 2}));
}

TEST_F(MoreWidgetsTest, VerticalTabsStackTheirBarLeftOfThePages) {
  const flecs::entity tabs = world.entity().child_of(window()).set<engine::Tabs>(
      {.labels = {"General", "Keyboard shortcuts"}, .vertical = true});
  const flecs::entity page = world.entity().child_of(tabs).set<LayoutItem>({SizeRule::fixed(100), SizeRule::fixed(40)});
  world.entity().child_of(tabs).set<LayoutItem>({SizeRule::fixed(100), SizeRule::fixed(40)});
  frame();
  frame();
  flecs::entity bar;
  tabs.children([&](flecs::entity c) { bar = c.has<engine::TabBar>() ? c : bar; });
  std::vector<flecs::entity> tabEntities;
  bar.children([&](flecs::entity c) {
    if (c.has<engine::Tab>()) {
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
  EXPECT_EQ(tabs.get<engine::Tabs>().selected, 1);
  EXPECT_EQ(ui.focus().focused(), tabEntities[1]);
  press(Key::Up);
  EXPECT_EQ(tabs.get<engine::Tabs>().selected, 0);
}

// Tabs made by the test itself: closable / reorderable ones.
class EditableTabsTest : public MoreWidgetsTest {
 protected:
  void make(engine::Tabs config) {
    tabs = world.entity().child_of(window()).set<engine::Tabs>(std::move(config));
    for (int i = 0; i < 3; ++i) {
      pages.push_back(world.entity().child_of(tabs).set<LayoutItem>({SizeRule::fixed(100), SizeRule::fixed(40 + (10 * i))}));
    }
    tabs.observe<engine::TabCloseRequested>([this](engine::TabCloseRequested& r) { closeRequests.push_back(r.index); });
    tabs.observe<engine::TabMoved>([this](engine::TabMoved& m) { moves.emplace_back(m.from, m.to); });
    frame();
    frame();
  }
  std::vector<flecs::entity> tabEntities() {
    std::vector<flecs::entity> found;
    tabs.children([&](flecs::entity bar) {
      if (bar.has<engine::TabBar>()) {
        bar.children([&](flecs::entity t) {
          if (t.has<engine::Tab>()) {
            found.push_back(t);
          }
        });
      }
    });
    return found;
  }
  flecs::entity closeButton(flecs::entity tab) {
    flecs::entity found;
    tab.children([&](flecs::entity c) { found = c.has<engine::TabClose>() ? c : found; });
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
  EXPECT_EQ(tabs.get<engine::Tabs>().selected, 1);  // the click did not select tab 2
  EXPECT_EQ(tabs.get<engine::Tabs>().labels.size(), 3U);  // nothing closes by itself
  engine::closeTab(tabs, 2);
  frame();
  EXPECT_EQ(tabs.get<engine::Tabs>().labels, (std::vector<std::string>{"A", "B"}));
  EXPECT_FALSE(pages[2].is_alive());
  EXPECT_EQ(tabEntities().size(), 2U);
  EXPECT_EQ(tabs.get<engine::Tabs>().selected, 1);
  // Closing the selected last tab selects the one before it.
  engine::closeTab(tabs, 1);
  EXPECT_EQ(tabs.get<engine::Tabs>().selected, 0);
  EXPECT_FALSE(pages[0].has<engine::Hidden>());
}

TEST_F(EditableTabsTest, TheRebuiltBarIsLaidOutInTheFrameOfTheClose) {
  make({.labels = {"A", "B", "C"}, .closable = true});
  tabs.observe<engine::TabCloseRequested>([](flecs::entity self, engine::TabCloseRequested& request) {
    engine::closeTab(self, request.index);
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
    drawn.push_back(tab.get<engine::WorldTransform2D>().matrix);
  }
  EXPECT_NE(drawn[0][2], drawn[1][2]);
  frame();
  for (std::size_t i = 0; i < now.size(); ++i) {
    EXPECT_EQ(now[i].get<engine::WorldTransform2D>().matrix, drawn[i]) << "tab " << i << " moved a frame later";
  }
}

TEST_F(EditableTabsTest, ClosingMovesTheSelectionAndFocusSensibly) {
  make({.labels = {"A", "B", "C"}, .selected = 2, .closable = true});
  engine::closeTab(tabs, 0);  // before the selected one: it keeps its page
  EXPECT_EQ(tabs.get<engine::Tabs>().selected, 1);
  EXPECT_FALSE(pages[2].has<engine::Hidden>());
  frame();
  ASSERT_EQ(tabEntities().size(), 2U);
  // Delete on the focused, selected tab asks; closing it selects and focuses the one left.
  ui.focus().focus(tabEntities()[1]);
  press(Key::Delete);
  EXPECT_EQ(closeRequests, std::vector<int>{1});
  engine::closeTab(tabs, 1);
  frame();
  frame();
  EXPECT_EQ(tabs.get<engine::Tabs>().selected, 0);
  ASSERT_EQ(tabEntities().size(), 1U);
  EXPECT_FALSE(pages[1].has<engine::Hidden>());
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
  EXPECT_EQ(tabs.get<engine::Tabs>().labels, (std::vector<std::string>{"B", "C", "A"}));
  EXPECT_EQ(tabs.get<engine::Tabs>().selected, 2);  // still A's page
  EXPECT_EQ(moves, (std::vector<std::pair<int, int>>{{0, 2}}));
  std::vector<flecs::entity> order;
  tabs.children([&](flecs::entity c) {
    if (c.has<LayoutItem>() && !c.has<engine::TabBar>()) {
      order.push_back(c);
    }
  });
  EXPECT_EQ(order, (std::vector<flecs::entity>{pages[1], pages[2], pages[0]}));
  EXPECT_FALSE(pages[0].has<engine::Hidden>());
  // The tabs were renumbered: a click on the first one now selects B.
  click(center(tabEntities()[0]));
  EXPECT_EQ(tabs.get<engine::Tabs>().selected, 0);
  EXPECT_TRUE(pages[0].has<engine::Hidden>());
  EXPECT_FALSE(pages[1].has<engine::Hidden>());
}

TEST_F(TabsTest, UpAndDownAreNotTakenByAHorizontalBar) {
  ui.focus().focus(tab(0));
  press(Key::Down);
  frame();
  EXPECT_EQ(tabs.get<engine::Tabs>().selected, 0);
  EXPECT_EQ(ui.focus().focused(), tab(0));
}

TEST_F(TabsTest, SeveralArrowKeysInOneFrameEachMoveOneTab) {
  // Focus follows the selection only in the next frame, so the second key still comes from
  // the first tab (slow frames in a browser: the CI test's six Downs moved two tabs).
  ui.focus().focus(tab(0));
  const KeyEvent right{.key = Key::Right, .action = KeyAction::Press};
  frame({}, {right, right});
  EXPECT_EQ(tabs.get<engine::Tabs>().selected, 2);
  EXPECT_EQ(changes, (std::vector<int>{1, 2}));
  frame();
  EXPECT_EQ(ui.focus().focused(), tab(2));
}

TEST_F(TabsTest, OnlyTheSelectedTabIsATabStop) {
  EXPECT_FALSE(tab(0).has<engine::OutOfTabOrder>());
  EXPECT_TRUE(tab(1).has<engine::OutOfTabOrder>());
  EXPECT_TRUE(tab(2).has<engine::OutOfTabOrder>());
  press(Key::Tab);
  EXPECT_EQ(ui.focus().focused(), tab(0));
  press(Key::Tab);
  EXPECT_NE(ui.focus().focused(), tab(1));  // the other tabs are passed over
  tabs.ensure<engine::Tabs>().selected = 2;
  frame();
  EXPECT_TRUE(tab(0).has<engine::OutOfTabOrder>());
  EXPECT_FALSE(tab(2).has<engine::OutOfTabOrder>());
}

TEST_F(TabsTest, SelectionAndLabelsFollowChangesFromCode) {
  tabs.ensure<engine::Tabs>().selected = 1;
  frame();
  EXPECT_FALSE(pages[1].has<engine::Hidden>());
  EXPECT_TRUE(pages[0].has<engine::Hidden>());
  tabs.ensure<engine::Tabs>().labels.push_back("Network");
  frame();
  EXPECT_TRUE(tab(3).is_valid());
}

// --- Number field ---

class NumberFieldTest : public MoreWidgetsTest {
 protected:
  void SetUp() override {
    MoreWidgetsTest::SetUp();
    number = world.entity().child_of(window()).set<engine::NumberField>({.value = 5, .min = 0, .max = 10, .step = 2});
    number.observe<engine::ValueChanged>([this](engine::ValueChanged& v) { values.push_back(v.value); });
    frame();
    frame();
  }
  const engine::NumberField& state() { return number.get<engine::NumberField>(); }
  std::string text() { return state().field.get<engine::TextField>().text(); }

  flecs::entity number;
  std::vector<float> values;
};

TEST_F(NumberFieldTest, StartsSnappedAndShowsItsValue) {
  EXPECT_EQ(state().value, 6.0F);  // 5 snapped to steps of 2 from 0 (round half away from zero)
  EXPECT_EQ(text(), "6");
}

TEST_F(NumberFieldTest, ButtonsAndKeysStepWithinTheLimits) {
  click(center(state().plus));
  EXPECT_EQ(state().value, 8.0F);
  click(center(state().plus));
  click(center(state().plus));  // clamped at 10
  EXPECT_EQ(state().value, 10.0F);
  EXPECT_EQ(text(), "10");
  ui.focus().focus(state().field);
  press(Key::Down);
  EXPECT_EQ(state().value, 8.0F);
  for (int i = 0; i < 6; ++i) {
    press(Key::Down);  // clamped at 0
  }
  EXPECT_EQ(state().value, 0.0F);
  EXPECT_EQ(values, (std::vector<float>{8, 10, 8, 6, 4, 2, 0}));
}

TEST_F(NumberFieldTest, TypedTextAppliesOnEnterAndInvalidTextGoesBack) {
  click(center(state().field));
  ASSERT_EQ(ui.focus().focused(), state().field);
  press(Key::End);
  press(Key::Backspace);
  type(U"3");
  press(Key::Enter);
  EXPECT_EQ(state().value, 4.0F);  // 3 snaps to 4
  EXPECT_EQ(text(), "4");
  press(Key::Backspace);
  type(U"-");
  press(Key::Enter);  // "-" is not a number
  EXPECT_EQ(state().value, 4.0F);
  EXPECT_EQ(text(), "4");
}

TEST_F(NumberFieldTest, DecimalsAndChangesFromCode) {
  const flecs::entity other = world.entity().child_of(window()).set<engine::NumberField>(
      {.value = 0.25F, .step = 0.05F, .decimals = 2});
  frame();
  frame();
  const engine::NumberField& n = other.get<engine::NumberField>();
  EXPECT_EQ(n.field.get<engine::TextField>().text(), "0.25");
  other.ensure<engine::NumberField>().value = 1.5F;
  frame();
  EXPECT_EQ(n.field.get<engine::TextField>().text(), "1.50");
}

// --- Progress bar ---

TEST_F(MoreWidgetsTest, AProgressBarFillsToItsValue) {
  const flecs::entity bar = world.entity().child_of(window()).set<engine::ProgressBar>({.value = 0.25F});
  frame();
  frame();
  EXPECT_EQ(bar.get<LayoutRect>().size, glm::vec2(300, 6));  // grows across, 6 high
  const engine::ProgressBar& p = bar.get<engine::ProgressBar>();
  EXPECT_EQ(p.fill.get<engine::BoxVisual>().size, glm::vec2(75, 6));
  bar.ensure<engine::ProgressBar>().value = 2.0F;  // clamped
  frame();
  EXPECT_EQ(p.fill.get<engine::BoxVisual>().size.x, 300.0F);
  bar.ensure<engine::ProgressBar>().value = 0.0F;
  frame();
  EXPECT_TRUE(p.fill.has<engine::Hidden>());
}

TEST_F(MoreWidgetsTest, AnIndeterminateBarSweepsInsideItsTrack) {
  const flecs::entity bar = world.entity().child_of(window()).set<engine::ProgressBar>({.indeterminate = true});
  frame({}, {}, 0.0F);
  std::vector<float> starts;
  for (float t = 0.1F; t < 1.4F; t += 0.2F) {
    frame({}, {}, t);
    const flecs::entity fill = bar.get<engine::ProgressBar>().fill;
    if (fill.has<engine::Hidden>()) {
      continue;
    }
    const float x = fill.get<Transform2D>().position.x;
    const float w = fill.get<engine::BoxVisual>().size.x;
    EXPECT_GE(x, 0.0F);
    EXPECT_LE(x + w, 300.0F + 1e-3F);
    starts.push_back(x);
  }
  ASSERT_GE(starts.size(), 3U);
  EXPECT_LT(starts.front(), starts.back());  // it moves to the right
}

}  // namespace
