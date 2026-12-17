#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "engine/ecs/accessibility.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/modal.hpp"
#include "engine/ecs/text_field.hpp"
#include "engine/ecs/ui.hpp"
#include "engine/ecs/widgets.hpp"
#include "mocks.hpp"

namespace {

using engine::AccessAction;
using engine::AccessNode;
using engine::AccessRole;
using ::testing::NiceMock;
using ::testing::Return;

// A screen-reader adapter that keeps the tree as AccessKit does (nodes by id, replaced
// when sent again) and checks every update: each listed child and the focus must be a
// known node (AccessKit aborts the process otherwise).
class FakeAccessibility final : public engine::IAccessibility {
 public:
  [[nodiscard]] bool active() const override { return active_; }
  [[nodiscard]] std::uint64_t activations() const override { return activations_; }
  void update(const engine::AccessTreeUpdate& changes) override {
    ++updates;
    lastSent = changes.nodes.size();
    for (const AccessNode& node : changes.nodes) {
      tree[node.id] = node;
    }
    for (const AccessNode& node : changes.nodes) {
      for (const std::uint64_t child : node.children) {
        EXPECT_TRUE(tree.contains(child)) << "unknown child " << child << " of " << engine::describeAccessNode(node);
      }
    }
    EXPECT_TRUE(tree.contains(changes.focus)) << "unknown focus " << changes.focus;
    focus = changes.focus;
  }
  [[nodiscard]] std::vector<engine::AccessActionRequest> takeActions() override { return std::exchange(actions, {}); }

  void connect() {
    active_ = true;
    ++activations_;
    tree.clear();
    tree[engine::kAccessWindowNode] = {.id = engine::kAccessWindowNode, .role = AccessRole::Window};
  }

  std::map<std::uint64_t, AccessNode> tree;
  std::vector<engine::AccessActionRequest> actions;
  std::uint64_t focus{0};
  std::size_t lastSent{0};
  int updates{0};

 private:
  bool active_{false};
  std::uint64_t activations_{0};
};

class AccessibilityTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
    ON_CALL(renderer, contentScale()).WillByDefault(Return(2.0F));
    ui.setAccessibility(&access);
  }
  void frame(std::vector<engine::InputEvent> events = {}) {
    ui.update(root, {.pointer = {.inside = true}, .events = events}, renderer);
  }
  std::vector<AccessNode> tree() { return engine::buildAccessTree(root, 2.0F, ui.focus().focused()); }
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

  flecs::world world;
  engine::UiSystem ui{world};
  NiceMock<engine::testing_support::MockRenderer> renderer;
  FakeAccessibility access;
  flecs::entity root = world.entity().set<engine::Transform2D>({});
  flecs::entity window = engine::makeWindow(root, {.title = "Settings"});
};

TEST_F(AccessibilityTest, WidgetsDescribeThemselvesAndTheirPartsAreNoNodes) {
  const flecs::entity label = engine::makeLabel(window, "Hello");
  const flecs::entity button = engine::makeButton(window, "Save").set<engine::Tooltip>({.text = "Saves the file"});
  const flecs::entity box = add(window).set<engine::Checkbox>({.checked = true, .label = "Sound"});
  const flecs::entity toggle = add(window).set<engine::ToggleSwitch>({.label = "Vsync"});
  const flecs::entity radio = add(window).set<engine::RadioGroup>({.options = {"Low", "High"}, .selected = 1});
  const flecs::entity slider = add(window).set<engine::Slider>({.value = 0.25F, .step = 0.05F});
  const flecs::entity number = add(window).set<engine::NumberField>({.value = 3, .min = 1, .max = 9});
  const flecs::entity progress = add(window).set<engine::ProgressBar>({.value = 0.5F});
  const flecs::entity dropdown = add(window).set<engine::Dropdown>({.options = {"PNG", "JPEG"}, .selected = 1});
  const flecs::entity field = add(window).set<engine::TextField>({.placeholder = "Name"});
  const flecs::entity pin = add(window).set<engine::TextField>({.placeholder = "PIN", .password = true});
  frame();
  frame();
  field.ensure<engine::TextField>().editor.setText("Ada");
  pin.ensure<engine::TextField>().editor.setText("1234");
  const std::vector<AccessNode> nodes = tree();

  ASSERT_EQ(nodes.front().id, engine::kAccessWindowNode);
  EXPECT_EQ(nodes.front().scale, 2.0F);
  EXPECT_EQ(nodes.front().children, std::vector<std::uint64_t>{window.id()});
  EXPECT_EQ(node(nodes, window).role, AccessRole::Group);
  EXPECT_EQ(node(nodes, window).name, "Settings");
  EXPECT_EQ(engine::describeAccessNode(node(nodes, label)), "Label \"Hello\"");
  EXPECT_EQ(engine::describeAccessNode(node(nodes, button)), "Button \"Save\"");
  EXPECT_EQ(node(nodes, button).description, "Saves the file");
  EXPECT_TRUE(node(nodes, button).children.empty());  // its label is part of it
  EXPECT_EQ(engine::describeAccessNode(node(nodes, box)), "CheckBox \"Sound\" checked");
  EXPECT_TRUE(node(nodes, box).children.empty());
  EXPECT_EQ(engine::describeAccessNode(node(nodes, toggle)), "Switch \"Vsync\" unchecked");
  ASSERT_EQ(node(nodes, radio).children.size(), 2U);
  const AccessNode& high = *std::ranges::find(nodes, node(nodes, radio).children[1], &AccessNode::id);
  EXPECT_EQ(engine::describeAccessNode(high), "RadioButton \"High\" checked");
  EXPECT_EQ(engine::describeAccessNode(node(nodes, slider)), "Slider = 0.25");
  EXPECT_EQ(node(nodes, slider).step, 0.05F);
  EXPECT_EQ(engine::describeAccessNode(node(nodes, number)), "SpinButton = 3");
  EXPECT_EQ(node(nodes, number).maximum, 9.0);
  EXPECT_TRUE(node(nodes, number).children.empty());  // its field and buttons are parts
  EXPECT_EQ(engine::describeAccessNode(node(nodes, progress)), "ProgressIndicator = 0.5");
  EXPECT_EQ(engine::describeAccessNode(node(nodes, dropdown)), "ComboBox = \"JPEG\" collapsed");
  EXPECT_EQ(engine::describeAccessNode(node(nodes, field)), "TextInput = \"Ada\"");
  EXPECT_EQ(node(nodes, field).placeholder, "Name");
  EXPECT_EQ(engine::describeAccessNode(node(nodes, pin)), "PasswordInput");  // no value
  EXPECT_TRUE(std::ranges::contains(node(nodes, slider).actions, AccessAction::Increment));
  EXPECT_TRUE(std::ranges::contains(node(nodes, box).actions, AccessAction::Focus));
}

TEST_F(AccessibilityTest, AppsDescribeHideOrRenameEntitiesAndHiddenSubtreesAreLeftOut) {
  const flecs::entity image = add(window).set<engine::BoxVisual>({.size = {20, 20}})
      .set<engine::Accessible>({.role = AccessRole::Image, .name = "Logo"});
  const flecs::entity decoration = engine::makeLabel(window, "***").set<engine::Accessible>({.hidden = true});
  const flecs::entity close = engine::makeButton(window, "×").set<engine::Accessible>({.name = "Close"});
  const flecs::entity hidden = engine::makeLabel(window, "Secret").add<engine::Hidden>();
  frame();
  const std::vector<AccessNode> nodes = tree();
  EXPECT_EQ(engine::describeAccessNode(node(nodes, image)), "Image \"Logo\"");
  EXPECT_EQ(engine::describeAccessNode(node(nodes, close)), "Button \"Close\"");
  EXPECT_FALSE(has(nodes, decoration));
  EXPECT_FALSE(has(nodes, hidden));
}

TEST_F(AccessibilityTest, TabsAreATabListWithSelectedTabsAndPanels) {
  const flecs::entity tabs = add(window).set<engine::Tabs>({.labels = {"One", "Two"}, .selected = 1});
  add(tabs).set<engine::LayoutContainer>({});
  const flecs::entity second = add(tabs).set<engine::LayoutContainer>({});
  engine::makeLabel(second, "Page two");
  frame();
  frame();
  const std::vector<AccessNode> nodes = tree();
  const auto bar = std::ranges::find(nodes, AccessRole::TabList, &AccessNode::role);
  ASSERT_NE(bar, nodes.end());
  ASSERT_EQ(bar->children.size(), 2U);
  const AccessNode& two = *std::ranges::find(nodes, bar->children[1], &AccessNode::id);
  EXPECT_EQ(engine::describeAccessNode(two), "Tab \"Two\" selected");
  EXPECT_EQ(node(nodes, second).role, AccessRole::TabPanel);
  EXPECT_EQ(node(nodes, second).children.size(), 1U);
}

TEST_F(AccessibilityTest, OpenPopupsAreChildrenOfTheirOwner) {
  const flecs::entity dropdown = add(window).set<engine::Dropdown>({.options = {"A", "B"}, .selected = 0});
  window.set<engine::ContextMenu>({.items = {{.label = "Sound", .checked = true}, {.label = "Quit"}}});
  frame();
  dropdown.ensure<engine::Dropdown>().open = true;
  dropdown.modified<engine::Dropdown>();
  engine::openContextMenu(window, {10, 10});
  frame();
  const std::vector<AccessNode> nodes = tree();
  const AccessNode& combo = node(nodes, dropdown);
  EXPECT_EQ(combo.expanded, true);
  ASSERT_EQ(combo.children.size(), 1U);
  const AccessNode& list = *std::ranges::find(nodes, combo.children[0], &AccessNode::id);
  EXPECT_EQ(list.role, AccessRole::ListBox);
  ASSERT_EQ(list.children.size(), 2U);
  EXPECT_EQ(engine::describeAccessNode(*std::ranges::find(nodes, list.children[0], &AccessNode::id)),
            "ListBoxOption \"A\" selected");
  const auto menu = std::ranges::find(nodes, AccessRole::Menu, &AccessNode::role);
  ASSERT_NE(menu, nodes.end());
  EXPECT_TRUE(std::ranges::contains(node(nodes, window).children, menu->id));
  ASSERT_EQ(menu->children.size(), 2U);
  EXPECT_EQ(engine::describeAccessNode(*std::ranges::find(nodes, menu->children[0], &AccessNode::id)),
            "MenuItemCheckBox \"Sound\" checked");
}

TEST_F(AccessibilityTest, BoundsAreWindowCoordinatesOfTheLaidOutRect) {
  window.ensure<engine::Transform2D>().position = {100, 50};
  const flecs::entity box = add(window).set<engine::BoxVisual>({})
      .set<engine::LayoutItem>({engine::SizeRule::fixed(40), engine::SizeRule::fixed(20)})
      .set<engine::Accessible>({.role = AccessRole::Image, .name = "Box"});
  frame();
  const std::vector<AccessNode> nodes = tree();
  const AccessNode& n = node(nodes, box);
  const glm::vec2 origin{box.get<engine::WorldTransform2D>().matrix[2]};
  EXPECT_EQ(n.min, origin);
  EXPECT_EQ(n.max, origin + glm::vec2(40, 20));
  EXPECT_GE(origin.x, 100.0F);
}

TEST_F(AccessibilityTest, NothingIsBuiltUntilAScreenReaderConnectsThenOnlyChangesAreSent) {
  const flecs::entity box = add(window).set<engine::Checkbox>({.label = "Sound"});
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
  frame({engine::KeyEvent{.key = engine::Key::Space, .action = engine::KeyAction::Press}});
  EXPECT_EQ(access.lastSent, 1U);  // the checkbox, now checked
  EXPECT_EQ(access.tree[box.id()].checked, true);
  EXPECT_EQ(access.focus, box.id());
  // A new label: its parent comes again with the new child list.
  engine::makeLabel(window, "New");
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
  const flecs::entity dropdown = add(window).set<engine::Dropdown>({.options = {"A", "B", "C"}});
  access.connect();
  for (int round = 0; round < 3; ++round) {
    frame();
    dropdown.ensure<engine::Dropdown>().open = true;
    dropdown.modified<engine::Dropdown>();
    frame();
    ui.focus().focus(dropdown);
    frame({engine::KeyEvent{.key = engine::Key::Escape, .action = engine::KeyAction::Press}});
    frame();
  }
  EXPECT_FALSE(dropdown.get<engine::Dropdown>().open);
}

TEST_F(AccessibilityTest, RequestsActLikeTheUsersInput) {
  const flecs::entity box = add(window).set<engine::Checkbox>({.label = "Sound"});
  const flecs::entity slider = add(window).set<engine::Slider>({.value = 0.5F, .step = 0.1F});
  const flecs::entity field = add(window).set<engine::TextField>({});
  float changed = -1.0F;
  slider.observe<engine::ValueChanged>([&](engine::ValueChanged& e) { changed = e.value; });
  int edits = 0;
  field.observe<engine::TextChanged>([&] { ++edits; });
  frame();
  frame();
  access.connect();
  access.actions = {{.action = AccessAction::Click, .target = box.id()},
                    {.action = AccessAction::Increment, .target = slider.id()},
                    {.action = AccessAction::SetValue, .target = field.id(), .text = "Ada"},
                    {.action = AccessAction::Focus, .target = field.id()},
                    {.action = AccessAction::Click, .target = 987654321}};  // gone: ignored
  frame();
  EXPECT_TRUE(box.get<engine::Checkbox>().checked);
  EXPECT_NEAR(slider.get<engine::Slider>().value, 0.6F, 1e-5F);
  EXPECT_NEAR(changed, 0.6F, 1e-5F);
  EXPECT_EQ(field.get<engine::TextField>().editor.text(), "Ada");
  EXPECT_EQ(edits, 1);
  EXPECT_EQ(ui.focus().focused(), field);
  EXPECT_EQ(access.tree[box.id()].checked, true);  // and the screen reader hears it at once
}

TEST_F(AccessibilityTest, RequestsBehindAModalAreIgnored) {
  const flecs::entity box = add(window).set<engine::Checkbox>({.label = "Sound"});
  const flecs::entity dialog = engine::makeWindow(root, {.title = "Sure?"});
  dialog.set<engine::Modal>({});
  engine::makeButton(dialog, "OK");
  frame();
  access.connect();
  access.actions = {{.action = AccessAction::Click, .target = box.id()}};
  frame();
  EXPECT_FALSE(box.get<engine::Checkbox>().checked);
  EXPECT_TRUE(access.tree[dialog.id()].modal);
  EXPECT_EQ(access.tree[dialog.id()].role, AccessRole::Dialog);
}

}  // namespace
