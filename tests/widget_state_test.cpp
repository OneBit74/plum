// SPDX-License-Identifier: MPL-2.0
// A widget's options replaced as a whole (`set<Widget>({...})`), at any time: what the widget
// keeps for itself (its parts, what is open or typed, where it is scrolled) stays.
#include <gtest/gtest.h>

#include <string>

#include "plum/ecs/bindings.hpp"
#include "plum/ecs/clone.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/widgets.hpp"
#include "ui_fixture.hpp"

namespace {

using namespace plum;

class WidgetStateTest : public testing_support::UiFixture {
 protected:
  static int children(flecs::entity e) {
    int count = 0;
    e.children([&](flecs::entity child) { count += child.has(flecs::Observer) ? 0 : 1; });
    return count;
  }
  // Its options replaced, twice: the parts are the same ones.
  template <typename Widget>
  void expectTheSameParts(flecs::entity e, const Widget& first, const Widget& second) {
    const int before = children(e);
    e.set<Widget>(first);
    frames();
    e.set<Widget>(second);
    frames();
    EXPECT_EQ(children(e), before);
  }
  void frames() {
    frame();
    frame();
  }
  flecs::entity box = spawn(root, LayoutContainer{});
  LayoutItem sized{SizeRule::fixed(100), SizeRule::fixed(30)};
};

TEST_F(WidgetStateTest, ATextFieldKeepsWhatIsTypedInItsText) {
  const flecs::entity field = spawn(box, TextField{.text = "ab", .placeholder = "name"});
  frames();
  EXPECT_EQ(field.get<TextFieldState>().editor.text(), "ab");
  ui.focus().focus(field);
  frame({}, {TextEvent{U'c'}});
  EXPECT_EQ(field.get<TextField>().text, "abc");
  // Other options with the text as it is: caret and undo history stay too.
  TextField options = field.get<TextField>();
  options.placeholder = "first name";
  field.set<TextField>(options);
  frames();
  EXPECT_TRUE(field.get<TextFieldState>().editor.canUndo());
  // A text from code, seen at once.
  field.ensure<TextField>().text = "xyz";
  field.modified<TextField>();
  EXPECT_EQ(field.get<TextFieldState>().editor.text(), "xyz");
  EXPECT_FALSE(field.get<TextFieldState>().editor.canUndo());
  // ... and by the next key without modified().
  field.ensure<TextField>().text = "12";
  frame({}, {TextEvent{U'3'}});
  EXPECT_EQ(field.get<TextField>().text, "123");
  // The editor used from code.
  field.ensure<TextFieldState>().editor.undo();
  frame();
  EXPECT_EQ(field.get<TextField>().text, "12");
}

TEST_F(WidgetStateTest, ATextFieldsTextCanBeBound) {
  const State<std::string> name{"Ada"};
  const flecs::entity field = spawn(box, TextField{});
  bind(field, &TextField::text, name);
  frames();
  EXPECT_EQ(field.get<TextFieldState>().editor.text(), "Ada");
  ui.focus().focus(field);
  frame({}, {TextEvent{U'm'}});
  frame();
  EXPECT_EQ(name.get(), "Adam");
  name.set("Eve");
  frames();
  EXPECT_EQ(field.get<TextFieldState>().editor.text(), "Eve");
}

TEST_F(WidgetStateTest, ACopyOfATextFieldHasItsTextButACaretOfItsOwn) {
  const flecs::entity field = spawn(box, TextField{.text = "abc"});
  frames();
  field.ensure<TextFieldState>().editor.moveTo(1, false);
  const flecs::entity copy = cloneSubtree(field, box);
  frames();
  EXPECT_EQ(copy.get<TextFieldState>().editor.text(), "abc");
  EXPECT_EQ(copy.get<TextFieldState>().editor.caret(), 3U);
}

TEST_F(WidgetStateTest, ANumberFieldShowsItsNewValue) {
  const flecs::entity number = spawn(box, NumberField{.value = 1});
  frames();
  expectTheSameParts(number, NumberField{.value = 3}, NumberField{.value = 7});
  EXPECT_EQ(number.get<NumberFieldState>().field.get<TextField>().text, "7");
}

TEST_F(WidgetStateTest, AProgressBarFillsToItsNewValue) {
  const flecs::entity bar = spawn(box, sized, ProgressBar{.value = 0.2F});
  frames();
  expectTheSameParts(bar, ProgressBar{.value = 0.4F}, ProgressBar{.value = 0.5F});
  EXPECT_FLOAT_EQ(bar.get<ProgressBarState>().fill.get<BoxVisual>().size.x, 50.0F);
}

TEST_F(WidgetStateTest, AColorPickerShowsItsNewColorAndItsBarsFollowItsOptions) {
  const flecs::entity picker = spawn(box, ColorPicker{});
  frames();
  expectTheSameParts(picker, ColorPicker{.color = {0, 1, 0, 1}}, ColorPicker{.color = {1, 0, 0, 1}});
  EXPECT_EQ(picker.get<ColorPickerState>().hex.get<TextField>().text, "#FF0000FF");
  picker.set<ColorPicker>({.color = {0, 0, 1, 1}, .alpha = false, .size = 100});
  frames();
  EXPECT_EQ(children(picker), 3);  // field, hue, swatch and hex
  EXPECT_EQ(picker.get<ColorPickerState>().field.get<LayoutRect>().size, glm::vec2{100});
  EXPECT_EQ(picker.get<ColorPickerState>().hex.get<TextField>().text, "#0000FF");
}

TEST_F(WidgetStateTest, AnOpenDropdownStaysOpenAndShowsItsNewOptions) {
  const flecs::entity dropdown = spawn(box, sized, Dropdown{.options = {"a", "b"}, .selected = 0});
  frames();
  click(center(dropdown));
  frame();
  ASSERT_TRUE(dropdown.get<DropdownState>().open);
  dropdown.set<Dropdown>({.options = {"a", "b", "c"}, .selected = 1});
  frames();
  EXPECT_TRUE(dropdown.get<DropdownState>().open);
  EXPECT_EQ(world.count<DropdownPopup>(), 1);
  EXPECT_EQ(world.count<DropdownOption>(), 3);
  click(center(dropdown));
  frames();
  EXPECT_EQ(world.count<DropdownPopup>(), 0);
}

TEST_F(WidgetStateTest, AnOpenMenuShowsItsNewItemsAndClosesWithoutAny) {
  const flecs::entity row = spawn(box, sized, BoxVisual{}, ContextMenu{.items = {{.label = "Open"}, {.label = "Close"}}});
  frames();
  openContextMenu(row, {10, 10});
  frames();
  ASSERT_EQ(world.count<ContextMenuItem>(), 2);
  row.set<ContextMenu>({.items = {{.label = "Open"}}});
  frames();
  EXPECT_TRUE(row.get<ContextMenuState>().open);
  EXPECT_EQ(world.count<ContextMenuItem>(), 1);
  EXPECT_EQ(world.count<ContextMenuPopup>(), 1);
  row.set<ContextMenu>({});
  frames();
  EXPECT_FALSE(row.get<ContextMenuState>().open);
  EXPECT_EQ(world.count<ContextMenuPopup>(), 0);
}

TEST_F(WidgetStateTest, AMenuBarKeepsItsTitles) {
  const std::vector<MenuItem> menus{{.label = "File", .submenu = {{.label = "New"}}}};
  const flecs::entity bar = spawn(box, MenuBar{.menus = menus});
  frames();
  const flecs::entity title = bar.get<MenuBarState>().titles.at(0);
  expectTheSameParts(bar, MenuBar{.menus = menus, .textSize = 12}, MenuBar{.menus = menus});
  EXPECT_EQ(bar.get<MenuBarState>().titles.at(0), title);
}

TEST_F(WidgetStateTest, AScrollContainerStaysWhereItIs) {
  const flecs::entity list = spawn(root, LayoutContainer{}, LayoutItem{SizeRule::fixed(100), SizeRule::fixed(100)}, ScrollContainer{});
  spawn(list, LayoutItem{SizeRule::fixed(50), SizeRule::fixed(500)}, BoxVisual{});
  frame();
  list.ensure<ScrollState>().offset.y = 200;
  frame();
  list.set<ScrollContainer>({.wheelStep = 20});
  frame();
  EXPECT_EQ(list.get<ScrollState>().offset.y, 200.0F);
  // A copy starts where the original was.
  const flecs::entity copy = cloneSubtree(list, root);
  frame();
  EXPECT_EQ(copy.get<ScrollState>().offset.y, 200.0F);
}

}  // namespace
