// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "access_kinds.hpp"
#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "ui_fixture.hpp"

namespace {

using plum::AccessAction;
using plum::AccessNode;
using plum::AccessRole;
using ::testing::Return;

// A screen-reader adapter that keeps the tree as AccessKit does (nodes by id, replaced
// when sent again) and checks every update: each listed child and the focus must be a
// known node (AccessKit aborts the process otherwise).
class FakeAccessibility final : public plum::IAccessibility {
 public:
  [[nodiscard]] bool active() const override { return active_; }
  [[nodiscard]] std::uint64_t activations() const override { return activations_; }
  void update(const plum::AccessTreeUpdate& changes) override {
    ++updates;
    lastSent = changes.nodes.size();
    for (const AccessNode& node : changes.nodes) {
      const auto known = tree.find(node.id);
      if (known != tree.end() && node.role == AccessRole::TreeItem) {
        EXPECT_EQ(known->second.name, node.name) << "a tree item became another one";
      }
      tree[node.id] = node;
    }
    for (const AccessNode& node : changes.nodes) {
      for (const std::uint64_t child : node.children) {
        EXPECT_TRUE(tree.contains(child)) << "unknown child " << child << " of " << plum::describeAccessNode(node);
      }
    }
    EXPECT_TRUE(tree.contains(changes.focus)) << "unknown focus " << changes.focus;
    focus = changes.focus;
  }
  [[nodiscard]] std::vector<plum::AccessActionRequest> takeActions() override { return std::exchange(actions, {}); }

  void connect() {
    active_ = true;
    ++activations_;
    tree.clear();
    tree[plum::kAccessWindowNode] = {.id = plum::kAccessWindowNode, .role = AccessRole::Window};
  }

  std::map<std::uint64_t, AccessNode> tree;
  std::vector<plum::AccessActionRequest> actions;
  std::uint64_t focus{0};
  std::size_t lastSent{0};
  int updates{0};

 private:
  bool active_{false};
  std::uint64_t activations_{0};
};

class AccessibilityTest : public plum::testing_support::UiFixture {
 protected:
  void SetUp() override {
    ON_CALL(renderer, contentScale()).WillByDefault(Return(2.0F));
    ui.setAccessibility(&access);
  }
  void frame(std::vector<plum::InputEvent> events = {}) {
    ui.update(root, {.pointer = {.inside = true}, .events = events}, renderer);
  }
  std::vector<AccessNode> tree() { return plum::buildAccessTree(root, 2.0F, ui.focus().focused()); }
  static const AccessNode& node(const std::vector<AccessNode>& nodes, flecs::entity e) {
    const auto found = std::ranges::find(nodes, e.id(), &AccessNode::id);
    if (found == nodes.end()) {
      throw std::runtime_error("no node");
    }
    return *found;
  }
  static bool has(const std::vector<AccessNode>& nodes, flecs::entity e) {
    return std::ranges::contains(nodes, e.id(), &AccessNode::id);
  }
  flecs::entity add(flecs::entity parent) { return world.entity().child_of(parent); }

  FakeAccessibility access;
  flecs::entity window = plum::makeWindow(root, {.title = "Settings"});
};

TEST_F(AccessibilityTest, WidgetsDescribeThemselvesAndTheirPartsAreNoNodes) {
  const flecs::entity label = plum::makeLabel(window, "Hello");
  const flecs::entity button = plum::makeButton(window, "Save").set<plum::Tooltip>({.text = "Saves the file"});
  const flecs::entity box = add(window).set<plum::Checkbox>({.checked = true, .label = "Sound"});
  const flecs::entity toggle = add(window).set<plum::ToggleSwitch>({.label = "Vsync"});
  const flecs::entity radio = add(window).set<plum::RadioGroup>({.options = {"Low", "High"}, .selected = 1});
  const flecs::entity slider = add(window).set<plum::Slider>({.value = 0.25F, .step = 0.05F});
  const flecs::entity number = add(window).set<plum::NumberField>({.value = 3, .min = 1, .max = 9});
  const flecs::entity progress = add(window).set<plum::ProgressBar>({.value = 0.5F});
  const flecs::entity dropdown = add(window).set<plum::Dropdown>({.options = {"PNG", "JPEG"}, .selected = 1});
  const flecs::entity field = add(window).set<plum::TextField>({.placeholder = "Name"});
  const flecs::entity pin = add(window).set<plum::TextField>({.placeholder = "PIN", .password = true});
  frame();
  frame();
  field.ensure<plum::TextField>().editor.setText("Ada");
  pin.ensure<plum::TextField>().editor.setText("1234");
  const std::vector<AccessNode> nodes = tree();

  ASSERT_EQ(nodes.front().id, plum::kAccessWindowNode);
  EXPECT_EQ(nodes.front().scale, 2.0F);
  EXPECT_EQ(nodes.front().children, std::vector<std::uint64_t>{window.id()});
  EXPECT_EQ(node(nodes, window).role, AccessRole::Group);
  EXPECT_EQ(node(nodes, window).name, "Settings");
  EXPECT_EQ(plum::describeAccessNode(node(nodes, label)), "Label \"Hello\"");
  EXPECT_EQ(plum::describeAccessNode(node(nodes, button)), "Button \"Save\"");
  EXPECT_EQ(node(nodes, button).description, "Saves the file");
  EXPECT_TRUE(node(nodes, button).children.empty());  // its label is part of it
  EXPECT_EQ(plum::describeAccessNode(node(nodes, box)), "CheckBox \"Sound\" checked");
  EXPECT_TRUE(node(nodes, box).children.empty());
  EXPECT_EQ(plum::describeAccessNode(node(nodes, toggle)), "Switch \"Vsync\" unchecked");
  ASSERT_EQ(node(nodes, radio).children.size(), 2U);
  const AccessNode& high = *std::ranges::find(nodes, node(nodes, radio).children[1], &AccessNode::id);
  EXPECT_EQ(plum::describeAccessNode(high), "RadioButton \"High\" checked");
  EXPECT_EQ(plum::describeAccessNode(node(nodes, slider)), "Slider = 0.25");
  EXPECT_EQ(node(nodes, slider).step, 0.05F);
  EXPECT_EQ(plum::describeAccessNode(node(nodes, number)), "SpinButton = 3");
  EXPECT_EQ(node(nodes, number).maximum, 9.0);
  EXPECT_TRUE(node(nodes, number).children.empty());  // its field and buttons are parts
  EXPECT_EQ(plum::describeAccessNode(node(nodes, progress)), "ProgressIndicator = 0.5");
  EXPECT_EQ(plum::describeAccessNode(node(nodes, dropdown)), "ComboBox = \"JPEG\" collapsed");
  EXPECT_EQ(plum::describeAccessNode(node(nodes, field)), "TextInput = \"Ada\"");
  EXPECT_EQ(node(nodes, field).placeholder, "Name");
  EXPECT_EQ(plum::describeAccessNode(node(nodes, pin)), "PasswordInput");  // no value
  EXPECT_TRUE(std::ranges::contains(node(nodes, slider).actions, AccessAction::Increment));
  EXPECT_TRUE(std::ranges::contains(node(nodes, box).actions, AccessAction::Focus));
}

TEST_F(AccessibilityTest, AppsDescribeHideOrRenameEntitiesAndHiddenSubtreesAreLeftOut) {
  const flecs::entity image = add(window).set<plum::BoxVisual>({.size = {20, 20}})
      .set<plum::Accessible>({.role = AccessRole::Image, .name = "Logo"});
  const flecs::entity decoration = plum::makeLabel(window, "***").set<plum::Accessible>({.hidden = true});
  const flecs::entity close = plum::makeButton(window, "×").set<plum::Accessible>({.name = "Close"});
  const flecs::entity hidden = plum::makeLabel(window, "Secret").add<plum::Hidden>();
  frame();
  const std::vector<AccessNode> nodes = tree();
  EXPECT_EQ(plum::describeAccessNode(node(nodes, image)), "Image \"Logo\"");
  EXPECT_EQ(plum::describeAccessNode(node(nodes, close)), "Button \"Close\"");
  EXPECT_FALSE(has(nodes, decoration));
  EXPECT_FALSE(has(nodes, hidden));
}

TEST_F(AccessibilityTest, TabsAreATabListWithSelectedTabsAndPanels) {
  const flecs::entity tabs = add(window).set<plum::Tabs>({.labels = {"One", "Two"}, .selected = 1});
  add(tabs).set<plum::LayoutContainer>({});
  const flecs::entity second = add(tabs).set<plum::LayoutContainer>({});
  plum::makeLabel(second, "Page two");
  frame();
  frame();
  const std::vector<AccessNode> nodes = tree();
  const auto bar = std::ranges::find(nodes, AccessRole::TabList, &AccessNode::role);
  ASSERT_NE(bar, nodes.end());
  ASSERT_EQ(bar->children.size(), 2U);
  const AccessNode& two = *std::ranges::find(nodes, bar->children[1], &AccessNode::id);
  EXPECT_EQ(plum::describeAccessNode(two), "Tab \"Two\" selected");
  EXPECT_EQ(node(nodes, second).role, AccessRole::TabPanel);
  EXPECT_EQ(node(nodes, second).children.size(), 1U);
}

TEST_F(AccessibilityTest, OpenPopupsAreChildrenOfTheirOwner) {
  const flecs::entity dropdown = add(window).set<plum::Dropdown>({.options = {"A", "B"}, .selected = 0});
  window.set<plum::ContextMenu>({.items = {{.label = "Sound", .checked = true},
                                         {.separator = true},
                                         {.label = "\xE2\x9C\x93", .enabled = false},  // a check mark as its text
                                         {.label = "More", .submenu = {{.label = "Inner"}}}}});
  frame();
  dropdown.ensure<plum::Dropdown>().open = true;
  dropdown.modified<plum::Dropdown>();
  plum::openContextMenu(window, {10, 10});
  frame();
  const std::vector<AccessNode> nodes = tree();
  const AccessNode& combo = node(nodes, dropdown);
  EXPECT_EQ(combo.expanded, true);
  ASSERT_EQ(combo.children.size(), 1U);
  const AccessNode& list = *std::ranges::find(nodes, combo.children[0], &AccessNode::id);
  EXPECT_EQ(list.role, AccessRole::ListBox);
  ASSERT_EQ(list.children.size(), 2U);
  EXPECT_EQ(plum::describeAccessNode(*std::ranges::find(nodes, list.children[0], &AccessNode::id)),
            "ListBoxOption \"A\" selected");
  const auto menu = std::ranges::find(nodes, AccessRole::Menu, &AccessNode::role);
  ASSERT_NE(menu, nodes.end());
  EXPECT_TRUE(std::ranges::contains(node(nodes, window).children, menu->id));
  ASSERT_EQ(menu->children.size(), 3U);  // without the separator
  const auto item = [&](std::size_t i) { return *std::ranges::find(nodes, menu->children[i], &AccessNode::id); };
  EXPECT_EQ(plum::describeAccessNode(item(0)), "MenuItemCheckBox \"Sound\" checked");
  EXPECT_EQ(item(1).role, AccessRole::MenuItem);
  EXPECT_TRUE(item(1).disabled);
  EXPECT_EQ(item(1).expanded, std::nullopt);
  EXPECT_EQ(item(2).name, "More");
  EXPECT_EQ(item(2).expanded, false);
}

TEST_F(AccessibilityTest, AMenuBarSaysWhichMenuIsOpen) {
  const flecs::entity bar = add(window).set<plum::MenuBar>(
      {.menus = {{.label = "File", .submenu = {{.label = "Recent", .submenu = {{.label = "a.txt"}}}}},
                 {.label = "View", .enabled = false, .submenu = {{.label = "Grid"}}}}});
  frame();
  frame();
  std::vector<AccessNode> nodes = tree();
  EXPECT_EQ(node(nodes, bar).role, AccessRole::MenuBar);
  ASSERT_EQ(node(nodes, bar).children.size(), 2U);
  const flecs::entity file = bar.get<plum::MenuBar>().titles[0];
  const flecs::entity view = bar.get<plum::MenuBar>().titles[1];
  EXPECT_EQ(node(nodes, file).role, AccessRole::MenuItem);
  EXPECT_EQ(node(nodes, file).name, "File");
  EXPECT_EQ(node(nodes, file).expanded, false);
  EXPECT_FALSE(node(nodes, file).disabled);
  EXPECT_TRUE(node(nodes, view).disabled);

  file.emit<plum::Click>(plum::Click{});  // as a screen reader presses it
  frame();
  frame();
  file.ensure<plum::ContextMenu>().submenus = {{.item = 0}};
  file.modified<plum::ContextMenu>();
  frame();
  nodes = tree();
  EXPECT_EQ(node(nodes, file).expanded, true);
  ASSERT_FALSE(node(nodes, file).children.empty());
  const AccessNode& menu = *std::ranges::find(nodes, node(nodes, file).children[0], &AccessNode::id);
  EXPECT_EQ(menu.role, AccessRole::Menu);
  EXPECT_EQ(std::ranges::find(nodes, menu.children[0], &AccessNode::id)->expanded, true);
}

TEST_F(AccessibilityTest, BoundsAreWindowCoordinatesOfTheLaidOutRect) {
  window.ensure<plum::Transform2D>().position = {100, 50};
  const flecs::entity box = add(window).set<plum::BoxVisual>({})
      .set<plum::LayoutItem>({plum::SizeRule::fixed(40), plum::SizeRule::fixed(20)})
      .set<plum::Accessible>({.role = AccessRole::Image, .name = "Box"});
  frame();
  const std::vector<AccessNode> nodes = tree();
  const AccessNode& n = node(nodes, box);
  const glm::vec2 origin{box.get<plum::WorldTransform2D>().matrix[2]};
  EXPECT_EQ(n.min, origin);
  EXPECT_EQ(n.max, origin + glm::vec2(40, 20));
  EXPECT_GE(origin.x, 100.0F);
}

TEST_F(AccessibilityTest, NothingIsBuiltUntilAScreenReaderConnectsThenOnlyChangesAreSent) {
  const flecs::entity box = add(window).set<plum::Checkbox>({.label = "Sound"});
  frame();
  EXPECT_EQ(access.updates, 0);
  access.connect();
  frame();
  EXPECT_EQ(access.updates, 1);
  EXPECT_TRUE(access.tree.contains(box.id()));
  EXPECT_EQ(access.lastSent, tree().size());  // everything once
  frame();
  EXPECT_EQ(access.lastSent, 0U);  // nothing changed
  ui.focus().focus(box);
  frame({plum::KeyEvent{.key = plum::Key::Space, .action = plum::KeyAction::Press}});
  EXPECT_EQ(access.lastSent, 1U);  // the checkbox, now checked
  EXPECT_EQ(access.tree[box.id()].checked, true);
  EXPECT_EQ(access.focus, box.id());
  // A new label: its parent comes again with the new child list.
  plum::makeLabel(window, "New");
  frame();
  EXPECT_EQ(access.lastSent, 2U);
  // Deleted: the parent's list no longer names it.
  box.destruct();
  frame();
  EXPECT_FALSE(std::ranges::contains(access.tree[window.id()].children, box.id()));
  // A new connection gets the whole tree again.
  access.connect();
  frame();
  EXPECT_EQ(access.lastSent, tree().size());
}

TEST_F(AccessibilityTest, EveryUpdateIsConsistentWhilePopupsOpenAndClose) {
  const flecs::entity dropdown = add(window).set<plum::Dropdown>({.options = {"A", "B", "C"}});
  access.connect();
  for (int round = 0; round < 3; ++round) {
    frame();
    dropdown.ensure<plum::Dropdown>().open = true;
    dropdown.modified<plum::Dropdown>();
    frame();
    ui.focus().focus(dropdown);
    frame({plum::KeyEvent{.key = plum::Key::Escape, .action = plum::KeyAction::Press}});
    frame();
  }
  EXPECT_FALSE(dropdown.get<plum::Dropdown>().open);
}

TEST_F(AccessibilityTest, RequestsActLikeTheUsersInput) {
  const flecs::entity box = add(window).set<plum::Checkbox>({.label = "Sound"});
  const flecs::entity slider = add(window).set<plum::Slider>({.value = 0.5F, .step = 0.1F});
  const flecs::entity field = add(window).set<plum::TextField>({});
  float changed = -1.0F;
  slider.observe<plum::ValueChanged>([&](plum::ValueChanged& e) { changed = e.value; });
  int edits = 0;
  field.observe<plum::TextChanged>([&] { ++edits; });
  frame();
  frame();
  access.connect();
  access.actions = {{.action = AccessAction::Click, .target = box.id()},
                    {.action = AccessAction::Increment, .target = slider.id()},
                    {.action = AccessAction::SetValue, .target = field.id(), .text = "Ada"},
                    {.action = AccessAction::Focus, .target = field.id()},
                    {.action = AccessAction::Click, .target = 987654321}};  // gone: ignored
  frame();
  EXPECT_TRUE(box.get<plum::Checkbox>().checked);
  EXPECT_NEAR(slider.get<plum::Slider>().value, 0.6F, 1e-5F);
  EXPECT_NEAR(changed, 0.6F, 1e-5F);
  EXPECT_EQ(field.get<plum::TextField>().editor.text(), "Ada");
  EXPECT_EQ(edits, 1);
  EXPECT_EQ(ui.focus().focused(), field);
  EXPECT_EQ(access.tree[box.id()].checked, true);  // and the screen reader hears it at once
}

TEST_F(AccessibilityTest, DividersAreSplittersThatMoveInPercentOfTheirTwoPanes) {
  const flecs::entity split = add(window).set<plum::SplitPane>({.ratios = {1, 3}, .minPane = 40, .divider = 6});
  split.set<plum::LayoutItem>({plum::SizeRule::fixed(406), plum::SizeRule::fixed(100)});
  add(split).set<plum::Transform2D>({});
  add(split).set<plum::Transform2D>({});
  frame();
  frame();
  access.connect();
  frame();
  flecs::entity divider;
  split.children([&](flecs::entity c) {
    if (c.has<plum::SplitDivider>()) {
      divider = c;
    }
  });
  const AccessNode node = access.tree[divider.id()];
  EXPECT_EQ(plum::describeAccessNode(node), "Splitter = 25");
  EXPECT_EQ(node.minimum, 10.0);
  EXPECT_EQ(node.maximum, 90.0);
  EXPECT_EQ(node.vertical, true);  // the panes stand side by side: an upright line
  EXPECT_TRUE(std::ranges::contains(node.actions, AccessAction::Focus));
  int moves = 0;
  split.observe<plum::SplitResized>([&](plum::SplitResized&) { ++moves; });
  access.actions = {{.action = AccessAction::Increment, .target = divider.id()}};
  frame();
  frame();
  EXPECT_EQ(access.tree[divider.id()].number, 29.0);  // 16 of 400 px, as an arrow key
  access.actions = {{.action = AccessAction::SetValue, .target = divider.id(), .number = 99.0}};
  frame();
  frame();
  EXPECT_EQ(access.tree[divider.id()].number, 90.0);  // not past the other pane's minimum
  EXPECT_EQ(moves, 2);
}

TEST_F(AccessibilityTest, RequestsBehindAModalAreIgnored) {
  const flecs::entity box = add(window).set<plum::Checkbox>({.label = "Sound"});
  const flecs::entity dialog = plum::makeWindow(root, {.title = "Sure?"});
  dialog.set<plum::Modal>({});
  plum::makeButton(dialog, "OK");
  frame();
  access.connect();
  access.actions = {{.action = AccessAction::Click, .target = box.id()}};
  frame();
  EXPECT_FALSE(box.get<plum::Checkbox>().checked);
  EXPECT_TRUE(access.tree[dialog.id()].modal);
  EXPECT_EQ(access.tree[dialog.id()].role, AccessRole::Dialog);
}

std::string place(const AccessNode& node) {
  return node.name + " " + std::to_string(node.setPosition.value_or(-1)) + "/" + std::to_string(node.setSize.value_or(-1));
}

TEST_F(AccessibilityTest, TreeItemsSayWhereTheyStandAmongTheirSiblings) {
  add(window).set<plum::TreeView>({.items = {{.key = 1, .label = "Fruit"},
                                             {.key = 2, .label = "Apple", .depth = 1},
                                             {.key = 3, .label = "Seed", .depth = 2},
                                             {.key = 4, .label = "Pear", .depth = 1},
                                             {.key = 5, .label = "Vegetables"},
                                             {.key = 6, .label = "Leek", .depth = 1},
                                             {.key = 7, .label = "Bread"}},
                                   .expanded = {1, 2}});
  frame();
  std::vector<std::string> places;
  for (const AccessNode& n : tree()) {
    if (n.role == AccessRole::TreeItem) {
      places.push_back(place(n));
    }
  }
  // Leek is hidden: no row, no node.
  EXPECT_EQ(places, (std::vector<std::string>{"Fruit 1/3", "Apple 1/2", "Seed 1/1", "Pear 2/2", "Vegetables 2/3", "Bread 3/3"}));
}

// A list of 1000 names with rows only for those in view, for the readers.
TEST_F(AccessibilityTest, AListViewTellsPlacesAmongAllItemsAndWhatIsSelected) {
  const plum::State<std::vector<int>> items;
  items.mutate([](std::vector<int>& v) {
    for (int i = 0; i < 1000; ++i) {
      v.push_back(i);
    }
  });
  const flecs::entity list =
      plum::spawn(root, plum::Transform2D{}, plum::LayoutContainer{.direction = plum::LayoutDirection::Column},
                  plum::LayoutItem{plum::SizeRule::fixed(300), plum::SizeRule::fixed(200)},
                  plum::ScrollContainer{.smooth = false}, plum::ListView{.rowHeight = 20.0F});
  const auto makeRow = [](flecs::entity rows, const plum::State<int>& item) {
    const flecs::entity row = plum::spawn(rows, plum::LayoutContainer{});
    plum::makeLabel(row, "Name " + std::to_string(item.peek() + 1));
    if (item.peek() == 1) {
      plum::makeButton(row, "Call");
    }
    return row;
  };
  plum::bindList(list, items, [](int i) { return i; }, makeRow);
  frame();
  const auto nodeOf = [&](int i) { return access.tree[plum::listRow(list, static_cast<std::uint64_t>(i)).id()]; };
  access.connect();
  frame();
  EXPECT_EQ(nodeOf(0).role, AccessRole::ListItem);
  EXPECT_EQ(place(nodeOf(0)), "Name 1 1/1000");
  EXPECT_FALSE(nodeOf(0).selected.has_value());
  EXPECT_FALSE(nodeOf(1).children.empty()) << "the button in it is a node of its own";

  list.ensure<plum::ListView>().selection = {.mode = plum::SelectionMode::Multiple, .keys = {500}, .current = 500};
  list.modified<plum::ListView>();
  frame();
  frame();
  EXPECT_EQ(nodeOf(500).role, AccessRole::ListBoxOption);
  EXPECT_EQ(place(nodeOf(500)), "Name 501 501/1000");
  EXPECT_EQ(nodeOf(500).selected, true);
  EXPECT_EQ(nodeOf(499).selected, false);
  bool found = false;
  for (const AccessNode& n : tree()) {
    if (n.role == AccessRole::ListBox) {
      found = true;
      EXPECT_TRUE(n.multiselectable);
      EXPECT_EQ(n.setSize, 1000);
    }
  }
  EXPECT_TRUE(found);
  // The reader's click selects.
  access.actions = {{.action = AccessAction::Click, .target = plum::listRow(list, 499).id()}};
  frame();
  EXPECT_EQ(list.get<plum::ListView>().selection.keys, std::vector<std::uint64_t>{499});
}

// A tree of 1000 items in a list 200 px high, with rows only for those in view.
class LongAccessTreeTest : public AccessibilityTest {
 protected:
  void SetUp() override {
    AccessibilityTest::SetUp();
    scroll = plum::spawn(root, plum::Transform2D{}, plum::LayoutContainer{.direction = plum::LayoutDirection::Column},
                         plum::LayoutItem{plum::SizeRule::fixed(300), plum::SizeRule::fixed(200)},
                         plum::ScrollContainer{.smooth = false});
    plum::TreeView view;
    for (int i = 0; i < 1000; ++i) {
      view.items.push_back({.key = static_cast<std::uint64_t>(i + 1), .label = "Item " + std::to_string(i + 1)});
    }
    items = plum::spawn(scroll, view, plum::LayoutContainer{.direction = plum::LayoutDirection::Column, .gap = 20});
    frame();
    frame();
  }
  void scrollTo(float y) {
    scroll.ensure<plum::ScrollContainer>().offset.y = y;
    scroll.modified<plum::ScrollContainer>();
    frame();
  }
  std::vector<flecs::entity> rows() {
    std::vector<flecs::entity> found;
    items.children([&](flecs::entity child) {
      if (child.has<plum::TreeRow>()) {
        found.push_back(child);
      }
    });
    return found;
  }
  flecs::entity scroll;
  flecs::entity items;
};

TEST_F(LongAccessTreeTest, RowsKnowTheirPlaceAmongAllItemsAlsoThoseWithoutARow) {
  scrollTo(8000.0F);
  const std::vector<AccessNode> nodes = tree();
  ASSERT_LT(rows().size(), 100U);
  for (const flecs::entity row : rows()) {
    const auto key = static_cast<int>(row.get<plum::TreeRow>().key);
    const AccessNode n = node(nodes, row);
    EXPECT_EQ(n.name, "Item " + std::to_string(key));
    EXPECT_EQ(n.setPosition, key);
    EXPECT_EQ(n.setSize, 1000);
  }
}

// The adapter above fails when a known tree item comes back with another name.
TEST_F(LongAccessTreeTest, ANodeNeverBecomesAnotherItemWhileAScreenReaderListens) {
  const std::vector<flecs::entity> before = rows();
  scrollTo(4000.0F);
  EXPECT_TRUE(before.front().is_alive()) << "nobody listens: rows are used again";
  access.connect();
  frame();
  const flecs::entity gone = rows().front();
  int clicks = 0;
  items.observe<plum::TreeSelectionChanged>([&](plum::TreeSelectionChanged&) { ++clicks; });
  for (int i = 1; i <= 20; ++i) {
    scrollTo(4000.0F + (static_cast<float>(i) * 370.0F));
  }
  EXPECT_LT(rows().size(), 100U);
  ASSERT_FALSE(gone.is_alive());
  // Asked for an item that scrolled away since: nothing else is clicked in its place.
  access.actions = {{.action = AccessAction::Click, .target = gone.id()}};
  frame();
  EXPECT_EQ(clicks, 0);
}

TEST_F(AccessibilityTest, OnlyWhatTheApplicationMarksIsALiveRegion) {
  const flecs::entity plain = plum::makeLabel(window, "Text");
  const flecs::entity progress = add(window).set<plum::ProgressBar>({.value = 0.5F});
  const flecs::entity status = plum::makeLabel(window, "Ready").set<plum::Accessible>({.live = plum::AccessLive::Polite});
  // Around texts, on an entity that is no node by itself: it becomes one.
  const flecs::entity log = plum::spawn(window, plum::LayoutContainer{}, plum::Accessible{.live = plum::AccessLive::Assertive});
  const flecs::entity line = plum::makeLabel(log, "Disk full");
  frame();
  const std::vector<AccessNode> nodes = tree();
  EXPECT_EQ(node(nodes, plain).live, plum::AccessLive::Off);
  EXPECT_EQ(node(nodes, progress).live, plum::AccessLive::Off);
  EXPECT_EQ(node(nodes, status).live, plum::AccessLive::Polite);
  EXPECT_EQ(node(nodes, status).role, AccessRole::Label);
  EXPECT_EQ(node(nodes, log).live, plum::AccessLive::Assertive);
  EXPECT_EQ(node(nodes, log).role, AccessRole::Group);
  EXPECT_EQ(node(nodes, log).children, std::vector<std::uint64_t>{line.id()});
}

TEST_F(AccessibilityTest, TheLiveSettingIsAFieldForToolsAndTemplates) {
  const flecs::entity card = plum::makeTemplate(world, "Card", plum::TextVisual{.text = "Ready"}, plum::Accessible{});
  const flecs::entity made = plum::instantiate(window, card);
  ASSERT_TRUE(plum::writeField<plum::Accessible>(card, "live", "\"Polite\""));
  frame();
  EXPECT_EQ(made.get<plum::Accessible>().live, plum::AccessLive::Polite);
  EXPECT_EQ(plum::readField<plum::Accessible>(made, "live"), "\"Polite\"");
}

TEST_F(AccessibilityTest, TheWindowsNodeIsNamedByItsTitleInEveryUpdate) {
  access.connect();
  frame();
  const AccessNode& sent = access.tree[plum::kAccessWindowNode];
  EXPECT_EQ(plum::accessNodeName(sent, "Editor"), "Editor");
  EXPECT_EQ(plum::accessNodeName({.id = 5}, "Editor"), "") << "only the window";
  EXPECT_EQ(plum::accessNodeName({.id = plum::kAccessWindowNode, .name = "Own"}, "Editor"), "Own");
}

TEST_F(AccessibilityTest, APageThatIsAWidgetIsThatWidget) {
  const flecs::entity tabs = add(window).set<plum::Tabs>({.labels = {"Files", "Text"}, .selected = 0});
  const flecs::entity files = add(tabs).set<plum::TreeView>({.items = {{.key = 1, .label = "src"}}});
  frame();
  frame();
  EXPECT_EQ(node(tree(), files).role, AccessRole::Tree);
}

// --- Kinds added from outside (access_kinds.hpp) ---

struct Gauge {
  int steps{0};
};
struct Decoration {};
struct Balloon {
  flecs::entity owner;
};

TEST_F(AccessibilityTest, AnAddedKindDescribesItsEntitiesAndTakesTheirRequests) {
  using plum::detail::AccessBuild;
  const plum::detail::AccessKind gauge{
      .matches = plum::detail::isAccessKind<Gauge>,
      .describe = [](flecs::entity e, AccessBuild&) -> std::optional<plum::detail::AccessDescription> {
        return plum::detail::accessPressed(e, AccessRole::Slider, "Gauge " + std::to_string(e.get<Gauge>().steps));
      },
      .act = [](flecs::entity e, const plum::AccessActionRequest& request) {
        if (request.action != AccessAction::Increment) {
          return false;
        }
        ++e.ensure<Gauge>().steps;
        return true; }};
  plum::detail::addAccessKind(world, gauge);
  plum::detail::addAccessKind(world, gauge);  // once is enough
  plum::detail::addAccessKind(world, {.matches = plum::detail::isAccessKind<Decoration>});
  plum::detail::addAccessKind(world, {.matches = plum::detail::isAccessKind<Balloon>,
                                      .describe = [](flecs::entity e, AccessBuild&) { return std::optional{plum::detail::accessGroup(e, AccessRole::Dialog)}; },
                                      .owner = [](flecs::entity e) { return e.get<Balloon>().owner; }});
  const flecs::entity e = add(window).set<Gauge>({});
  const flecs::entity decoration = add(window).add<Decoration>();
  const flecs::entity inside = plum::makeLabel(decoration, "* * *");
  const flecs::entity balloon = add(root).set<Balloon>({.owner = e});
  int clicks = 0;
  e.observe<plum::Click>([&](plum::Click&) { ++clicks; });
  frame();
  access.connect();
  access.actions = {{.action = AccessAction::Increment, .target = e.id()}, {.action = AccessAction::Click, .target = e.id()}};
  frame();
  EXPECT_EQ(access.tree[e.id()].name, "Gauge 1");
  EXPECT_EQ(clicks, 1) << "what a kind does not take is done as usual";
  EXPECT_FALSE(has(tree(), decoration));
  EXPECT_FALSE(has(tree(), inside));
  EXPECT_EQ(access.tree[e.id()].children, std::vector<std::uint64_t>{balloon.id()});
}

}  // namespace
