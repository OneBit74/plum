// Tree view: rows for visible items, expand/collapse, selection, keyboard, keyed rows.
#include <gtest/gtest.h>
#include <gmock/gmock.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/text/text_layout.hpp"
#include "mocks.hpp"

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
using plum::TreeItem;
using plum::TreeView;
using ::testing::_;
using ::testing::ElementsAre;
using ::testing::NiceMock;
using ::testing::Return;

// Keys: 1 Fruit (2 Apple, 3 Pear), 4 Vegetables (5 Leek), 6 Bread.
std::vector<TreeItem> food() {
  return {{.key = 1, .label = "Fruit"},
          {.key = 2, .label = "Apple", .depth = 1},
          {.key = 3, .label = "Pear", .depth = 1},
          {.key = 4, .label = "Vegetables"},
          {.key = 5, .label = "Leek", .depth = 1},
          {.key = 6, .label = "Bread"}};
}

class TreeViewTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
    // Real text sizes, so rows and arrows have their real heights.
    font = std::make_shared<plum::SlugFont>(plum::FontFace{std::filesystem::path{PLUM_TEST_ASSETS_DIR "/fonts"} /
                                                           "Inter-Regular.ttf"},
                                            U"FruitApplePearVegetablesLeekBreadCheeseGreensRye\u203A\u2304");
    ON_CALL(renderer, font(_)).WillByDefault([this](plum::FontId) { return font; });
    make({});
  }

  void make(Transform2D placement) {
    if (tree.is_valid()) {
      tree.parent().destruct();
    }
    placement.position += glm::vec2{50, 50};
    const flecs::entity window = plum::spawn(root, placement,
                                             LayoutContainer{.direction = plum::LayoutDirection::Column,
                                                             .align = plum::LayoutAlign::Stretch},
                                             LayoutItem{SizeRule::fixed(300), SizeRule::fit()});
    tree = plum::spawn(window, TreeView{.items = food()});
    tree.observe<plum::TreeSelectionChanged>([this](plum::TreeSelectionChanged& e) { selections.push_back(e.key); });
    tree.observe<plum::TreeExpanded>([this](plum::TreeExpanded& e) {
      expansions.push_back(e.expanded ? static_cast<int>(e.key) : -static_cast<int>(e.key));
    });
    tree.observe<plum::TreeActivated>([this](plum::TreeActivated& e) { activations.push_back(e.key); });
    frame();
    frame();
  }

  void frame(plum::PointerState p = {}, std::vector<InputEvent> events = {}) {
    p.inside = true;
    ui.update(root, {.pointer = p, .events = std::move(events), .seconds = seconds}, renderer);
  }
  void click(glm::vec2 at) {
    frame({.position = at});  // hover first, as a real pointer does
    frame({.position = at, .primaryDown = true});
    frame({.position = at});
  }
  void press(Key key) { frame({}, {KeyEvent{.key = key, .action = KeyAction::Press}}); }
  void type(const std::u32string& text) {
    std::vector<InputEvent> events;
    for (const char32_t c : text) {
      events.emplace_back(plum::TextEvent{c});
    }
    frame({}, events);
  }
  static glm::vec2 center(flecs::entity e) {
    return glm::vec2{e.get<plum::WorldTransform2D>().matrix * glm::vec3{e.get<LayoutRect>().size * 0.5F, 1.0F}};
  }
  flecs::entity row(std::uint64_t key) { return plum::treeRow(tree, key); }
  flecs::entity arrow(std::uint64_t key) {
    flecs::entity found;
    row(key).children([&](flecs::entity c) {
      if (c.has<plum::TreeArrow>()) {
        found = c;
      }
    });
    return found;
  }
  flecs::entity label(std::uint64_t key) {
    flecs::entity found;
    row(key).children([&](flecs::entity c) {
      if (c.has<plum::TextVisual>() && !c.has<plum::TreeArrow>()) {
        found = c;
      }
    });
    return found;
  }
  // The labels of the shown rows, in order.
  std::vector<std::string> shown() {
    std::vector<std::string> labels;
    tree.children([&](flecs::entity c) {
      if (const plum::TreeRow* r = c.try_get<plum::TreeRow>()) {
        labels.push_back(tree.get<TreeView>().items[static_cast<std::size_t>(r->index)].label);
      }
    });
    return labels;
  }
  std::optional<std::uint64_t> selected() { return tree.get<TreeView>().selected; }
  flecs::entity focused() { return ui.focus().focused(); }

  flecs::world world;
  plum::UiSystem ui{world};
  NiceMock<plum::testing_support::MockRenderer> renderer;
  std::shared_ptr<plum::SlugFont> font;
  flecs::entity root = world.entity().set<Transform2D>({});
  flecs::entity tree;
  float seconds{0.0F};
  std::vector<std::uint64_t> selections;
  std::vector<int> expansions;  // +key expanded, -key collapsed
  std::vector<std::uint64_t> activations;
};

TEST_F(TreeViewTest, OnlyTopLevelItemsShowUntilExpandedAndChildrenAreIndented) {
  EXPECT_THAT(shown(), ElementsAre("Fruit", "Vegetables", "Bread"));
  EXPECT_EQ(arrow(1).get<plum::TextVisual>().text, "\xE2\x80\xBA");
  EXPECT_EQ(arrow(6).get<plum::TextVisual>().text, "");  // a leaf has no arrow
  plum::setTreeExpanded(tree, 1, true);
  frame();
  EXPECT_THAT(shown(), ElementsAre("Fruit", "Apple", "Pear", "Vegetables", "Bread"));
  EXPECT_EQ(arrow(1).get<plum::TextVisual>().text, "\xE2\x8C\x84");
  // Labels line up per depth: children one indent further right.
  const float top = label(1).get<plum::WorldTransform2D>().matrix[2].x;
  const float child = label(2).get<plum::WorldTransform2D>().matrix[2].x;
  EXPECT_FLOAT_EQ(child - top, tree.get<TreeView>().indent);
  EXPECT_FLOAT_EQ(label(6).get<plum::WorldTransform2D>().matrix[2].x, top);
  // Rows are laid out in item order, one below the other.
  EXPECT_LT(center(row(1)).y, center(row(2)).y);
  EXPECT_LT(center(row(3)).y, center(row(4)).y);
  EXPECT_TRUE(expansions.empty());  // code changes emit nothing
}

// No tree (a tool's tree that is not open): no row, and no crash.
TEST(TreeViewRowTest, AnInvalidTreeHasNoRows) { EXPECT_FALSE(plum::treeRow(flecs::entity{}, 1).is_valid()); }

TEST_F(TreeViewTest, AClickOnTheArrowExpandsAndCollapsesAClickOnTheRowSelects) {
  click(center(arrow(1)));
  EXPECT_THAT(expansions, ElementsAre(1));
  EXPECT_THAT(shown(), ElementsAre("Fruit", "Apple", "Pear", "Vegetables", "Bread"));
  EXPECT_FALSE(selected());  // the arrow only expands
  EXPECT_EQ(focused(), row(1));  // the press focused the row, not nothing
  seconds = 1.0F;
  click(center(label(3)));
  EXPECT_EQ(selected(), 3U);
  EXPECT_THAT(selections, ElementsAre(3));
  EXPECT_EQ(focused(), row(3));
  seconds = 2.0F;
  click(center(arrow(1)));
  EXPECT_THAT(expansions, ElementsAre(1, -1));
  EXPECT_THAT(shown(), ElementsAre("Fruit", "Vegetables", "Bread"));
}

TEST_F(TreeViewTest, ArrowClicksAreFoundInTheArrowsOwnCoordinatesInATurnedTree) {
  make({.rotation = 0.6F, .scale = {1.5F, 1.5F}});
  // The label's center lies right of the arrow along the turned row: below and right of it
  // on screen, inside the arrow's upright bounding box for some turns, but not on the arrow.
  click(center(arrow(4)));
  EXPECT_THAT(expansions, ElementsAre(4));
  seconds = 1.0F;
  click(center(label(4)));
  EXPECT_THAT(expansions, ElementsAre(4));  // not toggled again
  EXPECT_EQ(selected(), 4U);
  // Just outside the arrow's right edge along the row (still on the row) selects too.
  const glm::mat3 m = arrow(4).get<plum::WorldTransform2D>().matrix;
  const glm::vec2 size = arrow(4).get<LayoutRect>().size;
  seconds = 2.0F;
  click(glm::vec2{m * glm::vec3{size.x + 1.0F, size.y * 0.5F, 1.0F}});
  EXPECT_THAT(expansions, ElementsAre(4));
  seconds = 3.0F;
  const glm::vec2 p{m * glm::vec3{size.x - 1.0F, size.y * 0.5F, 1.0F}};
  click(p);
  EXPECT_THAT(expansions, ElementsAre(4, -4));
}

TEST_F(TreeViewTest, ADoubleClickTogglesAndActivatesTwoArrowClicksDoNot) {
  click(center(label(4)));
  click(center(label(4)));
  EXPECT_THAT(activations, ElementsAre(4));
  EXPECT_THAT(expansions, ElementsAre(4));
  click(center(label(6)));
  seconds = 0.5F;  // too late for a double click
  click(center(label(6)));
  EXPECT_THAT(activations, ElementsAre(4));
  seconds = 1.0F;
  click(center(arrow(1)));
  click(center(arrow(1)));
  EXPECT_THAT(expansions, ElementsAre(4, 1, -1));
  EXPECT_THAT(activations, ElementsAre(4));
}

TEST_F(TreeViewTest, KeysMoveTheSelectionAndExpandOrCollapse) {
  plum::requestFocus(world, row(1));
  frame();
  press(Key::Down);
  EXPECT_EQ(selected(), 4U);
  frame();  // focus follows the selection in the next frame (as for tabs)
  EXPECT_EQ(focused(), row(4));
  press(Key::Right);  // expands
  EXPECT_THAT(expansions, ElementsAre(4));
  EXPECT_EQ(selected(), 4U);
  press(Key::Right);  // to the first child
  EXPECT_EQ(selected(), 5U);
  frame();
  EXPECT_EQ(focused(), row(5));
  press(Key::Right);  // a leaf: nothing
  EXPECT_EQ(selected(), 5U);
  press(Key::Left);  // to the parent
  EXPECT_EQ(selected(), 4U);
  press(Key::Left);  // collapses
  EXPECT_THAT(expansions, ElementsAre(4, -4));
  press(Key::End);
  EXPECT_EQ(selected(), 6U);
  press(Key::Down);  // stays at the end
  EXPECT_EQ(selected(), 6U);
  press(Key::Home);
  EXPECT_EQ(selected(), 1U);
  press(Key::Up);
  EXPECT_EQ(selected(), 1U);
  press(Key::Enter);
  EXPECT_THAT(activations, ElementsAre(1));
  EXPECT_THAT(selections, ElementsAre(4, 5, 4, 6, 1));
}

TEST_F(TreeViewTest, SeveralKeysInOneFrameEachMoveOneRow) {
  // Slow frames (a browser) bring several keys at once: each counts from where the one
  // before moved, though focus follows only in the next frame.
  plum::requestFocus(world, row(1));
  frame();
  const KeyEvent down{.key = Key::Down, .action = KeyAction::Press};
  const KeyEvent right{.key = Key::Right, .action = KeyAction::Press};
  frame({}, {down, down});
  EXPECT_EQ(selected(), 6U);
  frame();
  EXPECT_EQ(focused(), row(6));
  frame({}, {KeyEvent{.key = Key::Up, .action = KeyAction::Press}, right, right});  // expand, then into it
  EXPECT_EQ(selected(), 5U);
  frame();
  EXPECT_EQ(focused(), row(5));
}

TEST_F(TreeViewTest, CollapsingAroundTheSelectionSelectsTheCollapsedItemAndKeepsFocus) {
  plum::setTreeExpanded(tree, 1, true);
  frame();
  click(center(label(3)));
  ASSERT_EQ(focused(), row(3));
  seconds = 1.0F;
  click(center(arrow(1)));
  EXPECT_EQ(selected(), 1U);
  frame();
  EXPECT_EQ(focused(), row(1));
  EXPECT_THAT(selections, ElementsAre(3, 1));
  // Collapsed from code: the selection stays, focus goes to the Tab stop (the first row,
  // as the selected item is hidden).
  plum::setTreeExpanded(tree, 4, true);
  frame();
  seconds = 2.0F;
  click(center(label(5)));
  plum::setTreeExpanded(tree, 4, false);
  frame();
  frame();
  EXPECT_EQ(selected(), 5U);
  EXPECT_EQ(focused(), row(1));
}

TEST_F(TreeViewTest, RowsAreKeptPerKeyWhenItemsChange) {
  click(center(label(4)));
  const flecs::entity vegetables = row(4);
  const flecs::entity bread = row(6);
  ASSERT_EQ(focused(), vegetables);
  std::vector<TreeItem> items = food();
  items.insert(items.begin(), TreeItem{.key = 9, .label = "Cheese"});
  items[4].label = "Greens";  // key 4
  items.pop_back();           // no more Bread
  tree.set<TreeView>({.items = items, .selected = 4});
  frame();
  EXPECT_THAT(shown(), ElementsAre("Cheese", "Fruit", "Greens"));
  EXPECT_EQ(row(4), vegetables);
  EXPECT_EQ(focused(), vegetables);
  EXPECT_EQ(label(4).get<plum::TextVisual>().text, "Greens");
  EXPECT_FALSE(bread.is_alive());
  EXPECT_LT(center(row(9)).y, center(row(1)).y);  // laid out in the new order
}

TEST_F(TreeViewTest, OnlyTheSelectedRowIsATabStop) {
  EXPECT_FALSE(row(1).has<plum::OutOfTabOrder>());  // none selected: the first
  EXPECT_TRUE(row(4).has<plum::OutOfTabOrder>());
  tree.ensure<TreeView>().selected = 4;
  tree.modified<TreeView>();
  frame();
  EXPECT_TRUE(row(1).has<plum::OutOfTabOrder>());
  EXPECT_FALSE(row(4).has<plum::OutOfTabOrder>());
}

TEST_F(TreeViewTest, TypingJumpsToTheNextRowStartingWithTheLetters) {
  plum::setTreeExpanded(tree, 1, true);
  plum::requestFocus(world, row(1));
  frame();
  type(U"p");
  EXPECT_EQ(selected(), 3U);  // Pear
  seconds = 2.0F;
  type(U"b");
  EXPECT_EQ(selected(), 6U);
  seconds = 4.0F;
  type(U"f");  // wraps around
  EXPECT_EQ(selected(), 1U);
  seconds = 6.0F;
  type(U"ve");  // a longer prefix
  EXPECT_EQ(selected(), 4U);
}

TEST_F(TreeViewTest, ItemsWithLazyChildrenShowAnArrowAndAskForThem) {
  std::vector<TreeItem> items = food();
  items[5].hasChildren = true;  // Bread
  tree.ensure<TreeView>().items = items;
  tree.modified<TreeView>();
  tree.observe<plum::TreeExpanded>([](flecs::entity self, plum::TreeExpanded& e) {
    if (e.key == 6 && e.expanded) {
      self.ensure<TreeView>().items.push_back({.key = 7, .label = "Rye", .depth = 1});
      self.modified<TreeView>();
    }
  });
  frame();
  EXPECT_EQ(arrow(6).get<plum::TextVisual>().text, "\xE2\x80\xBA");
  click(center(arrow(6)));
  EXPECT_THAT(shown(), ElementsAre("Fruit", "Vegetables", "Bread", "Rye"));
}

TEST_F(TreeViewTest, ExpandingFromCodeShowsTheItemAndRowsAppearInTheSameFrame) {
  plum::setTreeExpanded(tree, 5, true);  // a leaf inside Vegetables
  EXPECT_FALSE(row(5).is_valid());
  frame();
  EXPECT_TRUE(row(5).is_valid());
  EXPECT_TRUE(row(5).has<LayoutRect>());
  EXPECT_TRUE(plum::treeExpanded(tree.get<TreeView>(), 4));
}

TEST_F(TreeViewTest, ScreenReadersSeeATreeOfItemsWithLevelAndState) {
  plum::setTreeExpanded(tree, 1, true);
  tree.ensure<TreeView>().selected = 2;
  frame();
  std::vector<std::string> lines;
  for (const plum::AccessNode& node : plum::buildAccessTree(root, 1.0F, focused())) {
    if (node.role == plum::AccessRole::Tree || node.role == plum::AccessRole::TreeItem) {
      lines.push_back(plum::describeAccessNode(node));
    }
  }
  EXPECT_THAT(lines, ElementsAre("Tree", "TreeItem \"Fruit\" expanded level 1",
                                 "TreeItem \"Apple\" selected level 2", "TreeItem \"Pear\" level 2",
                                 "TreeItem \"Vegetables\" collapsed level 1", "TreeItem \"Bread\" level 1"));
}

}  // namespace
