// SPDX-License-Identifier: MPL-2.0
// The Inspector's entity tree (plum/dev/src/entity_tree.hpp): labels, the items built from
// the application's world for the expanded entities, widget parts and observers left out
// unless asked, the filter, and the items following the world as it changes.
#include <gtest/gtest.h>
#include <gmock/gmock.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "mocks.hpp"

#if PLUM_DEV_TOOLS
#include "entity_tree.hpp"

namespace {

using namespace plum;
using dev::entityLabel;
using dev::EntityTreeFilter;
using ::testing::_;
using ::testing::ElementsAre;
using ::testing::NiceMock;
using ::testing::Return;

class EntityTreeTest : public ::testing::Test {
 protected:
  void SetUp() override { ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600})); }

  void frame() { ui.update(root, {}, renderer); }

  [[nodiscard]] std::vector<TreeItem> items(std::vector<std::uint64_t> expanded, const EntityTreeFilter& filter = {}) const {
    const flecs::entity roots[] = {root};
    return dev::entityTreeItems(roots, expanded, filter);
  }

  // "label/depth" per item, with a "+" for collapsed items with children.
  [[nodiscard]] static std::vector<std::string> lines(const std::vector<TreeItem>& list) {
    std::vector<std::string> out;
    for (const TreeItem& item : list) {
      const std::string label = item.label.substr(0, item.label.find("  #"));
      out.push_back(label + "/" + std::to_string(item.depth) + (item.hasChildren ? "+" : ""));
    }
    return out;
  }

  NiceMock<testing_support::MockRenderer> renderer;
  flecs::world world;
  UiSystem ui{world};
  flecs::entity root = world.entity().set<Transform2D>({});
};

TEST_F(EntityTreeTest, LabelsNameWhatAnEntityIsWithItsTextAndIndex) {
  const flecs::entity button = makeButton(root, "Apply");
  EXPECT_EQ(entityLabel(button), "Button \"Apply\"  #" + std::to_string(static_cast<std::uint32_t>(button.id())));
  EXPECT_TRUE(entityLabel(root).starts_with("Root  #"));
  EXPECT_TRUE(entityLabel(spawn(root, LayoutContainer{.direction = LayoutDirection::Row})).starts_with("Row  #"));
  EXPECT_TRUE(entityLabel(spawn(root, LayoutContainer{})).starts_with("Column  #"));
  EXPECT_TRUE(entityLabel(spawn(root, BoxVisual{})).starts_with("Box  #"));
  EXPECT_TRUE(entityLabel(spawn(root, Checkbox{.label = "Sound"})).starts_with("Checkbox \"Sound\"  #"));
  EXPECT_TRUE(entityLabel(spawn(root, Slider{})).starts_with("Slider  #"));
  EXPECT_TRUE(entityLabel(spawn(root, ToggleSwitch{.label = "Mute"})).starts_with("Switch \"Mute\"  #"));
  // Widgets that are containers too, and something with a widget attached.
  const flecs::entity dock = spawn(root, DockSpace{});
  const flecs::entity split = spawn(dock, SplitPane{});
  const flecs::entity box = spawn(root, BoxVisual{}, ContextMenu{});
  frame();
  EXPECT_TRUE(entityLabel(dock).starts_with("DockSpace  #"));
  EXPECT_TRUE(entityLabel(split).starts_with("SplitPane  #"));
  EXPECT_TRUE(entityLabel(box).starts_with("Box  #"));
  EXPECT_TRUE(entityLabel(world.entity("Toolbar").set<Transform2D>({})).starts_with("Toolbar Root  #"));
  EXPECT_TRUE(entityLabel(makeNativeWindow(world, {.title = "Tools"})).starts_with("Window \"Tools\"  #"));
  // Long text is cut (never inside a UTF-8 sequence: 24 bytes end in the 9th "é"), on one line.
  std::string accents;
  for (int i = 0; i < 12; ++i) {
    accents += "\xC3\xA9";
  }
  const std::string cut = entityLabel(makeLabel(root, "Volume\n" + accents));
  EXPECT_TRUE(cut.starts_with("Text \"Volume " + accents.substr(0, 16) + "\xE2\x80\xA6\"  #")) << cut;
  EXPECT_TRUE(entityLabel(makeLabel(root, "Short")).starts_with("Text \"Short\"  #"));
}

TEST_F(EntityTreeTest, ListsTheChildrenOfExpandedEntitiesOnlyAndLeavesOutWidgetPartsAndObservers) {
  const flecs::entity panel = spawn(root, LayoutContainer{});
  const flecs::entity button = makeButton(panel, "Apply");  // its label is a widget part
  button.observe<Click>([](Click&) {});                     // an observer: a child too
  makeLabel(panel, "Status");
  makeLabel(root, "Footer");
  frame();

  EXPECT_THAT(lines(items({})), ElementsAre("Root/0+"));
  EXPECT_THAT(lines(items({root.id()})), ElementsAre("Root/0", "Column \"Status\"/1+", "Text \"Footer\"/1"));
  EXPECT_THAT(lines(items({root.id(), panel.id()})),
              ElementsAre("Root/0", "Column \"Status\"/1", "Button \"Apply\"/2", "Text \"Status\"/2", "Text \"Footer\"/1"));
  EXPECT_EQ(items({root.id()})[1].key, panel.id());  // keys are the entities' ids

  // Widget parts and observers on request.
  EXPECT_THAT(lines(items({root.id(), panel.id(), button.id()}, {.widgetParts = true})),
              ElementsAre("Root/0", "Column \"Status\"/1", "Button \"Apply\"/2", "Text \"Apply\"/3", "Text \"Status\"/2",
                          "Text \"Footer\"/1"));
  const std::vector<TreeItem> all = items({root.id(), panel.id(), button.id()}, {.widgetParts = true, .internals = true});
  EXPECT_TRUE(std::ranges::any_of(all, [](const TreeItem& item) { return item.label.starts_with("Observer"); }));
}

TEST_F(EntityTreeTest, WhatDrawsHasTheIconOfItsKind) {
  using dev::EntityIcon;
  using dev::entityIcon;
  EXPECT_EQ(entityIcon(makeLabel(root, "Status")), EntityIcon::Text);
  EXPECT_EQ(entityIcon(spawn(root, ImageVisual{.size = {4, 4}})), EntityIcon::Image);
  EXPECT_EQ(entityIcon(spawn(root, PathVisual{})), EntityIcon::Path);
  EXPECT_EQ(entityIcon(spawn(root, PathImageVisual{})), EntityIcon::Path);
  EXPECT_EQ(entityIcon(spawn(root, BoxVisual{})), EntityIcon::Box);
  EXPECT_EQ(entityIcon(spawn(root, BorderVisual{})), EntityIcon::Box);
  EXPECT_EQ(entityIcon(makeButton(root, "Apply")), EntityIcon::Button);
  EXPECT_EQ(entityIcon(spawn(root, Slider{})), EntityIcon::Control);
  EXPECT_EQ(entityIcon(makeNativeWindow(world, {.title = "Tools"})), EntityIcon::Window);
  // Containers and scroll areas: by what they draw themselves.
  EXPECT_EQ(entityIcon(spawn(root, LayoutContainer{})), std::nullopt);
  EXPECT_EQ(entityIcon(spawn(root, LayoutContainer{}, BoxVisual{})), EntityIcon::Box);
  EXPECT_EQ(entityIcon(spawn(root, LayoutContainer{}, ScrollContainer{})), std::nullopt);
  EXPECT_EQ(entityIcon(spawn(root, LayoutContainer{}, ScrollContainer{}, BoxVisual{})), EntityIcon::Box);
  EXPECT_EQ(entityIcon(root), std::nullopt);

  // In the rows, listed by expansion or by the filter; every icon has a drawing.
  const std::vector<TreeIcon> icons = dev::entityIcons();
  ASSERT_EQ(icons.size(), static_cast<std::size_t>(EntityIcon::Box) + 1);
  for (const TreeIcon& icon : icons) {
    EXPECT_FALSE(icon.path.empty());
  }
  const std::vector<TreeItem> listed = items({root.id()});
  EXPECT_EQ(listed[0].icon, -1);
  EXPECT_EQ(listed[1].icon, static_cast<int>(EntityIcon::Text));
  EXPECT_EQ(listed[2].icon, static_cast<int>(EntityIcon::Image));
  EXPECT_EQ(items({}, {.text = "Status"})[1].icon, static_cast<int>(EntityIcon::Text));
}

// A widget part hidden from the tree does not hide the application's entities inside it:
// they are listed under the part's nearest listed ancestor.
TEST_F(EntityTreeTest, ApplicationEntitiesInsideAHiddenPartMoveUp) {
  const flecs::entity holder = spawn(root, LayoutContainer{}).add<WidgetPart>();
  makeLabel(holder, "Page");
  EXPECT_THAT(lines(items({root.id()})), ElementsAre("Root/0", "Text \"Page\"/1"));
  EXPECT_THAT(lines(items({root.id()}, {.widgetParts = true})), ElementsAre("Root/0", "Column \"Page\"/1+"));
  holder.destruct();
  EXPECT_THAT(lines(items({root.id()})), ElementsAre("Root/0"));
}

TEST_F(EntityTreeTest, ItemsFollowTheWorld) {
  const flecs::entity panel = spawn(root, LayoutContainer{});
  const flecs::entity first = makeLabel(panel, "One");
  const std::vector<std::uint64_t> expanded{root.id(), panel.id()};
  EXPECT_THAT(lines(items(expanded)), ElementsAre("Root/0", "Column \"One\"/1", "Text \"One\"/2"));

  const flecs::entity second = makeLabel(panel, "Two");
  EXPECT_THAT(lines(items(expanded)), ElementsAre("Root/0", "Column \"One\"/1", "Text \"One\"/2", "Text \"Two\"/2"));
  placeBefore(second, first);  // children keep their order
  EXPECT_THAT(lines(items(expanded)), ElementsAre("Root/0", "Column \"Two\"/1", "Text \"Two\"/2", "Text \"One\"/2"));
  second.ensure<TextVisual>().text = "Zwei";
  EXPECT_THAT(lines(items(expanded)), ElementsAre("Root/0", "Column \"Zwei\"/1", "Text \"Zwei\"/2", "Text \"One\"/2"));
  first.child_of(root);
  EXPECT_THAT(lines(items(expanded)), ElementsAre("Root/0", "Column \"Zwei\"/1", "Text \"Zwei\"/2", "Text \"One\"/1"));
  panel.destruct();  // with its children; its id stays in `expanded` harmlessly
  EXPECT_THAT(lines(items(expanded)), ElementsAre("Root/0", "Text \"One\"/1"));
  // A recycled id is another key: the new entity is not expanded by the old one's key.
  const flecs::entity again = spawn(root, LayoutContainer{});
  makeLabel(again, "Inside");
  EXPECT_NE(again.id(), panel.id());
  EXPECT_THAT(lines(items(expanded)), ElementsAre("Root/0", "Text \"One\"/1", "Column \"Inside\"/1+"));
}

TEST_F(EntityTreeTest, AFilterListsEveryMatchWithItsAncestors) {
  const flecs::entity panel = spawn(root, LayoutContainer{});
  makeButton(panel, "Apply");
  makeLabel(panel, "Status");
  const flecs::entity deep = spawn(spawn(root, BoxVisual{}), LayoutContainer{.direction = LayoutDirection::Row});
  makeButton(deep, "Cancel");
  frame();
  // Collapsed or not, case-insensitive, in labels (kinds, texts, indices).
  EXPECT_THAT(lines(items({}, {.text = "button"})),
              ElementsAre("Root/0", "Column \"Status\"/1", "Button \"Apply\"/2", "Box/1", "Row/2", "Button \"Cancel\"/3"));
  EXPECT_THAT(lines(items({}, {.text = "STATUS"})), ElementsAre("Root/0", "Column \"Status\"/1", "Text \"Status\"/2"));
  EXPECT_THAT(lines(items({}, {.text = "nothing like this"})), ElementsAre());
  // Widget parts match only when shown.
  EXPECT_THAT(lines(items({}, {.text = "Text \"Apply\""})), ElementsAre());
  EXPECT_THAT(lines(items({}, {.widgetParts = true, .text = "Text \"Apply\""})),
              ElementsAre("Root/0", "Column \"Status\"/1", "Button \"Apply\"/2", "Text \"Apply\"/3"));
}

TEST_F(EntityTreeTest, AnInstanceSaysItsTemplateAndTheFilterFindsIt) {
  const flecs::entity card = makeTemplate(world, "Card", LayoutContainer{});
  spawn(card, TextVisual{.text = "Title"});
  const flecs::entity one = instantiate(root, card);
  spawn(root, BoxVisual{});
  EXPECT_THAT(lines(items({root.id(), one.id()})), ElementsAre("Root/0", "<Card> Column \"Title\"/1", "Text \"Title\"/2", "Box/1"));
  EXPECT_THAT(lines(items({}, {.text = "<card>"})), ElementsAre("Root/0", "<Card> Column \"Title\"/1"));
  EXPECT_TRUE(entityLabel(one).starts_with("Column")) << "in a title the template has a line of its own";
}

// Rows and columns are told apart by the text in them, an instance's entities by their parts.
TEST_F(EntityTreeTest, ContainersSayTheTextInThemAndPartsTheirName) {
  const flecs::entity card = makeTemplate(world, "Card", LayoutContainer{});
  spawn(card, BoxVisual{}, Part{"cover"});
  spawn(card, TextVisual{.text = "Title"}, Part{"title"});
  const flecs::entity one = instantiate(root, card);
  part(one, "title").ensure<TextVisual>().text = "Nocturnes";
  EXPECT_THAT(lines(items({root.id(), one.id()})),
              ElementsAre("Root/0", "<Card> Column \"Nocturnes\"/1", "cover: Box/2", "title: Text \"Nocturnes\"/2"));
  EXPECT_THAT(lines(items({}, {.text = "cover"})), ElementsAre("Root/0", "<Card> Column \"Nocturnes\"/1", "cover: Box/2"));
  EXPECT_EQ(dev::crumbLabel(one), "<Card>");
  EXPECT_EQ(dev::crumbLabel(part(one, "cover")), "cover");
  EXPECT_EQ(dev::crumbLabel(root), "Root");
  EXPECT_EQ(dev::crumbLabel(world.entity("Toolbar").set<Transform2D>({})), "Toolbar");
  EXPECT_EQ(dev::entityShortLabel(one), "Column") << "undo steps say what it is";

  // Only a text directly inside, among the first children, and none a widget made.
  const flecs::entity outer = spawn(root, LayoutContainer{});
  const flecs::entity inner = spawn(outer, LayoutContainer{.direction = LayoutDirection::Row});
  makeLabel(inner, "Deep").add<WidgetPart>();
  for (int i = 0; i < 8; ++i) {
    spawn(inner, BoxVisual{});
  }
  makeLabel(inner, "Late");
  EXPECT_TRUE(entityLabel(outer).starts_with("Column  #")) << entityLabel(outer);
  EXPECT_TRUE(entityLabel(inner).starts_with("Row  #")) << entityLabel(inner);
}

TEST_F(EntityTreeTest, WhereAnEntityIsShown) {
  const flecs::entity button = makeButton(root, "Apply");
  const flecs::entity label = button.get<Button>().label;
  const flecs::entity roots[] = {root};
  EXPECT_EQ(dev::shownInTree(button, roots, {}), button);
  EXPECT_EQ(dev::shownInTree(label, roots, {}), button);  // a part: its listed ancestor
  EXPECT_EQ(dev::shownInTree(label, roots, {.widgetParts = true}), label);
  const flecs::entity elsewhere = world.entity().set<Transform2D>({});
  EXPECT_FALSE(dev::shownInTree(elsewhere, roots, {}).is_valid());
  EXPECT_FALSE(dev::shownInTree(flecs::entity{}, roots, {}).is_valid());
}

// Every entity a widget makes for itself is a widget part, so the tree shows an
// application's own entities only.
TEST_F(EntityTreeTest, WidgetsMarkTheEntitiesTheyMake) {
  spawn(root, Checkbox{.label = "Sound"});
  spawn(root, ToggleSwitch{.label = "Music"});
  spawn(root, RadioGroup{.options = {"A", "B"}});
  spawn(root, Slider{});
  spawn(root, Dropdown{.options = {"Low", "High"}});
  spawn(root, NumberField{});
  spawn(root, ProgressBar{});
  spawn(root, ColorPicker{});
  spawn(root, Tabs{.labels = {"One", "Two"}});
  spawn(root, TreeView{.items = {{.key = 1, .label = "Item"}}});
  spawn(root, LayoutContainer{}, ScrollContainer{});
  makeButton(root, "Apply");
  makeWindow(root, {.title = "Panel"});
  frame();
  frame();
  int parts = 0;
  root.children([&](flecs::entity widget) {
    widget.children([&](flecs::entity child) {
      if (child.has(flecs::Observer)) {
        return;
      }
      EXPECT_TRUE(child.has<WidgetPart>()) << entityLabel(child) << " in " << entityLabel(widget);
      ++parts;
    });
  });
  EXPECT_GT(parts, 20);
}

}  // namespace

#endif
