// SPDX-License-Identifier: MPL-2.0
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
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/text/text_layout.hpp"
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
using plum::TreeItem;
using plum::TreeView;
using ::testing::_;
using ::testing::ElementsAre;

// Keys: 1 Fruit (2 Apple, 3 Pear), 4 Vegetables (5 Leek), 6 Bread.
std::vector<TreeItem> food() {
  return {{.key = 1, .label = "Fruit"},
          {.key = 2, .label = "Apple", .depth = 1},
          {.key = 3, .label = "Pear", .depth = 1},
          {.key = 4, .label = "Vegetables"},
          {.key = 5, .label = "Leek", .depth = 1},
          {.key = 6, .label = "Bread"}};
}

class TreeViewTest : public plum::testing_support::UiFixture {
 protected:
  void SetUp() override {
    // Real text sizes, so rows and arrows have their real heights.
    font = std::make_shared<plum::SlugFont>(plum::FontFace{std::filesystem::path{PLUM_TEST_ASSETS_DIR "/fonts"} /
                                                           "Inter-Regular.ttf"},
                                            U"FruitApplePearVegetablesLeekBreadCheeseGreensRyeItem 0123456789\u203A\u2304");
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
  void release(glm::vec2 at) {
    frame({.position = at});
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

  std::shared_ptr<plum::SlugFont> font;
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

TEST_F(TreeViewTest, AStarExpandsTheItemAndItsSiblings) {
  // Vegetables loads another item with children when it is expanded.
  tree.observe<plum::TreeExpanded>([](flecs::entity self, plum::TreeExpanded& e) {
    if (e.key == 4) {
      std::vector<TreeItem>& items = self.ensure<TreeView>().items;
      items.insert(items.begin() + 4, {{.key = 7, .label = "Greens", .depth = 1, .hasChildren = true},
                                       {.key = 8, .label = "Rye", .depth = 1, .hasChildren = true}});
      self.modified<TreeView>();
    }
  });
  ui.focus().focus(row(6));  // Bread, on the top level
  type(U"*");
  EXPECT_THAT(expansions, ElementsAre(1, 4));
  EXPECT_THAT(tree.get<TreeView>().expanded, ElementsAre(1, 4)) << "not what is inside them";
  frame();
  frame();
  // One level down: only the items under the same parent; expanded ones stay as they are.
  ui.focus().focus(row(5));
  type(U"*");
  EXPECT_THAT(expansions, ElementsAre(1, 4, 7, 8));
  type(U"*");
  EXPECT_THAT(expansions, ElementsAre(1, 4, 7, 8));
  // It is no search text: a letter after it searches by itself.
  type(U"b");
  EXPECT_EQ(selected(), 6U);
}

class DraggableTreeTest : public TreeViewTest {
 protected:
  void makeDraggable(Transform2D placement) {
    make(placement);
    tree.ensure<TreeView>().draggable = true;
    tree.modified<TreeView>();
    plum::setTreeExpanded(tree, 1, true);
    tree.observe<plum::TreeItemDropped>([this](plum::TreeItemDropped& d) { drops.push_back(d); });
    frame();
    frame();
  }
  // A point of row `key` at `along` of its width and `down` of its height, in its own coordinates.
  glm::vec2 inRow(std::uint64_t key, float down, float along = 0.5F) {
    const flecs::entity r = row(key);
    return glm::vec2{r.get<plum::WorldTransform2D>().matrix * glm::vec3{r.get<LayoutRect>().size * glm::vec2{along, down}, 1.0F}};
  }
  // Presses at `from`, moves to `to` and holds there (one frame), returns the marker.
  flecs::entity dragTo(glm::vec2 from, glm::vec2 to) {
    frame({.position = from});
    frame({.position = from, .primaryDown = true});
    frame({.position = glm::mix(from, to, 0.5F), .primaryDown = true});
    frame({.position = to, .primaryDown = true});
    return marker();
  }
  flecs::entity marker() {
    flecs::entity found;
    tree.children([&](flecs::entity c) { found = c.has<plum::TreeDropMarker>() ? c : found; });
    return found;
  }
  static bool sameDrop(const plum::TreeItemDropped& a, const plum::TreeItemDropped& b) {
    return a.key == b.key && a.target == b.target && a.place == b.place;
  }

  std::vector<plum::TreeItemDropped> drops;
};

TEST_F(DraggableTreeTest, ARowDroppedOnAnotherAsksToMoveItBeforeIntoOrAfterIt) {
  for (const Transform2D placement : {Transform2D{}, Transform2D{.rotation = 0.6F, .scale = {1.5F, 1.5F}}}) {
    makeDraggable(placement);
    drops.clear();
    // Pear into Bread (the middle of its row): the row is tinted while held there.
    flecs::entity shown = dragTo(inRow(3, 0.5F), inRow(6, 0.5F));
    ASSERT_TRUE(shown.is_valid());
    EXPECT_FALSE(shown.has<plum::Hidden>());
    EXPECT_EQ(shown.get<plum::BoxVisual>().size, row(6).get<LayoutRect>().size);
    release(inRow(6, 0.5F));
    ASSERT_EQ(drops.size(), 1U);
    EXPECT_TRUE(sameDrop(drops[0], {.key = 3, .target = 6, .place = plum::TreeDropPlace::Inside}));
    EXPECT_TRUE(marker().has<plum::Hidden>());
    EXPECT_FALSE(selected()) << "a drag selects nothing";

    // Leek before Vegetables (the upper quarter, checked in the row's own coordinates);
    // a line shows there.
    plum::setTreeExpanded(tree, 4, true);
    frame();
    frame();
    shown = dragTo(inRow(5, 0.5F), inRow(4, 0.1F, 0.8F));
    EXPECT_FALSE(shown.has<plum::Hidden>());
    EXPECT_LT(shown.get<plum::BoxVisual>().size.y, 3.0F);
    release(inRow(4, 0.1F, 0.8F));
    // Apple after Bread (the lower quarter).
    dragTo(inRow(2, 0.5F), inRow(6, 0.9F));
    release(inRow(6, 0.9F));
    ASSERT_EQ(drops.size(), 3U);
    EXPECT_TRUE(sameDrop(drops[1], {.key = 5, .target = 4, .place = plum::TreeDropPlace::Before}));
    EXPECT_TRUE(sameDrop(drops[2], {.key = 2, .target = 6, .place = plum::TreeDropPlace::After}));

    // Not into its own subtree, nor onto itself: nothing shown, nothing asked.
    shown = dragTo(inRow(1, 0.5F), inRow(2, 0.5F));
    EXPECT_TRUE(shown.has<plum::Hidden>());
    release(inRow(2, 0.5F));
    dragTo(inRow(6, 0.5F), inRow(6, 0.6F, 0.9F));
    release(inRow(6, 0.6F, 0.9F));
    EXPECT_EQ(drops.size(), 3U);
    EXPECT_FALSE(selected()) << "let go over its own row, a drag is no click";
    click(inRow(6, 0.5F));
    EXPECT_EQ(selected(), 6U);
  }
}

TEST_F(DraggableTreeTest, EscapeCancelsADragUntilTheNextPress) {
  const auto escapeAt = [this](glm::vec2 at) {
    frame({.position = at, .primaryDown = true}, {KeyEvent{.key = Key::Escape, .action = KeyAction::Press}});
  };
  for (const Transform2D placement : {Transform2D{}, Transform2D{.rotation = 0.6F, .scale = {1.5F, 1.5F}}}) {
    makeDraggable(placement);
    drops.clear();
    const flecs::entity shown = dragTo(inRow(3, 0.5F), inRow(6, 0.5F));
    ASSERT_FALSE(shown.has<plum::Hidden>());
    escapeAt(inRow(6, 0.5F));
    EXPECT_TRUE(marker().has<plum::Hidden>());
    EXPECT_EQ(focused(), row(3)) << "the Escape did nothing else";
    // Still held, over another row: nothing shows, nothing is asked at the release.
    frame({.position = inRow(4, 0.5F), .primaryDown = true});
    EXPECT_TRUE(marker().has<plum::Hidden>());
    release(inRow(4, 0.5F));
    EXPECT_TRUE(drops.empty());
    // The next drag works as ever.
    dragTo(inRow(3, 0.5F), inRow(6, 0.5F));
    release(inRow(6, 0.5F));
    EXPECT_EQ(drops.size(), 1U);
    EXPECT_FALSE(selected());
    // Let go over the row it began on: neither a drop nor a click.
    dragTo(inRow(3, 0.5F), inRow(6, 0.5F));
    escapeAt(inRow(6, 0.5F));
    release(inRow(3, 0.5F));
    EXPECT_EQ(drops.size(), 1U);
    EXPECT_FALSE(selected());
  }
  // Without a drag Escape leaves the tree, as elsewhere.
  press(Key::Escape);
  EXPECT_FALSE(focused().is_valid());
}

TEST_F(DraggableTreeTest, ItemsDraggedOutAreReportedUntilTheRelease) {
  makeDraggable({});
  tree.ensure<TreeView>().draggable = false;
  tree.ensure<TreeView>().dragOut = true;
  tree.modified<TreeView>();
  std::vector<plum::TreeItemDragged> seen;
  tree.observe<plum::TreeItemDragged>([&](plum::TreeItemDragged& e) { seen.push_back(e); });
  const glm::vec2 from = inRow(6, 0.5F);
  frame({.position = from});
  frame({.position = from, .primaryDown = true});
  frame({.position = from + glm::vec2{2, 0}, .primaryDown = true});
  EXPECT_TRUE(seen.empty()) << "not a drag yet";
  const glm::vec2 outside{700, 500};
  frame({.position = outside, .primaryDown = true});
  ASSERT_EQ(seen.size(), 1U);
  EXPECT_EQ(seen[0].key, 6U);
  EXPECT_EQ(seen[0].position, outside);
  EXPECT_FALSE(seen[0].released);
  release(outside);
  ASSERT_EQ(seen.size(), 2U);
  EXPECT_TRUE(seen[1].released);
  // Escape ends it at once, and nothing follows.
  seen.clear();
  dragTo(inRow(6, 0.5F), outside);
  const std::size_t before = seen.size();
  frame({.position = outside, .primaryDown = true}, {KeyEvent{.key = Key::Escape, .action = KeyAction::Press}});
  release(outside);
  // The frame's own report, then the cancel.
  ASSERT_GT(seen.size(), before);
  EXPECT_TRUE(seen.back().cancelled);
  EXPECT_EQ(seen.back().position, outside);
  EXPECT_FALSE(seen.back().released);
  // Over other rows nothing is offered: the tree does not take its items back.
  dragTo(inRow(6, 0.5F), inRow(1, 0.5F));
  release(inRow(1, 0.5F));
  EXPECT_TRUE(drops.empty());
}

TEST_F(TreeViewTest, MoveTreeItemMovesASubtreeAndItsDepthsFollow) {
  // Fruit (Apple, Pear) into Vegetables, after Leek.
  ASSERT_TRUE(plum::moveTreeItem(tree, 1, 4, plum::TreeDropPlace::Inside));
  std::vector<std::pair<std::string, int>> now;
  for (const TreeItem& item : tree.get<TreeView>().items) {
    now.emplace_back(item.label, item.depth);
  }
  EXPECT_THAT(now, ElementsAre(std::pair{"Vegetables", 0}, std::pair{"Leek", 1}, std::pair{"Fruit", 1},
                               std::pair{"Apple", 2}, std::pair{"Pear", 2}, std::pair{"Bread", 0}));
  // Leek after Bread, at Bread's depth; Pear before Fruit.
  ASSERT_TRUE(plum::moveTreeItem(tree, 5, 6, plum::TreeDropPlace::After));
  ASSERT_TRUE(plum::moveTreeItem(tree, 3, 1, plum::TreeDropPlace::Before));
  now.clear();
  for (const TreeItem& item : tree.get<TreeView>().items) {
    now.emplace_back(item.label, item.depth);
  }
  EXPECT_THAT(now, ElementsAre(std::pair{"Vegetables", 0}, std::pair{"Pear", 1}, std::pair{"Fruit", 1},
                               std::pair{"Apple", 2}, std::pair{"Bread", 0}, std::pair{"Leek", 0}));
  EXPECT_FALSE(plum::moveTreeItem(tree, 4, 2, plum::TreeDropPlace::Inside)) << "not into its own subtree";
  EXPECT_FALSE(plum::moveTreeItem(tree, 99, 2, plum::TreeDropPlace::Inside));
}

TEST_F(DraggableTreeTest, OnlyADraggableTreeDragsAndShortMovesStayClicks) {
  plum::setTreeExpanded(tree, 1, true);
  tree.observe<plum::TreeItemDropped>([this](plum::TreeItemDropped& d) { drops.push_back(d); });
  frame();
  frame();
  dragTo(inRow(3, 0.5F), inRow(6, 0.5F));
  release(inRow(6, 0.5F));
  EXPECT_TRUE(drops.empty());
  EXPECT_FALSE(marker().is_valid()) << "no marker part without draggable";
  makeDraggable({});
  // Two pixels: still a click, which selects.
  dragTo(inRow(3, 0.5F), inRow(3, 0.5F) + glm::vec2{2, 0});
  release(inRow(3, 0.5F) + glm::vec2{2, 0});
  EXPECT_TRUE(drops.empty());
  EXPECT_EQ(selected(), 3U);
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

TEST_F(TreeViewTest, IconsStandBeforeTheLabelAndFollowTheItems) {
  const auto icon = [&](std::uint64_t key) {
    flecs::entity found;
    row(key).children([&](flecs::entity c) { found = c.has<plum::TreeIconPart>() && !c.has<plum::Hidden>() ? c : found; });
    return found;
  };
  EXPECT_FALSE(icon(1).is_valid());
  const float without = label(1).get<Transform2D>().position.x;
  plum::Path square;
  square.addRoundedRect({0, 0}, {16, 16}, 0);
  constexpr glm::vec4 kRed{1, 0, 0, 1};
  TreeView& view = tree.ensure<TreeView>();
  view.size = 20;
  view.icons = {{.path = square, .color = kRed}, {.path = square, .stroke = 1.6F}};
  view.items[0].icon = 0;
  view.items[3].icon = 1;
  view.items[5].icon = 7;  // there is none
  tree.modified<TreeView>();
  frame();
  frame();
  ASSERT_TRUE(icon(1).is_valid());
  EXPECT_EQ(icon(1).get<LayoutRect>().size, glm::vec2(20, 20));
  EXPECT_EQ(icon(1).get<plum::PathVisual>().path.controlBounds().second, glm::vec2(20, 20)) << "as large as the text";
  EXPECT_EQ(icon(1).get<plum::PathVisual>().fill, kRed);
  EXPECT_GE(label(1).get<Transform2D>().position.x, icon(1).get<Transform2D>().position.x + 20);
  EXPECT_GT(label(1).get<Transform2D>().position.x, without);
  ASSERT_TRUE(icon(4).get<plum::PathVisual>().stroke.has_value());
  EXPECT_FLOAT_EQ(icon(4).get<plum::PathVisual>().stroke->width, 2.0F);
  EXPECT_EQ(icon(4).get<plum::PathVisual>().stroke->color, plum::Theme::dark()[plum::ThemeColor::TextDim]);
  EXPECT_FALSE(icon(6).is_valid());

  // On the selected row in the label's color; its own again afterwards.
  tree.ensure<TreeView>().selected = 1;
  tree.modified<TreeView>();
  frame();
  EXPECT_EQ(icon(1).get<plum::PathVisual>().fill, plum::Theme::dark()[plum::ThemeColor::TextOnAccent]);
  tree.ensure<TreeView>().selected.reset();
  tree.modified<TreeView>();
  frame();
  EXPECT_EQ(icon(1).get<plum::PathVisual>().fill, kRed);

  // The theme, and an item that loses or changes its icon.
  world.set<plum::Theme>(plum::Theme::light());
  tree.ensure<TreeView>().items[0].icon = -1;
  tree.modified<TreeView>();
  frame();
  frame();
  EXPECT_EQ(icon(4).get<plum::PathVisual>().stroke->color, plum::Theme::light()[plum::ThemeColor::TextDim]);
  EXPECT_FALSE(icon(1).is_valid());
  EXPECT_EQ(label(1).get<Transform2D>().position.x, label(6).get<Transform2D>().position.x);
  tree.ensure<TreeView>().items[0].icon = 1;
  tree.modified<TreeView>();
  frame();
  EXPECT_TRUE(icon(1).get<plum::PathVisual>().stroke.has_value());
}

TEST_F(TreeViewTest, AnItemsColorIsItsLabelsUnlessItIsSelected) {
  const auto color = [&](std::uint64_t key) { return label(key).get<plum::Themed>().text; };
  EXPECT_EQ(color(1), plum::ThemeColor::Text);
  tree.ensure<TreeView>().items[0].color = plum::ThemeColor::Focus;
  tree.modified<TreeView>();
  frame();
  EXPECT_EQ(color(1), plum::ThemeColor::Focus);
  tree.ensure<TreeView>().selected = 1;
  tree.modified<TreeView>();
  frame();
  EXPECT_EQ(color(1), plum::ThemeColor::TextOnAccent);
  tree.ensure<TreeView>().items[0].color = plum::ThemeColor::TextDim;
  tree.modified<TreeView>();
  frame();
  EXPECT_EQ(color(1), plum::ThemeColor::TextOnAccent) << "readable on the selection";
  tree.ensure<TreeView>().selected.reset();
  tree.modified<TreeView>();
  frame();
  EXPECT_EQ(color(1), plum::ThemeColor::TextDim);
  tree.ensure<TreeView>().items[0].color.reset();
  tree.modified<TreeView>();
  frame();
  EXPECT_EQ(color(1), plum::ThemeColor::Text);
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

// --- Virtualization: inside a scroll container, rows only for the items in view ---

class LongTreeTest : public TreeViewTest {
 protected:
  static constexpr int kItems = 1000;

  // A tree of kItems top-level items ("Item 0"...) in a 200 px high scroll container.
  void makeLong(Transform2D placement = {}) {
    tree.parent().destruct();
    placement.position += glm::vec2{50, 50};
    scroll = plum::spawn(root, placement,
                         LayoutContainer{.direction = plum::LayoutDirection::Column, .align = plum::LayoutAlign::Stretch},
                         LayoutItem{SizeRule::fixed(300), SizeRule::fixed(200)}, plum::ScrollContainer{.smooth = false});
    std::vector<TreeItem> items;
    for (int i = 0; i < kItems; ++i) {
      items.push_back({.key = static_cast<std::uint64_t>(i + 1), .label = "Item " + std::to_string(i)});
    }
    tree = plum::spawn(scroll, TreeView{.items = std::move(items)});
    frame();
    frame();
  }
  int rowCount() {
    int n = 0;
    tree.children([&](flecs::entity c) { n += c.has<plum::TreeRow>() ? 1 : 0; });
    return n;
  }
  // The tree's own y of a row's top.
  float topOf(flecs::entity r) {
    const glm::mat3 toTree = glm::inverse(tree.get<plum::WorldTransform2D>().matrix);
    return glm::vec2{toTree * r.get<plum::WorldTransform2D>().matrix * glm::vec3{0.0F, 0.0F, 1.0F}}.y;
  }
  void scrollTo(float y) {
    scroll.ensure<plum::ScrollContainer>().offset.y = y;
    scroll.modified<plum::ScrollContainer>();
    frame();
  }

  flecs::entity scroll;
};

TEST_F(LongTreeTest, MakesRowsForTheItemsInViewAndKeepsTheFullHeight) {
  makeLong();
  const float height = row(1).get<LayoutRect>().size.y;
  ASSERT_GT(height, 0.0F);
  const int inView = static_cast<int>(std::ceil(200.0F / height));
  EXPECT_LE(rowCount(), inView + 9);  // the view and the rows kept below it
  EXPECT_GE(rowCount(), inView);
  // The scroll range is the whole list's: the rows not made are spacers of their height.
  EXPECT_FLOAT_EQ(scroll.get<plum::ScrollContainer>().content.y, kItems * height);

  scrollTo(500.0F * height);  // the middle
  EXPECT_FALSE(row(1).is_valid());
  ASSERT_TRUE(row(501).is_valid());
  EXPECT_NEAR(topOf(row(501)), 500.0F * height, 0.5F);  // where it would be without virtualization
  ASSERT_TRUE(row(508).is_valid());
  EXPECT_NEAR(topOf(row(508)), 507.0F * height, 0.5F);
  EXPECT_LE(rowCount(), inView + 18);
  EXPECT_FLOAT_EQ(scroll.get<plum::ScrollContainer>().content.y, kItems * height);

  scrollTo(1.0e6F);  // clamped to the end
  EXPECT_TRUE(row(kItems).is_valid());
  EXPECT_LE(rowCount(), inView + 18);
}

// Rows scrolled out of view are used for the items scrolled in: the number of entities
// stays the same while scrolling (within one row: a view whose edges fall between rows
// shows one more).
TEST_F(LongTreeTest, ScrollingReusesRows) {
  makeLong();
  const float height = row(1).get<LayoutRect>().size.y;
  scrollTo(100.0F * height);
  const auto entities = world.count<Transform2D>();
  for (int step = 1; step <= 20; ++step) {
    scrollTo((100.0F + (37.0F * static_cast<float>(step))) * height);
    EXPECT_LE(std::abs(world.count<Transform2D>() - entities), 3);  // a row is 3 entities
  }
  // A click on a reused row selects its new item.
  const std::uint64_t key = 100 + (37 * 20) + 3;
  ASSERT_TRUE(row(key).is_valid());
  click(center(row(key)));
  EXPECT_EQ(selected(), key);
}

// The selected row stays (focus and the Tab stop need it) when scrolled away; End selects
// the last item, whose row is made and scrolled into view.
TEST_F(LongTreeTest, TheSelectedRowStaysAndTheKeyboardReachesEveryItem) {
  makeLong();
  click(center(row(2)));
  ASSERT_EQ(focused(), row(2));
  const flecs::entity second = row(2);
  scrollTo(400.0F * second.get<LayoutRect>().size.y);
  EXPECT_EQ(row(2), second);
  EXPECT_EQ(focused(), second);
  EXPECT_NEAR(topOf(second), second.get<LayoutRect>().size.y, 0.5F);  // still in its place

  press(Key::End);
  frame();
  frame();
  EXPECT_EQ(selected(), static_cast<std::uint64_t>(kItems));
  ASSERT_TRUE(row(kItems).is_valid());
  EXPECT_EQ(focused(), row(kItems));
  const plum::ScrollContainer& view = scroll.get<plum::ScrollContainer>();
  EXPECT_FLOAT_EQ(view.offset.y, view.maxOffset().y);  // revealed
  press(Key::Up);
  frame();
  EXPECT_EQ(focused(), row(kItems - 1));
}

// A selection made from code (an inspector selecting what was clicked elsewhere) is
// scrolled into view like one made by keys: its row is made, laid out, then revealed.
TEST_F(LongTreeTest, ASelectionFromCodeIsScrolledIntoView) {
  makeLong();
  const float height = row(1).get<LayoutRect>().size.y;
  const auto selectFromCode = [this](std::uint64_t key) {
    tree.ensure<TreeView>().selected = key;
    tree.modified<TreeView>();
    frame();  // the row is made and laid out
    frame();  // revealed
  };
  selectFromCode(700);
  ASSERT_TRUE(row(700).is_valid());
  const plum::ScrollContainer& view = scroll.get<plum::ScrollContainer>();
  const float top = topOf(row(700)) - view.offset.y;  // in the container's view
  EXPECT_GE(top, -0.5F);
  EXPECT_LE(top + height, 200.0F + 0.5F);
  EXPECT_FALSE(row(1).is_valid());  // the rows around it, not the first ones
  EXPECT_EQ(focused(), flecs::entity{});  // focus stays where it was
  selectFromCode(3);  // back up: its top at the view's top
  EXPECT_NEAR(topOf(row(3)) - view.offset.y, 0.0F, 0.5F);
  EXPECT_FALSE(scroll.has<plum::ScrollIntoView>());
  EXPECT_FALSE(row(3).has<plum::ScrollIntoView>());  // done: asked once
}

TEST_F(LongTreeTest, ASelectionFromCodeIsScrolledIntoViewInATurnedList) {
  makeLong({.rotation = 0.4F, .scale = {1.5F, 1.5F}});
  tree.ensure<TreeView>().selected = 400;
  tree.modified<TreeView>();
  frame();
  frame();
  ASSERT_TRUE(row(400).is_valid());
  const float height = row(400).get<LayoutRect>().size.y;
  const float top = topOf(row(400)) - scroll.get<plum::ScrollContainer>().offset.y;
  EXPECT_GE(top, -0.5F);
  EXPECT_LE(top + height, 200.0F + 0.5F);
}

// Virtualization works in the tree's own coordinates: a turned and scaled scroll container
// gets the same rows.
TEST_F(LongTreeTest, ATurnedListMakesTheSameRows) {
  makeLong({.rotation = 0.4F, .scale = {1.5F, 1.5F}});
  const float height = row(1).get<LayoutRect>().size.y;
  scrollTo(300.0F * height);
  ASSERT_TRUE(row(301).is_valid());
  EXPECT_NEAR(topOf(row(301)), 300.0F * height, 0.5F);
  EXPECT_FALSE(row(250).is_valid());
  click(center(row(305)));
  EXPECT_EQ(selected(), 305U);
}

// Outside a scroll container every visible item has a row.
// Dragging Item 1 to the lower edge scrolls the list (turned too) as long as it is held there.
TEST_F(LongTreeTest, ADragScrollsAtTheEdgesAndDropsOnlyInView) {
  for (const Transform2D placement : {Transform2D{}, Transform2D{.position = {250, 0}, .rotation = 0.6F}}) {
    makeLong(placement);
    tree.ensure<TreeView>().draggable = true;
    tree.modified<TreeView>();
    std::vector<plum::TreeItemDropped> drops;
    tree.observe<plum::TreeItemDropped>([&](plum::TreeItemDropped& d) { drops.push_back(d); });
    frame();
    const auto inView = [&](float y) {
      return glm::vec2{scroll.get<plum::WorldTransform2D>().matrix * glm::vec3{100.0F, y, 1.0F}};
    };
    const auto hold = [&](glm::vec2 at) {
      seconds += 0.1F;
      frame({.position = at, .primaryDown = true});
    };
    const flecs::entity dragged = row(1);
    frame({.position = inView(5)});
    hold(inView(5));
    hold(inView(100));
    EXPECT_EQ(scroll.get<plum::ScrollContainer>().offset.y, 0.0F);
    hold(inView(198));
    for (int i = 0; i < 40; ++i) {
      hold(inView(198));
    }
    const float scrolled = scroll.get<plum::ScrollContainer>().offset.y;
    EXPECT_GT(scrolled, 400.0F);
    EXPECT_EQ(row(1), dragged) << "kept, though far out of view";
    hold(inView(100));
    hold(inView(100));
    EXPECT_EQ(scroll.get<plum::ScrollContainer>().offset.y, scrolled);
    release(inView(100));
    ASSERT_EQ(drops.size(), 1U);
    EXPECT_EQ(drops[0].key, 1U);
    EXPECT_GT(drops[0].target, 15U);
    // Below the list there are rows, but not to be seen: no drop there.
    seconds += 1.0F;
    hold(inView(100));
    hold(inView(150));
    release(inView(230));
    EXPECT_EQ(drops.size(), 1U);
    // Nor does the list go on scrolling for a press that is no drag.
    const float before = scroll.get<plum::ScrollContainer>().offset.y;
    seconds += 1.0F;
    hold(inView(195));
    hold(inView(195));
    release(inView(195));
    EXPECT_EQ(scroll.get<plum::ScrollContainer>().offset.y, before);
  }
}

TEST_F(DraggableTreeTest, ACollapsedItemHeldOverOpens) {
  makeDraggable({.rotation = 0.6F});
  expansions.clear();
  dragTo(inRow(2, 0.5F), inRow(4, 0.1F));  // before Vegetables: that opens nothing
  seconds += 2.0F;
  frame({.position = inRow(4, 0.1F), .primaryDown = true});
  EXPECT_TRUE(expansions.empty());
  const glm::vec2 inside = inRow(4, 0.5F);
  frame({.position = inside, .primaryDown = true});
  seconds += 0.5F;
  frame({.position = inside, .primaryDown = true});
  EXPECT_TRUE(expansions.empty());
  seconds += 0.3F;
  frame({.position = inside, .primaryDown = true});
  EXPECT_THAT(expansions, ElementsAre(4));
  frame({.position = inside, .primaryDown = true});
  frame({.position = inRow(5, 0.9F), .primaryDown = true});
  release(inRow(5, 0.9F));
  ASSERT_EQ(drops.size(), 1U);
  EXPECT_TRUE(sameDrop(drops[0], {.key = 2, .target = 5, .place = plum::TreeDropPlace::After}));
}

TEST_F(TreeViewTest, OutsideAScrollContainerEveryItemHasARow) {
  plum::setTreeExpanded(tree, 1, true);
  plum::setTreeExpanded(tree, 4, true);
  frame();
  EXPECT_EQ(shown().size(), food().size());
}

}  // namespace
