// SPDX-License-Identifier: MPL-2.0
// Taking widgets apart: the component removed from an entity that stays (the Inspector and
// template updates do so), or the entity deleted, while the widget is in use. The parts and
// their event handlers stay behind, and must do nothing then.
#include <algorithm>
#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "plum/core/state.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/links.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/table_view.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/widgets.hpp"
#include "ui_fixture.hpp"

namespace {

using namespace plum;

struct Case {
  std::string name;
  std::function<void(flecs::entity)> add;     // the widget's component (and panes, items)
  std::function<void(flecs::entity)> remove;  // that component alone
  std::function<bool(flecs::entity)> has;
  std::function<flecs::entity(const flecs::world&)> component;
};

template <typename Widget>
Case caseOf(const std::string& name, const std::function<void(flecs::entity)>& add) {
  return {.name = name, .add = add, .remove = [](flecs::entity e) { e.remove<Widget>(); }, .has = [](flecs::entity e) { return e.has<Widget>(); }, .component = [](const flecs::world& world) -> flecs::entity { return world.component<Widget>(); }};
}

template <typename Widget>
Case caseOf(const std::string& name, Widget widget) {
  return caseOf<Widget>(name, std::function<void(flecs::entity)>{[widget = std::move(widget)](flecs::entity e) { e.set<Widget>(widget); }});
}

void addPages(flecs::entity e) {
  spawn(e, LayoutContainer{}, BoxVisual{});
  spawn(e, LayoutContainer{}, BoxVisual{});
}

const std::vector<Case>& cases() {
  static const std::vector<Case> all{
      caseOf("Slider", Slider{}),
      caseOf("Dropdown", Dropdown{.options = {"a", "b"}, .selected = 0}),
      caseOf("ColorPicker", ColorPicker{}),
      caseOf("Checkbox", Checkbox{.label = "a"}),
      caseOf("ToggleSwitch", ToggleSwitch{.label = "a"}),
      caseOf("RadioGroup", RadioGroup{.options = {"a", "b"}}),
      caseOf("NumberField", NumberField{.scrub = true}),
      caseOf("ProgressBar", ProgressBar{}),
      caseOf("ContextMenu", ContextMenu{.items = {{.label = "a"}, {.label = "b", .submenu = {{.label = "c"}}}}}),
      caseOf("ResizeHandle", ResizeHandle{}),
      caseOf("MenuBar", MenuBar{.menus = {{.label = "a", .submenu = {{.label = "b"}}}, {.label = "c", .submenu = {{.label = "d"}}}}, .inWindow = true}),
      caseOf("TreeView", TreeView{.items = {{.key = 1, .label = "a", .hasChildren = true}, {.key = 2, .label = "b", .depth = 1}, {.key = 3, .label = "c"}}, .selection = {.mode = SelectionMode::Multiple}, .draggable = true}),
      caseOf<ScrollContainer>("ScrollContainer", [](flecs::entity e) {
        e.set<ScrollContainer>({});
        spawn(e, LayoutItem{SizeRule::fixed(100), SizeRule::fixed(900)}, BoxVisual{});
      }),
      caseOf<detail::TextLinks>("TextLinks", [](flecs::entity e) {
        e.set<TextVisual>({.text = "a link", .spans = {linkSpan(2, 6, "https://a.example")}});
      }),
      caseOf<Tabs>("Tabs", [](flecs::entity e) {
        e.set<Tabs>({.labels = {"a", "b"}, .closable = true, .reorderable = true, .detachable = true});
        addPages(e);
      }),
      caseOf<SplitPane>("SplitPane", [](flecs::entity e) {
        e.set<SplitPane>({});
        addPages(e);
      }),
      caseOf<DockSpace>("DockSpace", [](flecs::entity e) {
        e.set<DockSpace>({});
        addPages(spawn(e, Tabs{.labels = {"a", "b"}, .detachable = true}));
      }),
      caseOf<ListView>("ListView", [](flecs::entity e) {
        e.set<ListView>({.selection = {.mode = SelectionMode::Multiple}, .rowHeight = 20.0F});
        bindList(e, State<std::vector<int>>{std::vector<int>{1, 2, 3}}, [](int i) { return i; }, [](flecs::entity parent, const State<int>&) { return spawn(parent, LayoutItem{SizeRule::grow(), SizeRule::fixed(20)}, BoxVisual{}); });
      }),
      caseOf<TableView>("TableView", [](flecs::entity e) {
        e.set<TableView>({.columns = {{.title = "a", .sortable = true}, {.title = "b"}}, .selection = {.mode = SelectionMode::Multiple}, .rowHeight = 20.0F});
        const auto text = [](int i) { return std::to_string(i); };
        bindTable(e, State<std::vector<int>>{std::vector<int>{1, 2, 3}}, [](int i) { return i; }, text, text);
      }),
  };
  return all;
}

class WidgetRemovalTest : public testing_support::UiFixture, public ::testing::WithParamInterface<Case> {
 protected:
  void SetUp() override {
    root.set<LayoutContainer>({.align = LayoutAlign::Start});
    widget = spawn(root, LayoutItem{SizeRule::fixed(300), SizeRule::fixed(200)}, LayoutContainer{.direction = LayoutDirection::Column}, BoxVisual{}, Interactive{}, Focusable{});
    GetParam().add(widget);
    step();
    step();
  }

  void step(PointerState pointer = {.position = {790, 590}}, std::vector<InputEvent> events = {}) {
    seconds_ += 0.1F;
    frame(std::move(pointer), std::move(events), seconds_);
  }
  void clickAt(glm::vec2 at) {
    step({.position = at, .primaryDown = true});
    step({.position = at + glm::vec2{12, 12}, .primaryDown = true});  // far enough to drag
    step({.position = at + glm::vec2{12, 12}});
    step({.position = at, .primaryDown = true});
    step({.position = at});
  }
  // The middles of `e` and of everything in it.
  static void middles(flecs::entity e, std::vector<glm::vec2>& into) {
    if (e.has<LayoutRect>() && e.has<WorldTransform2D>() && !e.has<Hidden>()) {
      into.push_back(center(e));
    }
    e.children([&](flecs::entity child) { middles(child, into); });
  }
  // Everything a user can do to what is in the window: clicks and drags on each part, and keys.
  void useAll() {
    std::vector<glm::vec2> points;
    middles(root, points);
    for (const glm::vec2 at : points) {
      clickAt(at);
      step({.position = at, .secondaryPresses = {at}});
      for (const Key key : {Key::Down, Key::Up, Key::Left, Key::Right, Key::Home, Key::End, Key::PageUp, Key::PageDown, Key::Space, Key::Enter, Key::Delete, Key::Escape}) {
        step({.position = at}, {KeyEvent{.key = key, .action = KeyAction::Press}});
      }
      step({.position = at}, {TextEvent{U'a'}});
    }
    step();
  }
  // Events of the same frame come before the widgets are updated: delivered without one.
  void sendAll(flecs::entity e) {
    std::vector<flecs::entity> all;
    const std::function<void(flecs::entity)> collect = [&](flecs::entity at) {
      all.push_back(at);
      at.children(collect);
    };
    collect(e);
    for (const flecs::entity at : all) {
      if (!at.is_alive()) {
        continue;
      }
      Click click{};
      at.emit<Click>(click);
      for (const Key key : {Key::Down, Key::Right, Key::End, Key::PageDown, Key::Enter, Key::Escape}) {
        KeyInput input{.event = {.key = key, .action = KeyAction::Press}};
        at.emit<KeyInput>(input);
      }
      TextInput text{.codepoint = U'a'};
      at.emit<TextInput>(text);
      at.emit<PointerHeld>({.local = {5, 5}});
      at.emit<PointerHeld>({.local = {25, 5}, .released = true});
      at.emit<DragMove>({.target = {}, .position = {20, 0}});
      at.emit<FocusLost>();
    }
  }
  // What a press on every part and the keyboard open: a dropdown's list, a menu.
  bool open() {
    if (widget.has<ContextMenu>()) {
      openContextMenu(widget, {100, 100});
    } else if (widget.has<Dropdown>()) {
      clickPlain(center(widget));
    } else if (widget.has<MenuBar>()) {
      clickPlain(center(widget.get<MenuBarState>().titles.front()));
    } else {
      return false;
    }
    step();
    return true;
  }
  void clickPlain(glm::vec2 at) {
    step({.position = at, .primaryDown = true});
    step({.position = at});
  }
  [[nodiscard]] int popups() const { return world.count<ContextMenuPopup>() + world.count<DropdownPopup>(); }

  flecs::entity widget;

 private:
  float seconds_{1.0F};
};

// Without the component the entity is no widget: nothing its parts are sent brings it back.
TEST_P(WidgetRemovalTest, WithoutItsComponentTheLeftPartsDoNothing) {
  useAll();
  GetParam().add(widget);  // the use may have closed a tab
  step();
  GetParam().remove(widget);
  sendAll(root);
  EXPECT_FALSE(GetParam().has(widget)) << "in the same frame";
  useAll();
  EXPECT_FALSE(GetParam().has(widget)) << "in later frames";
}

TEST_P(WidgetRemovalTest, RemovingTheComponentClosesWhatItOpened) {
  const bool opens = open();
  ASSERT_EQ(popups(), opens ? 1 : 0);
  GetParam().remove(widget);
  sendAll(root);
  step();
  EXPECT_EQ(popups(), 0);
  useAll();
  EXPECT_FALSE(GetParam().has(widget));
  EXPECT_EQ(popups(), 0);
}

TEST_P(WidgetRemovalTest, AddedAgainItIsClosedAndWorks) {
  const bool opens = open();
  GetParam().remove(widget);
  step();
  GetParam().add(widget);
  step();
  step();
  EXPECT_EQ(popups(), 0);
  if (opens) {
    open();
    EXPECT_EQ(popups(), 1);
  }
  useAll();
}

TEST_P(WidgetRemovalTest, DeletingTheEntityTakesWhatItOpenedAlong) {
  (void)open();
  widget.destruct();
  sendAll(root);
  step();
  EXPECT_EQ(popups(), 0);
  useAll();
}

// The parts are entities like others: code that walks the tree (or the Inspector) can delete
// one of them.
TEST_P(WidgetRemovalTest, DeletingAnyOfItsPartsIsNoCrash) {
  const auto parts = [this] {
    std::vector<flecs::entity> found;
    const std::function<void(flecs::entity)> collect = [&](flecs::entity at) {
      at.children([&](flecs::entity child) {
        found.push_back(child);
        collect(child);
      });
    };
    collect(widget);
    return found;
  };
  const std::size_t count = parts().size();
  for (std::size_t i = 0; i < count; ++i) {
    SCOPED_TRACE(i);
    widget.destruct();
    widget = spawn(root, LayoutItem{SizeRule::fixed(300), SizeRule::fixed(200)}, LayoutContainer{.direction = LayoutDirection::Column}, BoxVisual{}, Interactive{}, Focusable{});
    GetParam().add(widget);
    step();
    step();
    const std::vector<flecs::entity> now = parts();
    if (i >= now.size()) {
      break;
    }
    now[i].destruct();
    sendAll(widget);
    step();
    sendAll(widget);
    step();
  }
}

// The owner goes with something around it, as a row goes with its list.
TEST_P(WidgetRemovalTest, DeletingAnAncestorTakesWhatItOpenedAlong) {
  const flecs::entity panel = spawn(root, LayoutContainer{});
  widget.child_of(panel);
  step();
  (void)open();
  panel.destruct();
  step();
  EXPECT_EQ(popups(), 0);
  useAll();
}

class MenuRemovalTest : public testing_support::UiFixture {};

TEST_F(MenuRemovalTest, TheFocusGoesBackWhenAnOpenMenuIsTakenAway) {
  const flecs::entity row = spawn(root, Transform2D{.position = {50, 50}}, BoxVisual{.size = {40, 40}}, Interactive{}, Focusable{},
                                  ContextMenu{.items = {{.label = "a", .submenu = {{.label = "b"}}}}});
  frame();
  requestFocus(world, row);
  frame();
  ASSERT_TRUE(row.has<Focused>());
  openContextMenu(row, {60, 60});
  frame();
  frame();
  press(Key::Down);
  press(Key::Right);  // a popup per level
  ASSERT_EQ(world.count<ContextMenuPopup>(), 2);
  ASSERT_FALSE(row.has<Focused>());
  row.remove<ContextMenu>();
  frame();
  frame();
  EXPECT_EQ(world.count<ContextMenuPopup>(), 0);
  EXPECT_TRUE(row.has<Focused>());
}

INSTANTIATE_TEST_SUITE_P(Widgets, WidgetRemovalTest, ::testing::ValuesIn(cases()),
                         [](const ::testing::TestParamInfo<Case>& tested) { return tested.param.name; });

// A new widget needs a case above.
TEST(WidgetRemovalCasesTest, EveryWidgetHasACase) {
  flecs::world world;
  const UiSystem ui{world};
  std::set<std::string> covered;
  for (const Case& c : cases()) {
    covered.insert(c.component(world).name().c_str());
  }
  std::set<std::string> widgets;
  world.query_builder().with<MakesParts>().build().each([&](flecs::entity component) { widgets.insert(component.name().c_str()); });
  EXPECT_FALSE(widgets.empty());
  for (const std::string& name : widgets) {
    EXPECT_TRUE(covered.contains(name)) << name;
  }
}

}  // namespace
