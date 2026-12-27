// SPDX-License-Identifier: MPL-2.0
// The Inspector's detail panel: the selected entity's components, editing their fields, adding
// and removing them, as undo steps.
#if PLUM_DEV_TOOLS

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "plum/ecs/focus.hpp"
#include "plum/dev/inspector_parts.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"
#include "dev_mode_fixture.hpp"
#include "entity_tree.hpp"
#include "field_editors.hpp"
#include "panel_parts.hpp"

namespace plum {
namespace {

using ::testing::ElementsAre;
using testing_support::DevModeTest;
using testing_support::findInInspector;
using testing_support::inInspector;

class DetailPanelTest : public DevModeTest {};

TEST_F(DetailPanelTest, TheDetailPanelShowsTheSelectedEntitysComponents) {
  dev::setEnabled(ui, true);
  const flecs::entity column = spawn(root, LayoutContainer{.direction = LayoutDirection::Column, .gap = 4});
  const flecs::entity box = spawn(column, BoxVisual{.size = {40, 20}, .color = {1, 0, 0, 1}},
                                  LayoutItem{SizeRule::fixed(40), SizeRule::fixed(20)},
                                  InteractiveColors::fromBase({0.2F, 0.4F, 0.6F, 1.0F}));
  frame();
  EXPECT_FALSE(dev::detailEditor(ui, world.component<BoxVisual>(), "size.x").is_valid());  // nothing selected
  dev::select(ui, box);
  frame();

  // Numbers, a struct's members below its name, enums, colors; computed components read only.
  const flecs::entity sizeX = dev::detailEditor(ui, world.component<BoxVisual>(), "size.x");
  ASSERT_TRUE(sizeX.is_valid());
  EXPECT_EQ(sizeX.get<NumberField>().value, 40.0F);
  EXPECT_FALSE(sizeX.get<NumberField>().buttons);
  EXPECT_EQ(dev::detailEditor(ui, world.component<BoxVisual>(), "size.y").get<NumberField>().value, 20.0F);
  const flecs::entity kind = dev::detailEditor(ui, world.component<LayoutItem>(), "width.kind");
  ASSERT_TRUE(kind.is_valid());
  const Dropdown& kinds = kind.get<Dropdown>();
  ASSERT_GE(kinds.selected, 0);
  EXPECT_EQ(kinds.options[static_cast<std::size_t>(kinds.selected)], "Fixed");
  EXPECT_EQ(dev::detailEditor(ui, world.component<LayoutItem>(), "width.value").get<NumberField>().value, 40.0F);
  EXPECT_EQ(dev::detailEditor(ui, world.component<BoxVisual>(), "color").get<ColorPicker>().color,
            (glm::vec4{1, 0, 0, 1}));
  const flecs::entity rect = dev::detailEditor(ui, world.component<LayoutRect>(), "size");
  ASSERT_TRUE(rect.is_valid());
  EXPECT_EQ(rect.get<TextVisual>().text, "40, 20");  // computed: the numbers, read only
  // A world transform as the position, rotation and scale it places with.
  const glm::vec2 at{box.get<WorldTransform2D>().matrix[2]};
  EXPECT_EQ(dev::detailEditor(ui, world.component<WorldTransform2D>(), "position").get<TextVisual>().text,
            std::to_string(static_cast<int>(at.x)) + ", " + std::to_string(static_cast<int>(at.y)));
  EXPECT_EQ(dev::detailEditor(ui, world.component<WorldTransform2D>(), "rotation").get<TextVisual>().text, "0\u00b0");
  EXPECT_EQ(dev::detailEditor(ui, world.component<WorldTransform2D>(), "scale").get<TextVisual>().text, "1, 1");
  // Colors marked as such get a picker whatever their name.
  const flecs::entity hovered = dev::detailEditor(ui, world.component<InteractiveColors>(), "hovered");
  ASSERT_TRUE(hovered.has<ColorPicker>());
  EXPECT_EQ(hovered.get<ColorPicker>().color, box.get<InteractiveColors>().hovered);
  // Values the application changes follow.
  box.ensure<BoxVisual>().size.x = 55.0F;
  box.modified<BoxVisual>();
  frame();
  EXPECT_EQ(sizeX.get<NumberField>().value, 55.0F);

  // Another entity: its own sections (a removed component's editors go).
  dev::select(ui, column);
  frame();
  EXPECT_FALSE(dev::detailEditor(ui, world.component<BoxVisual>(), "size.x").is_valid());
  EXPECT_TRUE(dev::detailEditor(ui, world.component<LayoutContainer>(), "gap").is_valid());
  EXPECT_EQ(dev::detailEditor(ui, world.component<LayoutContainer>(), "direction").get<Dropdown>().selected, 1);

  // An entity reference reads as the entity's line from the tree.
  const flecs::entity button = makeButton(column, "Apply");
  dev::select(ui, button);
  frame();
  const flecs::entity label = dev::detailEditor(ui, world.component<Button>(), "label");
  ASSERT_TRUE(label.is_valid());
  EXPECT_EQ(label.get<TextVisual>().text, dev::entityLabel(button.get<Button>().label));
}

// What a note beside a field says; "" for none.
std::string noteText(const UiSystem& ui, flecs::entity component, std::string_view field) {
  const flecs::entity note = dev::overrideNote(ui, component, field);
  std::string text;
  if (note.is_valid()) {
    note.children([&](flecs::entity child) {
      if (const TextVisual* said = child.try_get<TextVisual>(); said != nullptr) {
        text += said->text;
      }
    });
  }
  return text;
}

TEST_F(DetailPanelTest, AFieldWithoutEffectSaysWhatCountsInstead) {
  dev::setEnabled(ui, true);
  const flecs::entity column = spawn(root, LayoutContainer{}, LayoutItem{SizeRule::fit(), SizeRule::fit()});
  const flecs::entity box =
      spawn(column, BoxVisual{}, BorderVisual{}, InteractiveColors::fromBase({0.2F, 0.4F, 0.6F, 1.0F}),
            LayoutItem{SizeRule::fixed(164), SizeRule::fixed(48)});
  dev::select(ui, box);
  frame();
  frame();
  const auto note = [&](flecs::entity component, std::string_view field) { return noteText(ui, component, field); };
  const flecs::entity visual = world.component<BoxVisual>();
  EXPECT_EQ(note(visual, "size"), "\u2192 164 \u00d7 48 (layout)");
  EXPECT_EQ(note(visual, "pivot"), "\u2192 unused (layout)");
  EXPECT_EQ(note(visual, "color"), "\u2192 InteractiveColors");
  EXPECT_EQ(note(visual, "cornerRadii"), "");
  EXPECT_EQ(note(world.component<BorderVisual>(), "color"), "");
  EXPECT_EQ(note(world.component<Transform2D>(), "position"), "\u2192 placed by its container");
  EXPECT_EQ(note(world.component<LayoutItem>(), "width"), "");

  // The theme goes before both, and is looked at again when only a value of Themed changes.
  box.set<Themed>({.box = ThemeColor::Accent, .border = ThemeColor::Border, .radius = ThemeRadius::Control});
  frame();
  frame();
  EXPECT_EQ(note(visual, "color"), "\u2192 Accent (Themed.box)");
  EXPECT_EQ(note(world.component<InteractiveColors>(), "hovered"), "\u2192 Accent (Themed.box)");
  EXPECT_EQ(note(visual, "cornerRadii"), "\u2192 Control (Themed.radius)");
  EXPECT_EQ(note(world.component<BorderVisual>(), "color"), "\u2192 Border (Themed.border)");
  box.set<Themed>({.box = ThemeColor::Danger});
  frame();
  EXPECT_EQ(note(visual, "color"), "\u2192 Danger (Themed.box)");
  EXPECT_EQ(note(visual, "cornerRadii"), "");

  // The field can be edited all the same: it counts once the other is gone.
  const flecs::entity radius = dev::detailEditor(ui, visual, "size.x");
  ASSERT_TRUE(radius.is_valid());
  EXPECT_TRUE(radius.get<NumberFieldState>().field.get<TextField>().color.has_value()) << "dimmed";
  box.remove<Themed>().remove<InteractiveColors>();
  frame();
  EXPECT_EQ(note(visual, "color"), "");
}

TEST_F(DetailPanelTest, TheThemesTextAndImageColorsAreNotedToo) {
  dev::setEnabled(ui, true);
  const flecs::entity e = spawn(root, TextVisual{.text = "Hi"}, ImageVisual{.size = {4, 4}},
                                Themed{.text = ThemeColor::TextDim, .image = ThemeColor::Accent});
  dev::select(ui, e);
  frame();
  frame();
  EXPECT_EQ(noteText(ui, world.component<TextVisual>(), "color"), "\u2192 TextDim (Themed.text)");
  EXPECT_EQ(noteText(ui, world.component<ImageVisual>(), "tint"), "\u2192 Accent (Themed.image)");
  EXPECT_EQ(noteText(ui, world.component<ImageVisual>(), "pivot"), "") << "not laid out";
  EXPECT_EQ(noteText(ui, world.component<Transform2D>(), "position"), "") << "free";
}

TEST_F(DetailPanelTest, ANoteGoesToTheSectionOfWhatCounts) {
  dev::setEnabled(ui, true);
  const flecs::entity box = spawn(root, BoxVisual{.size = {40, 20}}, Themed{.box = ThemeColor::Accent});
  dev::select(ui, box);
  frame();
  frame();
  const auto shows = [&] {
    const flecs::entity editor = dev::detailEditor(ui, world.component<Themed>(), "interactive");
    return editor.is_valid() && dev::isShown(editor);
  };
  ASSERT_TRUE(shows());
  const flecs::entity title = findInInspector<TextVisual>(ui, [](const TextVisual& text) { return text.text == "Themed"; });
  ASSERT_TRUE(title.is_valid());
  inInspector(ui, [title] { title.parent().parent().emit<Click>({}); });  // folds it
  frame();
  ASSERT_FALSE(shows());
  const flecs::entity note = dev::overrideNote(ui, world.component<BoxVisual>(), "color");
  ASSERT_TRUE(note.is_valid());
  inInspector(ui, [note] { note.emit<Click>({}); });
  frame();
  frame();
  EXPECT_TRUE(shows());
}

TEST_F(DetailPanelTest, LettersSayWhichNumberOfAVectorIsWhich) {
  dev::setEnabled(ui, true);
  const flecs::entity box = spawn(root, BoxVisual{.size = {40, 20}}, LayoutContainer{});
  dev::select(ui, box);
  frame();
  const auto letter = [&](flecs::entity component, std::string_view path) {
    const flecs::entity editor = dev::detailEditor(ui, component, path);
    std::string text;
    editor.parent().children([&](flecs::entity e) { text = e.has<dev::MemberLetter>() ? e.get<TextVisual>().text : text; });
    return text + " " + editor.get<Tooltip>().text;
  };
  const flecs::entity visual = world.component<BoxVisual>();
  const flecs::entity container = world.component<LayoutContainer>();
  EXPECT_EQ(letter(visual, "size.x"), "x x");
  EXPECT_EQ(letter(visual, "size.y"), "y y");
  EXPECT_EQ(letter(container, "padding.x"), "L left");
  EXPECT_EQ(letter(container, "padding.y"), "T top");
  EXPECT_EQ(letter(container, "padding.z"), "R right");
  EXPECT_EQ(letter(container, "padding.w"), "B bottom");
  EXPECT_EQ(letter(visual, "cornerRadii.x"), "TL top left");
  EXPECT_EQ(letter(visual, "cornerRadii.z"), "BR bottom right");
  const auto top = [&](std::string_view path) { return dev::detailEditor(ui, visual, path).get<WorldTransform2D>().matrix[2].y; };
  EXPECT_FLOAT_EQ(top("cornerRadii.x"), top("cornerRadii.w")) << "in one row";
}

TEST_F(DetailPanelTest, AMaterialsNameAndParametersAreEdited) {
  dev::setEnabled(ui, true);
  const flecs::entity box = spawn(root, MaterialVisual{.material = "wave", .p1 = {1, 2, 3, 4}}, BoxVisual{.size = {40, 20}});
  dev::select(ui, box);
  frame();
  const flecs::entity z = dev::detailEditor(ui, world.component<MaterialVisual>(), "p1.z");
  ASSERT_TRUE(z.is_valid());
  EXPECT_EQ(z.get<NumberField>().value, 3.0F);
  ASSERT_TRUE(dev::detailEditor(ui, world.component<MaterialVisual>(), "p0.x").is_valid());
  const flecs::entity name = dev::detailEditor(ui, world.component<MaterialVisual>(), "material");
  ASSERT_TRUE(name.is_valid());
  EXPECT_EQ(name.get<TextField>().text, "wave");

  inInspector(ui, [z] {
    z.ensure<NumberField>().value = 7.5F;
    z.emit<ValueChanged>({7.5F});
  });
  frame();
  EXPECT_EQ(box.get<MaterialVisual>().p1, glm::vec4(1, 2, 7.5F, 4));
  dev::undoStack(ui)->undo();
  EXPECT_EQ(box.get<MaterialVisual>().p1, glm::vec4(1, 2, 3, 4));
}

TEST_F(DetailPanelTest, AnEditChangesTheEntityAndItsLayoutInTheSameFrameAndUndoRestoresIt) {
  dev::setEnabled(ui, true);
  const flecs::entity column =
      spawn(root, LayoutContainer{.direction = LayoutDirection::Column, .gap = 4}, LayoutItem{SizeRule::fit(), SizeRule::fit()});
  const flecs::entity box = spawn(column, BoxVisual{}, LayoutItem{SizeRule::fixed(40), SizeRule::fixed(20)});
  dev::select(ui, box);
  frame();
  frame();
  ASSERT_EQ(column.get<LayoutRect>().size.x, 40.0F);
  const flecs::entity width = dev::detailEditor(ui, world.component<LayoutItem>(), "width.value");
  ASSERT_TRUE(width.is_valid());

  inInspector(ui, [width] {
    width.ensure<NumberField>().value = 70.0F;
    width.emit<ValueChanged>({70.0F});
  });
  frame();
  EXPECT_EQ(box.get<LayoutItem>().width.value, 70.0F);
  EXPECT_EQ(box.get<LayoutRect>().size.x, 70.0F);
  EXPECT_EQ(column.get<LayoutRect>().size.x, 70.0F);  // laid out before this frame's draw
  UndoStack& history = *dev::undoStack(ui);
  EXPECT_TRUE(history.canUndo().get());
  EXPECT_EQ(history.undoLabel().get(), "Change LayoutItem.width.value");

  // The Inspector's Undo button (its tooltip names the step), then the redo shortcut in
  // its window.
  frame();
  const flecs::entity undo = findInInspector<Tooltip>(ui, [](const Tooltip& t) { return t.text.starts_with("Undo "); });
  ASSERT_TRUE(undo.is_valid());
  inInspector(ui, [undo] { undo.emit<Click>({}); });
  frame();
  EXPECT_EQ(box.get<LayoutItem>().width.value, 40.0F);
  EXPECT_EQ(column.get<LayoutRect>().size.x, 40.0F);
  frame();
  EXPECT_EQ(width.get<NumberField>().value, 40.0F);  // the editor follows
  const bool mac = hostShortcutStyle() == ShortcutStyle::Mac;
  system.made[0]->events = {KeyEvent{.key = Key::Z,
                                     .action = KeyAction::Press,
                                     .modifiers = {.shift = true, .control = !mac, .alt = false, .super = mac}}};
  frame();
  system.made[0]->events = {};
  EXPECT_EQ(box.get<LayoutItem>().width.value, 70.0F);
  EXPECT_EQ(column.get<LayoutRect>().size.x, 70.0F);
}

TEST_F(DetailPanelTest, TheDetailPanelEditsTextEnumsSwitchesOptionalsColorsAndJson) {
  dev::setEnabled(ui, true);
  const flecs::entity row = spawn(root, LayoutContainer{.direction = LayoutDirection::Column});
  const flecs::entity label = spawn(row, TextVisual{.text = "Hi"});
  dev::select(ui, label);
  frame();
  // A string as it is typed.
  const flecs::entity text = dev::detailEditor(ui, world.component<TextVisual>(), "text");
  ASSERT_TRUE(text.is_valid());
  EXPECT_EQ(text.get<TextField>().text, "Hi");
  inInspector(ui, [text] {
    text.ensure<TextField>().text = "Hello \"you\"";
    text.emit<TextChanged>();
  });
  frame();
  EXPECT_EQ(label.get<TextVisual>().text, "Hello \"you\"");
  // A bool and an enum.
  const flecs::entity wrap = dev::detailEditor(ui, world.component<TextVisual>(), "wrap");
  inInspector(ui, [wrap] { wrap.emit<Toggled>({true}); });
  frame();
  EXPECT_TRUE(label.get<TextVisual>().wrap);
  const flecs::entity align = dev::detailEditor(ui, world.component<TextVisual>(), "align");
  const auto& options = align.get<Dropdown>().options;
  const int center = static_cast<int>(std::ranges::find(options, std::string{"Center"}) - options.begin());
  inInspector(ui, [align, center] { align.emit<SelectionChanged>({center}); });
  frame();
  EXPECT_EQ(label.get<TextVisual>().align, TextAlign::Center);

  // An optional color: unset, set by its checkbox, then picked.
  const flecs::entity field = spawn(row, TextField{}, LayoutItem{SizeRule::fixed(100), SizeRule::fit()});
  dev::select(ui, field);
  frame();
  const flecs::entity has = dev::detailEditor(ui, world.component<TextField>(), "color?");
  ASSERT_TRUE(has.is_valid());
  EXPECT_FALSE(has.get<Checkbox>().checked);
  inInspector(ui, [has] { has.emit<Toggled>({true}); });
  frame();
  ASSERT_TRUE(field.get<TextField>().color.has_value());
  frame();
  EXPECT_TRUE(has.get<Checkbox>().checked);
  const flecs::entity picker = dev::detailEditor(ui, world.component<TextField>(), "color");
  ASSERT_TRUE(picker.has<ColorPicker>());
  inInspector(ui, [picker] { picker.emit<ColorChanged>({{0.0F, 0.5F, 1.0F, 1.0F}}); });
  frame();
  EXPECT_EQ(field.get<TextField>().color, (glm::vec4{0.0F, 0.5F, 1.0F, 1.0F}));
  const flecs::entity tabs = spawn(row, Tabs{.labels = {"A"}});
  dev::select(ui, tabs);
  frame();
  // A list as JSON, applied by Enter; text that is not JSON goes back.
  const flecs::entity labels = dev::detailEditor(ui, world.component<Tabs>(), "labels");
  ASSERT_TRUE(labels.has<TextField>());
  EXPECT_EQ(labels.get<TextField>().text, R"(["A"])");
  inInspector(ui, [labels] {
    labels.ensure<TextField>().text = R"(["A", "B"])";
    labels.emit<TextSubmitted>();
  });
  frame();
  EXPECT_THAT(tabs.get<Tabs>().labels, ElementsAre("A", "B"));
  inInspector(ui, [labels] {
    labels.ensure<TextField>().text = "[oops";
    labels.emit<TextSubmitted>();
  });
  frame();
  frame();
  EXPECT_THAT(tabs.get<Tabs>().labels, ElementsAre("A", "B"));
  EXPECT_EQ(labels.get<TextField>().text, R"(["A", "B"])");
}

TEST_F(DetailPanelTest, ATextTypedForOneEntityIsNotAppliedToTheNextSelected) {
  const flecs::entity first = spawn(root, Tabs{.labels = {"A"}});
  const flecs::entity second = spawn(root, Tabs{.labels = {"Z"}});
  dev::setEnabled(ui, true);
  dev::select(ui, first);
  frame();
  const flecs::entity labels = dev::detailEditor(ui, world.component<Tabs>(), "labels");
  ASSERT_TRUE(labels.is_valid());
  // Typed, not applied with Enter; the field loses focus when another entity is selected.
  inInspector(ui, [&] {
    labels.ensure<TextField>().text = R"(["A", "B"])";
    dev::select(ui, second);
    labels.emit<FocusLost>();
  });
  frame();
  frame();
  EXPECT_EQ(first.get<Tabs>().labels, (std::vector<std::string>{"A", "B"}));
  EXPECT_EQ(second.get<Tabs>().labels, (std::vector<std::string>{"Z"}));
}

TEST_F(DetailPanelTest, TheDetailPanelAddsAndRemovesComponentsAsUndoSteps) {
  dev::setEnabled(ui, true);
  const flecs::entity box = spawn(root, Transform2D{.position = {10, 10}}, BoxVisual{.size = {30, 30}, .color = {0, 1, 0, 1}});
  dev::select(ui, box);
  frame();
  UndoStack& history = *dev::undoStack(ui);

  const flecs::entity remove =
      findInInspector<Tooltip>(ui, [](const Tooltip& t) { return t.text == "Remove BoxVisual"; });
  ASSERT_TRUE(remove.is_valid());
  inInspector(ui, [remove] { remove.emit<Click>({}); });
  frame();
  EXPECT_FALSE(box.has<BoxVisual>());
  EXPECT_EQ(history.undoLabel().get(), "Remove BoxVisual");
  frame();
  EXPECT_FALSE(dev::detailEditor(ui, world.component<BoxVisual>(), "size.x").is_valid());
  history.undo();  // back with its values
  frame();
  ASSERT_TRUE(box.has<BoxVisual>());
  EXPECT_EQ(box.get<BoxVisual>().size, (glm::vec2{30, 30}));
  EXPECT_EQ(box.get<BoxVisual>().color, (glm::vec4{0, 1, 0, 1}));
  EXPECT_TRUE(dev::detailEditor(ui, world.component<BoxVisual>(), "size.x").is_valid());

  // Added from the list of described components the entity lacks.
  const flecs::entity add =
      findInInspector<Dropdown>(ui, [](const Dropdown& d) { return d.placeholder == "Add component"; });
  ASSERT_TRUE(add.is_valid());
  const auto& options = add.get<Dropdown>().options;
  EXPECT_EQ(std::ranges::find(options, std::string{"BoxVisual"}), options.end());  // has it
  const auto tooltip = std::ranges::find(options, std::string{"Tooltip"});
  ASSERT_NE(tooltip, options.end());
  const int index = static_cast<int>(tooltip - options.begin());
  inInspector(ui, [add, index] { add.emit<SelectionChanged>({index}); });
  frame();
  EXPECT_TRUE(box.has<Tooltip>());
  EXPECT_EQ(history.undoLabel().get(), "Add Tooltip");
  frame();
  EXPECT_TRUE(dev::detailEditor(ui, world.component<Tooltip>(), "text").is_valid());
  history.undo();
  frame();
  EXPECT_FALSE(box.has<Tooltip>());
}

struct Score {
  int points{0};
};
struct Lives {
  int count{3};
};

TEST_F(DetailPanelTest, TheAddComponentListIsGroupedByWhatTheComponentsAreFor) {
  reflect<Score>(world, ComponentRole::Editable, "Gameplay").member(&Score::points, "points");
  reflect<Lives>(world).member(&Lives::count, "count");
  const flecs::entity box = spawn(root, Transform2D{.position = {100, 100}}, BoxVisual{.size = {30, 30}});
  dev::setEnabled(ui, true);
  dev::select(ui, box);
  frame();
  frame();
  const flecs::entity add =
      findInInspector<Dropdown>(ui, [](const Dropdown& d) { return d.placeholder == "Add component"; });
  ASSERT_TRUE(add.is_valid());
  const Dropdown& list = add.get<Dropdown>();
  std::vector<std::string> captions;
  for (const DropdownGroup& group : list.groups) {
    captions.push_back(group.label);
  }
  // The engine's groups in their order, then the application's, then those without a group.
  std::vector<std::string> expected(engineComponentGroups().begin(), engineComponentGroups().end());
  expected.emplace_back("Gameplay");
  expected.emplace_back("Application");
  EXPECT_EQ(captions, expected);
  const auto optionAt = [&](std::string_view caption, int offset) {
    const auto group = std::ranges::find(list.groups, caption, &DropdownGroup::label);
    return list.options[static_cast<std::size_t>(group->first) + static_cast<std::size_t>(offset)];
  };
  EXPECT_EQ(optionAt("Placement", 0), "ClipsChildren") << "by name within a group";
  EXPECT_THAT(optionAt("Gameplay", 0), ::testing::HasSubstr("Score"));
  EXPECT_THAT(optionAt("Application", 0), ::testing::HasSubstr("Lives"));
  EXPECT_THAT(list.options, ::testing::Not(::testing::Contains("BoxVisual"))) << "the box has one";
}

TEST_F(DetailPanelTest, TagsAndComputedComponentsHaveAFoldingSectionEach) {
  const flecs::entity column = spawn(root, LayoutContainer{.direction = LayoutDirection::Column});
  const flecs::entity box = spawn(column, BoxVisual{.size = {40, 20}}, LayoutItem{SizeRule::fixed(40), SizeRule::fixed(20)},
                                  KeepsFocus{});
  box.add(world.entity("Marked"));  // an application's tag, not described
  dev::setEnabled(ui, true);
  dev::select(ui, box);
  frame();
  frame();
  const auto label = [&](std::string_view text) {
    return findInInspector<TextVisual>(ui, [text](const TextVisual& t) { return t.text == text; });
  };
  const auto isInside = [](flecs::entity e, flecs::entity ancestor) {
    while (e.is_valid() && e != ancestor) {
      e = e.parent();
    }
    return e.is_valid();
  };
  ASSERT_TRUE(label("Tags").is_valid());
  ASSERT_TRUE(label("Computed").is_valid());
  const flecs::entity tags = label("Tags").parent().parent().parent();  // label, heading, header, section
  const flecs::entity computed = label("Computed").parent().parent().parent();
  // The tags by name, those the application sets with a remove button; the computed
  // components with their values; not what the application sets.
  for (const std::string_view name : {"KeepsFocus", "Marked"}) {
    ASSERT_TRUE(label(name).is_valid()) << name;
    EXPECT_TRUE(isInside(label(name), tags)) << name;
  }
  for (const std::string_view name : {"LayoutRect", "WorldTransform2D"}) {
    ASSERT_TRUE(label(name).is_valid()) << name;
    EXPECT_TRUE(isInside(label(name), computed)) << name;
  }
  EXPECT_FALSE(isInside(label("BoxVisual"), tags));
  EXPECT_FALSE(isInside(label("BoxVisual"), computed));
  const flecs::entity size = dev::detailEditor(ui, world.component<LayoutRect>(), "size");
  ASSERT_TRUE(size.is_valid());
  EXPECT_TRUE(isInside(size, computed));
  const auto removeOf = [&](const std::string& name) {
    return findInInspector<Tooltip>(ui, [&](const Tooltip& t) { return t.text == "Remove " + name; });
  };
  EXPECT_FALSE(removeOf("LayoutRect").is_valid());
  EXPECT_FALSE(removeOf("Marked").is_valid());

  // A tag is removed as an undo step.
  const flecs::entity remove = removeOf("KeepsFocus");
  ASSERT_TRUE(remove.is_valid());
  inInspector(ui, [remove] { remove.emit<Click>({}); });
  frame();
  EXPECT_FALSE(box.has<KeepsFocus>());
  frame();
  EXPECT_FALSE(removeOf("KeepsFocus").is_valid());
  dev::undoStack(ui)->undo();
  frame();
  EXPECT_TRUE(box.has<KeepsFocus>());

  // Their headers do not look like a component's.
  EXPECT_EQ(label("Tags").parent().parent().get<Themed>().box, ThemeColor::Selection);
  EXPECT_EQ(label("Computed").parent().parent().get<Themed>().box, ThemeColor::Selection);
  EXPECT_EQ(label("LayoutRect").parent().parent().get<Themed>().box, ThemeColor::Raised);

  // Each folds on its own, and stays folded for the next entity.
  const auto isFolded = [&](std::string_view title) {
    const flecs::entity header = label(title).parent().parent();
    bool hidden = false;
    header.parent().children([&](flecs::entity c) { hidden = hidden || (c != header && c.has<Hidden>()); });
    return hidden;
  };
  frame();
  const flecs::entity header = label("Computed").parent().parent();
  inInspector(ui, [header] { header.emit<Click>({}); });
  frame();
  EXPECT_TRUE(isFolded("Computed"));
  EXPECT_FALSE(isFolded("Tags"));
  const flecs::entity other = spawn(column, BoxVisual{.size = {10, 10}}, LayoutItem{}, KeepsFocus{});
  dev::select(ui, other);
  frame();
  frame();
  EXPECT_TRUE(isFolded("Computed"));
  EXPECT_FALSE(isFolded("Tags"));

  // Left out when there is nothing for it.
  dev::select(ui, column);
  frame();
  frame();
  EXPECT_FALSE(label("Tags").is_valid());
  EXPECT_TRUE(label("Computed").is_valid());
}

TEST_F(DetailPanelTest, TheBreadcrumbSelectsAnAncestor) {
  const flecs::entity panel = spawn(root, Transform2D{.position = {100, 100}}, BoxVisual{.size = {200, 100}});
  const flecs::entity box = spawn(panel, Transform2D{}, BoxVisual{.size = {20, 20}});
  dev::setEnabled(ui, true);
  dev::select(ui, box);
  frame();
  frame();
  const flecs::entity crumb =
      findInInspector<Tooltip>(ui, [&](const Tooltip& t) { return t.text == dev::entityLabel(panel); });
  ASSERT_TRUE(crumb.is_valid());
  inInspector(ui, [crumb] { crumb.emit<Click>({}); });
  frame();
  EXPECT_EQ(dev::selected(ui), panel);
}

// --- Several entities ---

class SeveralDetailsTest : public DetailPanelTest {
 protected:
  void show() {
    dev::setEnabled(ui, true);
    dev::selectSeveral(ui, {a, b, c});
    frame();
    frame();
  }
  flecs::entity editor(std::string_view path) { return dev::detailEditor(ui, world.component<BoxVisual>(), path); }
  // What the text field of a number says, its placeholder for none.
  static std::string shownBy(flecs::entity number) {
    std::string found;
    number.children([&](flecs::entity child) {
      if (const TextField* field = child.try_get<TextField>()) {
        found = field->text.empty() ? field->placeholder : field->text;
      }
    });
    return found;
  }
  bool says(std::string_view text) {
    return std::ranges::any_of(inspectorTexts(), [&](const std::string& t) { return t.contains(text); });
  }
  static constexpr const char* kMixed = "\u2013";

  flecs::entity turned = spawn(root, Transform2D{.position = {200, 100}, .rotation = 0.5F});
  flecs::entity a = spawn(root, Transform2D{}, BoxVisual{.size = {40, 20}});
  flecs::entity b = spawn(root, Transform2D{}, BoxVisual{.size = {40, 30}, .color = {1, 0, 0, 1}}, Themed{});
  flecs::entity c = spawn(turned, Transform2D{.position = {5, 6}}, BoxVisual{.size = {60, 30}}, Themed{});
};

TEST_F(SeveralDetailsTest, TheyShowWhatAllHaveAndADashWhereValuesDiffer) {
  show();
  EXPECT_TRUE(says("3 entities selected"));
  EXPECT_EQ(shownBy(editor("size.x")), kMixed);
  EXPECT_EQ(shownBy(editor("size.y")), kMixed);
  EXPECT_FALSE(dev::detailEditor(ui, world.component<Themed>(), "opacity").is_valid());
  EXPECT_FALSE(dev::detailEditor(ui, world.component<Themed>(), "box").is_valid()) << "one of them has none";
  // Vectors by member: these two are as wide.
  dev::selectSeveral(ui, {a, b});
  frame();
  frame();
  EXPECT_EQ(shownBy(editor("size.x")), "40.00");
  EXPECT_EQ(shownBy(editor("size.y")), kMixed);
  // What the application changes is seen, at the latest half a second later.
  b.ensure<BoxVisual>().size.x = 41.0F;
  b.modified<BoxVisual>();
  ui.update(root, {.seconds = 0.6}, renderer);
  frame();
  EXPECT_EQ(shownBy(editor("size.x")), kMixed);
  // One alone is as ever.
  dev::select(ui, c);
  frame();
  frame();
  EXPECT_FALSE(says("entities selected"));
  EXPECT_EQ(shownBy(editor("size.x")), "60.00");
}

TEST_F(SeveralDetailsTest, AnEditIsForAllAndOneStepHoweverLongItGoes) {
  show();
  const flecs::entity x = editor("size.x");
  for (const double value : {70.0, 75.0, 80.0}) {  // a drag
    inInspector(ui, [x, value] { x.emit<ValueChanged>({value}); });
    frame();
  }
  EXPECT_EQ(a.get<BoxVisual>().size, (glm::vec2{80, 20}));
  EXPECT_EQ(b.get<BoxVisual>().size, (glm::vec2{80, 30})) << "each keeps its y";
  EXPECT_EQ(c.get<BoxVisual>().size, (glm::vec2{80, 30}));
  frame();
  EXPECT_EQ(shownBy(editor("size.x")), "80.00");
  EXPECT_EQ(dev::undoStack(ui)->undoCount(), 1U);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Change BoxVisual.size.x of 3 entities");
  dev::undoStack(ui)->undo();
  frame();
  EXPECT_EQ(a.get<BoxVisual>().size, (glm::vec2{40, 20}));
  EXPECT_EQ(c.get<BoxVisual>().size, (glm::vec2{60, 30}));
  EXPECT_EQ(shownBy(editor("size.x")), kMixed);
  dev::undoStack(ui)->redo();
  EXPECT_EQ(c.get<BoxVisual>().size, (glm::vec2{80, 30}));
}

TEST_F(SeveralDetailsTest, EscapeInADragOfAMixedNumberGivesEachItsOwnBack) {
  show();
  const flecs::entity x = editor("size.x");
  for (const double value : {70.0, 80.0, std::numeric_limits<double>::quiet_NaN()}) {  // as NumberField does
    inInspector(ui, [x, value] { x.emit<ValueChanged>({value}); });
    frame();
  }
  EXPECT_EQ(a.get<BoxVisual>().size, (glm::vec2{40, 20}));
  EXPECT_EQ(b.get<BoxVisual>().size, (glm::vec2{40, 30}));
  EXPECT_EQ(c.get<BoxVisual>().size, (glm::vec2{60, 30}));
}

TEST_F(SeveralDetailsTest, SwitchesListsAndTextsShowADashToo) {
  a.set<Checkbox>({.checked = true, .label = "One"});
  b.set<Checkbox>({.label = "Two"});
  c.set<Checkbox>({.checked = true, .label = "Three"});
  for (const flecs::entity e : {a, b, c}) {
    e.set<LayoutItem>({SizeRule::fixed(e == b ? 10.0F : 20.0F), e == b ? SizeRule::fit() : SizeRule::fixed(5.0F)});
  }
  show();
  const flecs::entity checked = dev::detailEditor(ui, world.component<Checkbox>(), "checked");
  const flecs::entity label = dev::detailEditor(ui, world.component<Checkbox>(), "label");
  const flecs::entity kind = dev::detailEditor(ui, world.component<LayoutItem>(), "height.kind");
  EXPECT_EQ(checked.get<Checkbox>().label, kMixed);
  EXPECT_FALSE(checked.get<Checkbox>().checked);
  EXPECT_EQ(label.get<TextField>().text, "");
  EXPECT_EQ(label.get<TextField>().placeholder, kMixed);
  EXPECT_EQ(kind.get<Dropdown>().selected, -1);
  EXPECT_EQ(kind.get<Dropdown>().placeholder, kMixed);
  EXPECT_NE(dev::detailEditor(ui, world.component<LayoutItem>(), "width.kind").get<Dropdown>().selected, -1);

  inInspector(ui, [&] { checked.emit<Toggled>({true}); });
  frame();
  frame();
  EXPECT_TRUE(b.get<Checkbox>().checked);
  EXPECT_TRUE(checked.get<Checkbox>().checked);
  EXPECT_EQ(checked.get<Checkbox>().label, "");
  EXPECT_EQ(a.get<Checkbox>().label, "One") << "the others of the component's fields stay";
  // Looking at a mixed text is no edit.
  inInspector(ui, [&] { label.emit<FocusLost>(); });
  frame();
  EXPECT_EQ(b.get<Checkbox>().label, "Two");
  EXPECT_EQ(dev::undoStack(ui)->undoCount(), 1U);
}

TEST_F(SeveralDetailsTest, ComponentsAreAddedToAndRemovedFromAll) {
  show();
  const flecs::entity add = findInInspector<Dropdown>(ui, [](const Dropdown& d) { return d.placeholder == "Add component"; });
  const std::vector<std::string>& names = add.get<Dropdown>().options;
  const auto themed = std::ranges::find(names, std::string{"Themed"});
  ASSERT_NE(themed, names.end()) << "one of them has none";
  inInspector(ui, [add, index = static_cast<int>(themed - names.begin())] { add.emit<SelectionChanged>({index}); });
  frame();
  frame();
  EXPECT_TRUE(a.has<Themed>());
  EXPECT_TRUE(dev::detailEditor(ui, world.component<Themed>(), "box").is_valid());
  dev::undoStack(ui)->undo();
  frame();
  frame();
  EXPECT_FALSE(a.has<Themed>());
  EXPECT_TRUE(b.has<Themed>());

  const flecs::entity remove =
      findInInspector<Tooltip>(ui, [](const Tooltip& tip) { return tip.text == "Remove BoxVisual from all"; });
  ASSERT_TRUE(remove.is_valid());
  inInspector(ui, [remove] {
    Click click{};
    remove.emit<Click>(click);
  });
  frame();
  EXPECT_FALSE(a.has<BoxVisual>() || b.has<BoxVisual>() || c.has<BoxVisual>());
  dev::undoStack(ui)->undo();
  EXPECT_EQ(c.get<BoxVisual>().size, (glm::vec2{60, 30}));
}

}  // namespace
}  // namespace plum

#endif
