// SPDX-License-Identifier: MPL-2.0
// Editing the application's entity tree and templates in the Inspector.
#if PLUM_DEV_TOOLS

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "plum/dev/template_files.hpp"
#include "plum/dev/inspector_parts.hpp"
#include "plum/ecs/clone.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/template_file.hpp"
#include "plum/ecs/template_groups.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/themes.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/text/font_face.hpp"
#include "plum/text/slug_font_data.hpp"
#include "dev_mode_fixture.hpp"
#include "entity_tree.hpp"
#include "panel_parts.hpp"
#include "tree_edit.hpp"
#include "ui_fixture.hpp"
#include "watched_directory.hpp"
#include "test_paths.hpp"

namespace plum {
namespace {

using ::testing::_;
using ::testing::ElementsAre;
using ::testing::Return;
using testing_support::centerOf;
using testing_support::DevModeTest;
using testing_support::findInInspector;
using testing_support::inInspector;

class StructureEditTest : public DevModeTest {
 protected:
  void SetUp() override {
    DevModeTest::SetUp();
    panel = spawn(root, Transform2D{}, LayoutContainer{.direction = LayoutDirection::Column, .gap = 4});
    a = spawn(panel, BoxVisual{.size = {40, 20}}, LayoutItem{SizeRule::fixed(40), SizeRule::fixed(20)});
    b = spawn(panel, BoxVisual{.size = {30, 30}}, LayoutItem{SizeRule::fixed(30), SizeRule::fixed(30)});
    dev::setEnabled(ui, true);
    frame();
    frame();
  }
  void chooseInTree(flecs::entity e) {
    dev::select(ui, e);
    frame();
    frame();
  }
  // The children the tree shows (no observers, no parts).
  static std::vector<flecs::entity> shownChildren(flecs::entity e) {
    std::vector<flecs::entity> found;
    e.children([&](flecs::entity c) {
      if (!c.has(flecs::Observer) && !c.has<WidgetPart>()) {
        found.push_back(c);
      }
    });
    return found;
  }
  // In the tree that shows the selection: the scene's or the templates'.
  void keyInTree(Key key, KeyModifiers modifiers = {}) {
    const bool inTemplate = dev::selected(ui).is_valid() && dev::selected(ui).has(flecs::Prefab);
    const flecs::entity tree = inTemplate ? dev::templateTree(ui) : dev::entityTree(ui);
    inInspector(ui, [tree, key, modifiers] {
      KeyInput input{.event = {.key = key, .action = KeyAction::Press, .modifiers = modifiers}};
      tree.emit<KeyInput>(input);
    });
    frame();
    frame();
  }
  KeyModifiers primary() const {
    return shortcutStyleOf(dev::inspectorWindow(ui).world()) == ShortcutStyle::Mac ? KeyModifiers{.super = true}
                                                                                    : KeyModifiers{.control = true};
  }
  void choose(const std::vector<int>& path) {
    const flecs::entity menu = dev::entityTree(ui).parent();
    inInspector(ui, [menu, chosen = path] { menu.emit<MenuChosen>({.index = chosen.back(), .path = chosen}); });
    frame();
    frame();
  }
  void undo() {
    dev::undoStack(ui)->undo();
    frame();
  }
  void redo() {
    dev::undoStack(ui)->redo();
    frame();
  }

  flecs::entity panel;
  flecs::entity a;
  flecs::entity b;
};

TEST_F(StructureEditTest, AddDeleteAndTheirUndoKeepTheEntityWithItsHandlers) {
  // Add child > Box (the menu's first item, its second kind): the new box is selected.
  chooseInTree(panel);
  choose({0, 1});
  ASSERT_EQ(shownChildren(panel).size(), 3U);
  const flecs::entity added = shownChildren(panel)[2];
  EXPECT_TRUE(added.has<BoxVisual>());
  EXPECT_EQ(dev::selected(ui), added);
  EXPECT_THAT(dev::undoStack(ui)->undoLabel().get(), ::testing::StartsWith("Add "));
  undo();
  EXPECT_EQ(shownChildren(panel).size(), 2U);
  EXPECT_FALSE(dev::selected(ui).is_valid()) << "a deleted entity is not selected";
  redo();
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{a, b, added}));

  // Delete (the key): set aside and disabled, with its handler; undo puts it back in its place.
  int clicks = 0;
  a.observe<Click>([&clicks](Click&) { ++clicks; });
  chooseInTree(a);
  keyInTree(Key::Delete);
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{b, added}));
  EXPECT_TRUE(a.is_alive());
  EXPECT_TRUE(a.has(flecs::Disabled));
  EXPECT_EQ(dev::selected(ui), panel) << "the parent is selected";
  undo();
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{a, b, added}));
  EXPECT_FALSE(a.has(flecs::Disabled));
  a.emit<Click>({});
  EXPECT_EQ(clicks, 1);

  // The tree's roots stay: the application's root cannot be deleted.
  chooseInTree(root);
  keyInTree(Key::Delete);
  EXPECT_TRUE(root.is_alive());
  EXPECT_FALSE(root.has(flecs::Disabled));
}

// Add child's submenus after its six kinds.
constexpr int kControls = 6;
constexpr int kContainers = 7;

TEST_F(StructureEditTest, AddChildMakesWorkingWidgets) {
  const auto font = std::make_shared<SlugFont>(
      FontFace{testing_support::testAssets() / "fonts/Inter-Regular.ttf"},
      U"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 .,:;()[]{}+-=/#\"");
  ON_CALL(renderer, font(_)).WillByDefault(Return(font));
  const std::vector<MenuItem> kinds = dev::treeMenuItems(panel, {})[0].submenu;
  ASSERT_EQ(kinds.size(), 8U);
  EXPECT_EQ(kinds[kControls].label, "Controls");
  EXPECT_EQ(kinds[kContainers].label, "Containers");
  const auto add = [&](flecs::entity parent, int submenu, int kind) {
    chooseInTree(parent);
    choose({0, submenu, kind});
    const flecs::entity made = dev::selected(ui);
    EXPECT_EQ(made.parent(), parent);
    return made;
  };
  // Every kind, in a column and where no layout gives it a size: it is there to see, and undo
  // and redo take it away and back with the parts it made.
  for (const flecs::entity parent : {panel, root}) {
    for (const int submenu : {kControls, kContainers}) {
      for (std::size_t kind = 0; kind < kinds[static_cast<std::size_t>(submenu)].submenu.size(); ++kind) {
        SCOPED_TRACE(kinds[static_cast<std::size_t>(submenu)].submenu[kind].label);
        const std::size_t before = shownChildren(parent).size();
        const flecs::entity made = add(parent, submenu, static_cast<int>(kind));
        EXPECT_THAT(dev::undoStack(ui)->undoLabel().get(), ::testing::StartsWith("Add "));
        const glm::vec2 size = made.get<LayoutRect>().size;
        EXPECT_GT(size.x, 0.0F);
        EXPECT_GT(size.y, 0.0F);
        EXPECT_LT(size.x, 400.0F) << "not as large as the window";
        EXPECT_LT(size.y, 400.0F);
        int parts = 0;
        made.children([&](flecs::entity) { ++parts; });
        undo();
        EXPECT_EQ(shownChildren(parent).size(), before);
        redo();
        EXPECT_EQ(shownChildren(parent).size(), before + 1);
        int again = 0;
        made.children([&](flecs::entity) { ++again; });
        EXPECT_EQ(again, parts);
        EXPECT_EQ(made.get<LayoutRect>().size, size);
        undo();
      }
    }
  }

  const flecs::entity tabs = add(panel, kContainers, 1);
  EXPECT_EQ(tabs.get<Tabs>().labels.size(), 2U);
  EXPECT_EQ(shownChildren(tabs).size(), 2U) << "a page for each";
  EXPECT_TRUE(shownChildren(tabs)[1].has<Hidden>());
  const flecs::entity split = add(panel, kContainers, 2);
  ASSERT_EQ(shownChildren(split).size(), 2U);
  EXPECT_EQ(shownChildren(split)[0].get<LayoutRect>().size, shownChildren(split)[1].get<LayoutRect>().size);

  // Outside the menu's rows nothing is made.
  EXPECT_FALSE(dev::treeMenuCommand({0, kControls}));
  EXPECT_FALSE(dev::treeMenuCommand({0, kControls, 9}));
  EXPECT_FALSE(dev::treeMenuCommand({0, 2, 0}));
  EXPECT_FALSE(dev::treeMenuCommand({0, kContainers, -1}));
}

TEST_F(StructureEditTest, DuplicateCopyCutAndPaste) {
  chooseInTree(a);
  keyInTree(Key::D, primary());
  ASSERT_EQ(shownChildren(panel).size(), 3U);
  const flecs::entity twin = shownChildren(panel)[1];
  EXPECT_NE(twin, a);
  EXPECT_EQ(twin.get<BoxVisual>().size, (glm::vec2{40, 20})) << "right after the original";
  EXPECT_EQ(dev::selected(ui), twin);

  // Copy b, paste into a: a copy of b becomes a's child.
  chooseInTree(b);
  keyInTree(Key::C, primary());
  chooseInTree(a);
  keyInTree(Key::V, primary());
  ASSERT_EQ(shownChildren(a).size(), 1U);
  EXPECT_EQ(shownChildren(a)[0].get<BoxVisual>().size, (glm::vec2{30, 30}));
  EXPECT_EQ(shownChildren(panel).size(), 3U) << "b stays";

  // Cut b, paste into the twin: b itself moves; undo moves it back.
  chooseInTree(b);
  keyInTree(Key::X, primary());
  chooseInTree(twin);
  keyInTree(Key::V, primary());
  EXPECT_EQ(b.parent(), twin);
  undo();
  EXPECT_EQ(b.parent(), panel);
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{a, twin, b}));
}

TEST_F(StructureEditTest, DragsAndAltArrowsMoveAmongSiblingsAndIntoOthers) {
  chooseInTree(a);
  keyInTree(Key::Down, {.alt = true});
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{b, a}));
  keyInTree(Key::Down, {.alt = true});  // already last: nothing
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{b, a}));
  keyInTree(Key::Up, {.alt = true});
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{a, b}));

  // Out of its parent.
  keyInTree(Key::Left, {.alt = true});
  EXPECT_EQ(a.parent(), panel.parent());
  undo();
  frame();
  EXPECT_EQ(a.parent(), panel);
  frame();

  // A drop from the tree: a into b, then b before a's old place... a after the panel.
  const flecs::entity tree = dev::entityTree(ui);
  const auto drop = [&](flecs::entity what, flecs::entity onto, TreeDropPlace place) {
    inInspector(ui, [tree, what, onto, place] {
      tree.emit<TreeMoveRequested>({.key = what.id(), .target = onto.id(), .place = place});
    });
    frame();
    frame();
  };
  drop(a, b, TreeDropPlace::Inside);
  EXPECT_EQ(a.parent(), b);
  drop(a, panel, TreeDropPlace::After);
  EXPECT_EQ(a.parent(), root);
  EXPECT_EQ(shownChildren(root).back(), a);
  drop(a, b, TreeDropPlace::Before);
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{a, b}));
  drop(panel, a, TreeDropPlace::Inside);  // into its own subtree: refused
  EXPECT_EQ(panel.parent(), root);
  undo();  // the last move
  EXPECT_EQ(a.parent(), root);
}

TEST_F(StructureEditTest, ARightClickSelectsTheRowAndTheMenuOffersWhatIsAllowed) {
  chooseInTree(a);
  const flecs::entity tree = dev::entityTree(ui);
  const flecs::entity rootRow = treeRow(tree, root.id());
  ASSERT_TRUE(rootRow.is_valid());
  const glm::vec2 at = transformPoint(rootRow.get<WorldTransform2D>().matrix, rootRow.get<LayoutRect>().size * 0.5F);
  inInspector(ui, [rootRow, at] {
    ContextRequested request{.position = at};
    bubble(rootRow, request);
  });
  frame();
  frame();
  EXPECT_EQ(dev::selected(ui), root);
  const flecs::entity scroll = tree.parent();
  const ContextMenu& menu = scroll.get<ContextMenu>();
  EXPECT_TRUE(scroll.get<ContextMenuState>().open);
  ASSERT_EQ(menu.items.size(), 19U);
  EXPECT_TRUE(menu.items[0].enabled) << "Add child";
  EXPECT_FALSE(menu.items[1].enabled) << "Add instance: there is no template";
  EXPECT_FALSE(menu.items[12].enabled) << "Make variant: no instance";
  EXPECT_FALSE(menu.items[18].enabled) << "the root cannot be deleted";
  EXPECT_FALSE(menu.items[3].enabled) << "nor duplicated";
  // The keys beside them are those the tree takes.
  EXPECT_EQ(shortcutText(menu.items[3].shortcut, ShortcutStyle::Standard), "Ctrl+D");
  EXPECT_EQ(shortcutText(menu.items[8].shortcut, ShortcutStyle::Standard), "Alt+Up");
  EXPECT_EQ(shortcutText(menu.items[18].shortcut, ShortcutStyle::Standard), "Del");
}

// Templates in the Inspector (design note, part M): the Templates panel, what an instance
// overrides, templates from entities, and the preview in the render view.
class TemplateEditTest : public StructureEditTest {
 protected:
  void SetUp() override {
    StructureEditTest::SetUp();
    card = makeTemplate(world, "Card", LayoutContainer{.gap = 4}, BoxVisual{.color = {1, 0, 0, 1}});
    spawn(card, TextVisual{.text = "Title"}, Part{"title"});
    spawn(card, BoxVisual{.size = {30, 10}}, LayoutItem{SizeRule::fixed(30), SizeRule::fixed(10)}, Part{"bar"});
    one = instantiate(root, card);
    two = instantiate(root, card);
    part(two, "title").set<TextVisual>({.text = "Own"});
    frame();
    frame();
  }
  // Presses the Inspector's button that says `label`.
  void pressButton(const std::string& label) {
    flecs::entity found;
    dev::inspectorWindow(ui).world().each([&](flecs::entity e, const Button& button) {
      bool shown = true;  // not on a tab in the background either (other panels have a New too)
      for (flecs::entity p = e; p.is_valid() && p.id() != 0; p = p.parent()) {
        shown = shown && !p.has<Hidden>();
      }
      if (shown && button.label.is_alive() && button.label.get<TextVisual>().text == label) {
        found = e;
      }
    });
    ASSERT_TRUE(found.is_valid()) << label;
    inInspector(ui, [found] { found.emit<Click>({}); });
    frame();
    frame();
  }
  // Drops `what` in the Templates tab's tree.
  void drag(flecs::entity what, flecs::entity target, TreeDropPlace place) {
    const flecs::entity tree = dev::templateTree(ui);
    inInspector(ui, [&] { tree.emit<TreeMoveRequested>({.key = what.id(), .target = target.id(), .place = place}); });
    frame();
    frame();
  }
  // Unfolds what the Templates tab has for template groups.
  void openGroups() {
    const flecs::entity title = findInInspector<TextVisual>(ui, [](const TextVisual& t) { return t.text.starts_with("Template groups") && !t.text.contains("enables"); });
    ASSERT_TRUE(title.is_valid());
    inInspector(ui, [title] { title.parent().parent().emit<Click>({}); });
    frame();
    frame();
  }
  [[nodiscard]] bool says(const std::string& text) const {
    return std::ranges::any_of(inspectorTexts(), [&](const std::string& t) { return t.find(text) != std::string::npos; });
  }
  [[nodiscard]] std::vector<std::string> templateRows() const {
    std::vector<std::string> rows;
    for (const TreeItem& item : dev::templateTree(ui).get<TreeView>().items) {
      rows.push_back(item.label.substr(0, item.label.find("  #")));
    }
    return rows;
  }
  // The instance the render view shows for a template (nothing: an invalid entity).
  [[nodiscard]] flecs::entity preview() const {
    const flecs::entity previews = world.lookup("plum-dev-preview");
    flecs::entity found;
    if (previews.is_valid()) {
      previews.children([&](flecs::entity holder) { holder.children([&](flecs::entity e) { found = e; }); });
    }
    return found;
  }

  flecs::entity card;
  flecs::entity one;
  flecs::entity two;
};

TEST_F(TemplateEditTest, ReorderingATemplatesChildrenInTheTreeReordersItsInstances) {
  const flecs::entity title = part(card, "title");
  const flecs::entity bar = part(card, "bar");
  const auto titleFirst = [](flecs::entity instance) {
    const std::vector<flecs::entity> children = shownChildren(instance);
    return children.size() == 2 && children[0] == part(instance, "title") && children[1] == part(instance, "bar") &&
           part(instance, "title").get<Transform2D>().position.y < part(instance, "bar").get<Transform2D>().position.y;
  };
  const auto barFirst = [](flecs::entity instance) {
    const std::vector<flecs::entity> children = shownChildren(instance);
    return children.size() == 2 && children[0] == part(instance, "bar") && children[1] == part(instance, "title") &&
           part(instance, "bar").get<Transform2D>().position.y < part(instance, "title").get<Transform2D>().position.y;
  };
  chooseInTree(title);
  ASSERT_TRUE(preview().is_valid());
  EXPECT_TRUE(titleFirst(one));
  keyInTree(Key::Down, {.alt = true});
  EXPECT_EQ(shownChildren(card), (std::vector<flecs::entity>{bar, title}));
  EXPECT_TRUE(barFirst(one));
  EXPECT_TRUE(barFirst(two));
  EXPECT_TRUE(barFirst(preview()));
  undo();
  frame();
  EXPECT_TRUE(titleFirst(one));
  // A drop in the templates' tree.
  const flecs::entity tree = dev::templateTree(ui);
  inInspector(ui, [tree, title, bar] {
    tree.emit<TreeMoveRequested>({.key = bar.id(), .target = title.id(), .place = TreeDropPlace::Before});
  });
  frame();
  frame();
  EXPECT_TRUE(barFirst(one));
  EXPECT_TRUE(barFirst(preview()));
}

// The directory first: it goes after the world, which stops watching it.
struct TemplateSaveTest : testing_support::WatchedDirectory, TemplateEditTest {};

TEST_F(TemplateSaveTest, SaveAllWritesWhatLosesNothingAndNamesTheRest) {
  const std::string plain = "node(\"Plain\", TextVisual{.text = \"A\"})\n";
  const std::string noted = "node(\"Noted\",\n  // About it.\n  TextVisual{.text = \"B\"},\n  node(\"old\" /* why */))\n";
  write("noted.plum", noted);
  write("plain.plum", plain);
  write("same.plum", "node(\"Same\")\n");
  dev::watchTemplates(world, {.directory = path, .files = {}}, {.reloaded = [](const dev::TemplateReload&) {}});
  const flecs::entity plainOne = findTemplate(world, "Plain");
  const flecs::entity notedOne = findTemplate(world, "Noted");
  ASSERT_TRUE(writeField<TextVisual>(plainOne, "text", "\"Edited\""));
  part(notedOne, "old").destruct();
  templateChanged(notedOne);
  chooseInTree(card);  // shows the panel; Card has no file yet
  pressButton("Save all");
  EXPECT_TRUE(says("Saved 2:")) << ::testing::PrintToString(inspectorTexts());
  EXPECT_TRUE(says("Not saved, Noted (its file would lose):\n  a comment in what was removed or replaced: /* why */"));
  EXPECT_FALSE(says("same.plum")) << "it had no changes";
  EXPECT_THAT(content("plain.plum"), ::testing::HasSubstr("Edited"));
  EXPECT_THAT(content("card.plum"), ::testing::HasSubstr("Card"));
  EXPECT_EQ(content("noted.plum"), noted);
  EXPECT_FALSE(dev::hasUnsavedChanges(plainOne));
  EXPECT_FALSE(dev::hasUnsavedChanges(card));
  EXPECT_TRUE(dev::hasUnsavedChanges(notedOne));
  // Once the last one is saved by force there is nothing left.
  EXPECT_EQ(dev::saveTemplate(notedOne, {.force = true}).status, dev::SaveStatus::Saved);
  pressButton("Save all");
  EXPECT_TRUE(says("No unsaved changes"));
}

// From the panel where the change was made, without going to the Templates tab.
TEST_F(TemplateSaveTest, TheDetailsSaveTheTemplateTheyChange) {
  write("plain.plum", "node(\"Plain\", node(\"text\", TextVisual{.text = \"A\"}), node(\"old\" /* why */))\n");
  dev::watchTemplates(world, {.directory = path, .files = {}}, {.reloaded = [](const dev::TemplateReload&) {}});
  const flecs::entity plain = findTemplate(world, "Plain");
  const flecs::entity instance = instantiate(root, plain);
  const auto offered = [&](std::string_view label) {
    bool found = false;
    dev::inspectorWindow(ui).world().each([&](flecs::entity e, const Button& button) {
      found = found || (dev::isShown(e) && button.label.is_alive() && button.label.get<TextVisual>().text == label);
    });
    return found;
  };
  chooseInTree(part(instance, "text"));
  EXPECT_FALSE(offered("Save")) << "nothing is unsaved";
  part(instance, "text").set<TextVisual>({.text = "B"});
  frame();
  dev::select(ui, instance);
  frame();
  frame();
  EXPECT_FALSE(offered("Save")) << "the instance's own";
  pressButton("Apply all");
  EXPECT_TRUE(says("From template Plain, unsaved"));
  pressButton("Save");
  EXPECT_TRUE(says("Saved to plain.plum"));
  EXPECT_THAT(content("plain.plum"), ::testing::HasSubstr(".text = \"B\""));
  EXPECT_FALSE(offered("Save"));
  EXPECT_FALSE(says("From template Plain, unsaved"));

  // Something would be lost: it says what, and saves only when asked again.
  part(plain, "old").destruct();
  templateChanged(plain);
  dev::select(ui, part(plain, "text"));
  frame();
  frame();
  EXPECT_FALSE(says("Saved to")) << "said of another entity";
  const std::string before = content("plain.plum");
  // The one in the details: the Templates tab is in front now and has a Save too.
  const auto press = [&](std::string_view label) {
    const flecs::entity details = findInInspector<Tooltip>(ui, [](const Tooltip& tip) { return tip.text.starts_with("Selects the template's"); }).parent();
    flecs::entity button;
    details.children([&](flecs::entity e) { button = e.has<Button>() && e.get<Button>().label.get<TextVisual>().text == label ? e : button; });
    ASSERT_TRUE(dev::isShown(button)) << label;
    inInspector(ui, [button] { button.emit<Click>({}); });
    frame();
    frame();
  };
  press("Save");
  EXPECT_TRUE(says("Not saved, plain.plum would lose:")) << ::testing::PrintToString(inspectorTexts());
  EXPECT_EQ(content("plain.plum"), before);
  // Asked twice, both panels go on offering it.
  const auto saveInTemplates = [&] {
    const flecs::entity save = findInInspector<Tooltip>(ui, [](const Tooltip& tip) { return tip.text.starts_with("Writes the selected template"); });
    ASSERT_TRUE(save.is_valid());
    inInspector(ui, [save] { save.emit<Click>({}); });
    frame();
    frame();
  };
  const auto offersAnyway = [&](flecs::entity buttons) {
    bool shown = false;
    buttons.children([&](flecs::entity e) {
      shown = shown || (e.has<Button>() && !e.has<Hidden>() && e.get<Button>().label.get<TextVisual>().text == "Save anyway");
    });
    return shown;
  };
  const flecs::entity templatesSave = findInInspector<Tooltip>(ui, [](const Tooltip& tip) { return tip.text.starts_with("Writes the selected template"); });
  for (int i = 0; i < 2; ++i) {
    saveInTemplates();
    EXPECT_TRUE(offersAnyway(templatesSave.parent())) << "press " << i;
    press("Save");
  }
  press("Save anyway");
  EXPECT_NE(content("plain.plum"), before);
  EXPECT_FALSE(dev::hasUnsavedChanges(plain));
  EXPECT_FALSE(says("In template Plain, 1 instance, unsaved"));
}

// A variant's change to an entity without a part name: its base names it, in one step, and
// both files are written.
TEST_F(TemplateSaveTest, WhatHasNoPartNameGetsOneAndIsSaved) {
  const std::string base = "node(\"Base\",\n  // What it says.\n  node(TextVisual{.text = \"Delete file\"}), node(BoxVisual{}))\n";
  write("base.plum", base);
  write("loud.plum", "variant(\"Loud\", \"Base\")\n");
  dev::watchTemplates(world, {.directory = path, .files = {}}, {.reloaded = [](const dev::TemplateReload&) {}});
  const flecs::entity baseOne = findTemplate(world, "Base");
  const flecs::entity loud = findTemplate(world, "Loud");
  const flecs::entity text = shownChildren(loud)[0];
  ASSERT_TRUE(writeField<TextVisual>(text, "size", "30"));
  shownChildren(loud)[1].remove<BoxVisual>();
  chooseInTree(loud);
  pressButton("Save");
  EXPECT_TRUE(says(
      "Not saved, loud.plum would lose:\nchanges to an entity without a Part inside an instance (the template "
      "'Base' has no part name for it: give it a Part there, and save that too)"))
      << ::testing::PrintToString(inspectorTexts());
  EXPECT_EQ(content("base.plum"), base);
  pressButton("Name parts");
  EXPECT_TRUE(says("Saved to base.plum\nSaved to loud.plum")) << ::testing::PrintToString(inspectorTexts());
  EXPECT_EQ(content("base.plum"),
            "node(\"Base\",\n  // What it says.\n  node(\"deleteFile\", TextVisual{.text = \"Delete file\"}), "
            "node(\"box\", BoxVisual{}))\n");
  EXPECT_THAT(content("loud.plum"), ::testing::HasSubstr("with<&TextVisual::size>(\"deleteFile\", 30)"));
  EXPECT_THAT(content("loud.plum"), ::testing::HasSubstr("without<BoxVisual>(\"box\")"));
  EXPECT_FALSE(dev::hasUnsavedChanges(baseOne));
  EXPECT_FALSE(dev::hasUnsavedChanges(loud));
  // Both names are one step.
  undo();
  EXPECT_FALSE(part(baseOne, "deleteFile").is_valid());
  EXPECT_FALSE(part(baseOne, "box").is_valid());
  EXPECT_TRUE(dev::hasUnsavedChanges(baseOne));
  redo();
  EXPECT_TRUE(part(loud, "deleteFile").is_valid());
  EXPECT_FALSE(dev::hasUnsavedChanges(baseOne));

  // A base from code keeps no name: it says so, and offers none.
  const flecs::entity coded = makeTemplate(world, "Coded", LayoutContainer{});
  spawn(coded, TextVisual{.text = "A"});
  write("over.plum", "variant(\"Over\", \"Coded\")\n");
  dev::watchTemplates(world, {.directory = path, .files = {}}, {.reloaded = [](const dev::TemplateReload&) {}});
  const flecs::entity over = findTemplate(world, "Over");
  ASSERT_TRUE(over.is_valid());
  ASSERT_TRUE(writeField<TextVisual>(shownChildren(over)[0], "size", "30"));
  chooseInTree(over);
  pressButton("Save");
  EXPECT_TRUE(says("Coded has no file that could keep a part name: add the Part in the code that makes it"))
      << ::testing::PrintToString(inspectorTexts());
  bool offered = false;
  dev::inspectorWindow(ui).world().each([&](flecs::entity e, const Button& button) {
    offered = offered || (dev::isShown(e) && button.label.is_alive() && button.label.get<TextVisual>().text == "Name parts");
  });
  EXPECT_FALSE(offered);
}

TEST_F(TemplateSaveTest, AGroupsVersionsAreSavedWithTheNamesOfTheirGroups) {
  write("card.plum", writeTemplate(card).text);
  card.set<TemplateSource>({.directory = path, .file = "card.plum"});
  dev::watchTemplates(world, {.directory = path, .files = {}}, {.reloaded = [](const dev::TemplateReload&) {}});
  chooseInTree(card);
  openGroups();
  pressButton("New group");
  pressButton("Add version");
  pressButton("Save");
  EXPECT_TRUE(says("Saved to card.group.plum"));
  EXPECT_THAT(content("card.group.plum"), ::testing::HasSubstr("variant(\"Card\", \"Card\", groups(\"Group\")"));
  EXPECT_THAT(templateRows(), ::testing::Contains("Group / Card : Card"));

  // For another group too.
  const flecs::entity version = findGroupTemplate(findTemplateGroup(world, "Group"), "Card");
  const auto box = [&] {
    flecs::entity found;
    dev::inspectorWindow(ui).world().each(
        [&](flecs::entity e, const Checkbox& c) { found = c.label.starts_with("Selected version is for ") ? e : found; });
    return found;
  };
  const auto toggle = [&] {
    inInspector(ui, [e = box()] { e.emit<Click>({}); });
    frame();
    frame();
  };
  pressButton("New group");
  EXPECT_EQ(box().get<Checkbox>().label, "Selected version is for Group2");
  EXPECT_FALSE(box().get<Checkbox>().checked);
  toggle();
  EXPECT_EQ(groupsOfTemplate(version).size(), 2U);
  EXPECT_TRUE(box().get<Checkbox>().checked);
  EXPECT_THAT(templateRows(), ::testing::Contains(::testing::StartsWith("Group, Group2 / Card : Card")));
  EXPECT_TRUE(dev::hasUnsavedChanges(version));
  undo();
  frame();
  EXPECT_EQ(groupsOfTemplate(version).size(), 1U);
  EXPECT_FALSE(dev::hasUnsavedChanges(version));
  redo();
  toggle();
  EXPECT_EQ(groupsOfTemplate(version).size(), 1U);
  toggle();
  pressButton("Save");
  EXPECT_THAT(content("card.group.plum"), ::testing::HasSubstr("groups(\"Group\", \"Group2\")"));
}

TEST_F(TemplateSaveTest, WhatWasAppliedIsUnsavedUntilTheTemplateIsSaved) {
  write("plain.plum", "node(\"Plain\", /* all of it */ node(\"text\", TextVisual{.text = \"A\"}))\n// end\n");
  dev::watchTemplates(world, {.directory = path, .files = {}}, {.reloaded = [](const dev::TemplateReload&) {}});
  const flecs::entity plain = findTemplate(world, "Plain");
  const flecs::entity instance = instantiate(root, plain);
  spawn(instance, TextVisual{.text = "New"}, Part{"more"});
  EXPECT_FALSE(dev::hasUnsavedChanges(plain));
  chooseInTree(instance);
  pressButton("Apply all");
  EXPECT_TRUE(dev::hasUnsavedChanges(plain));
  chooseInTree(plain);
  pressButton("Save");
  EXPECT_EQ(content("plain.plum"),
            "node(\"Plain\", /* all of it */ node(\"text\", TextVisual{.text = \"A\"}),\n"
            "  node(\"more\", Transform2D{}, TextVisual{.text = \"New\"}))\n// end\n");
  EXPECT_FALSE(dev::hasUnsavedChanges(plain));
  // What stands beside something that is deleted stays, and the panel says so.
  part(plain, "text").destruct();
  templateChanged(plain);
  pressButton("Save");
  EXPECT_THAT(content("plain.plum"), ::testing::HasSubstr("/* all of it */"));
  EXPECT_TRUE(says("Comments left beside what was removed:\n/* all of it */"))
      << ::testing::PrintToString(inspectorTexts());
}

TEST_F(TemplateEditTest, AnEditOfATemplateReachesItsInstancesAndUndoTakesItBack) {
  EXPECT_THAT(templateRows(), ElementsAre("Card"));
  chooseInTree(one);
  EXPECT_TRUE(says("From template Card"));
  pressButton("Edit template");
  EXPECT_EQ(dev::selected(ui), card);
  EXPECT_TRUE(says("In template Card, 2 instances")) << "without the preview";
  EXPECT_EQ(dev::templateTree(ui).get<TreeView>().selected, std::optional<std::uint64_t>{card.id()});
  const flecs::entity tabs = dev::templateTree(ui).parent().parent().parent();
  EXPECT_EQ(tabs.get<Tabs>().selected, 1) << "the Templates tab is shown";

  chooseInTree(part(card, "title"));
  EXPECT_THAT(inspectorTexts(), ::testing::Not(::testing::Contains("templates"))) << "the breadcrumb starts at the template";
  EXPECT_THAT(templateRows(), ElementsAre("Card", "title: Text \"Title\"", "bar: Box"));
  const flecs::entity editor = dev::detailEditor(ui, world.component<TextVisual>(), "text");
  ASSERT_TRUE(editor.is_valid());
  inInspector(ui, [editor] {
    editor.ensure<TextField>().text = "Heading";
    editor.emit<TextChanged>();
  });
  frame();
  EXPECT_EQ(part(card, "title").get<TextVisual>().text, "Heading");
  EXPECT_EQ(part(one, "title").get<TextVisual>().text, "Heading") << "in the same frame";
  EXPECT_EQ(part(two, "title").get<TextVisual>().text, "Own");
  undo();
  EXPECT_EQ(part(one, "title").get<TextVisual>().text, "Title");

  // An entity of the scene: back to the entity tree.
  chooseInTree(a);
  EXPECT_EQ(tabs.get<Tabs>().selected, 0);
  EXPECT_FALSE(preview().is_valid());
}

TEST_F(TemplateEditTest, OverridesAreMarkedAndRevertedAsUndoSteps) {
  chooseInTree(part(one, "title"));
  const auto shownReverts = [&] {
    int count = 0;
    dev::inspectorWindow(ui).world().each([&](flecs::entity e, const Button& button) {
      count += !e.has<Hidden>() && button.label.is_alive() && button.label.get<TextVisual>().text == "Revert" ? 1 : 0;
    });
    return count;
  };
  EXPECT_EQ(shownReverts(), 0);
  chooseInTree(part(two, "title"));
  EXPECT_EQ(shownReverts(), 1);
  pressButton("Revert");
  EXPECT_EQ(part(two, "title").get<TextVisual>().text, "Title");
  EXPECT_EQ(shownReverts(), 0);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Revert TextVisual.text");
  undo();
  frame();
  EXPECT_EQ(part(two, "title").get<TextVisual>().text, "Own");
  EXPECT_EQ(shownReverts(), 1);

  part(two, "title").ensure<TextVisual>().size = 30;
  part(two, "title").add<Interactive>();
  frame();
  frame();
  EXPECT_EQ(shownReverts(), 2);
  EXPECT_TRUE(says("added here"));
  pressButton("Revert all");
  EXPECT_FALSE(isOverridden<TextVisual>(part(two, "title"), "text"));
  EXPECT_FALSE(isOverridden<TextVisual>(part(two, "title"), "size"));
  undo();  // one step
  EXPECT_EQ(part(two, "title").get<TextVisual>().text, "Own");
  EXPECT_EQ(part(two, "title").get<TextVisual>().size, 30.0F);

  frame();
  pressButton("Apply all");
  EXPECT_EQ(part(card, "title").get<TextVisual>().size, 30.0F);
  EXPECT_EQ(part(one, "title").get<TextVisual>().text, "Own");
  EXPECT_FALSE(part(one, "title").has<Interactive>()) << "the entity's values, not what was added";
  EXPECT_EQ(shownReverts(), 0);
  undo();  // one step, too
  EXPECT_EQ(part(one, "title").get<TextVisual>().text, "Title");
  EXPECT_EQ(part(two, "title").get<TextVisual>().size, 30.0F);
}

TEST_F(TemplateEditTest, StructureEditsOfATemplateReachItsInstances) {
  const flecs::entity title = part(card, "title");
  const flecs::entity bar = part(card, "bar");
  chooseInTree(card);
  choose({0, 1});  // Add child > Box, in the menu of either tree
  ASSERT_EQ(shownChildren(card).size(), 3U);
  EXPECT_EQ(shownChildren(one).size(), 3U);
  EXPECT_TRUE(dev::selected(ui).has(flecs::Prefab));
  undo();
  EXPECT_EQ(shownChildren(one).size(), 2U);

  chooseInTree(bar);
  keyInTree(Key::Up, {.alt = true});
  EXPECT_EQ(shownChildren(card), (std::vector<flecs::entity>{bar, title}));
  EXPECT_EQ(shownChildren(one)[0], part(one, "bar"));
  keyInTree(Key::D, primary());
  EXPECT_TRUE(part(one, "bar2").is_valid()) << "a name of its own";
  keyInTree(Key::Delete);
  EXPECT_FALSE(part(one, "bar2").is_valid());
  chooseInTree(title);
  keyInTree(Key::Delete);
  EXPECT_FALSE(part(one, "title").is_valid());
  undo();
  EXPECT_EQ(part(one, "title").get<TextVisual>().text, "Title");

  // Copies go both ways between the scene and a template, moves do not.
  chooseInTree(a);
  keyInTree(Key::C, primary());
  chooseInTree(card);
  keyInTree(Key::V, primary());
  EXPECT_EQ(shownChildren(one).size(), 3U);
  chooseInTree(a);
  keyInTree(Key::X, primary());
  chooseInTree(card);
  keyInTree(Key::V, primary());
  EXPECT_EQ(a.parent(), panel);
  // A template copied into the scene is an instance; into itself nothing.
  chooseInTree(card);
  keyInTree(Key::C, primary());
  keyInTree(Key::V, primary());
  EXPECT_EQ(shownChildren(card).size(), 3U);
  chooseInTree(panel);
  keyInTree(Key::V, primary());
  EXPECT_EQ(templateOf(shownChildren(panel).back()), card);
  // Add instance > Card.
  choose({1, 0});
  EXPECT_EQ(templateOf(dev::selected(ui)), card);
}

// No widget runs on a template's entities: they get what the program sets, and each instance
// makes the parts, which are no entities of its own.
TEST_F(TemplateEditTest, WidgetsAddedToATemplateWorkInItsInstances) {
  // Not even what the widget gives its own entity: Interactive, Themed, a LayoutContainer.
  const auto changes = [this] {
    std::vector<std::string> texts;
    for (const TemplateChange& change : changesOf(one)) {
      texts.push_back(std::to_string(static_cast<int>(change.kind)) + " " +
                      (change.component.is_valid() ? change.component.name().c_str() : "") + "." + change.field);
    }
    return texts;
  };
  const std::vector<MenuItem> kinds = dev::treeMenuItems(card, {})[0].submenu;
  for (const int submenu : {kControls, kContainers}) {
    for (std::size_t kind = 0; kind < kinds[static_cast<std::size_t>(submenu)].submenu.size(); ++kind) {
      SCOPED_TRACE(kinds[static_cast<std::size_t>(submenu)].submenu[kind].label);
      chooseInTree(card);
      choose({0, submenu, static_cast<int>(kind)});
      const flecs::entity made = dev::selected(ui);
      ASSERT_EQ(made.parent(), card);
      EXPECT_TRUE(made.has(flecs::Prefab));
      made.children([](flecs::entity child) { EXPECT_FALSE(child.has<WidgetPart>()); });
      ASSERT_EQ(shownChildren(one).size(), 3U);
      EXPECT_GT(shownChildren(one)[2].get<LayoutRect>().size.x, 0.0F);
      EXPECT_THAT(changes(), ::testing::IsEmpty());
      EXPECT_THAT(writeTemplate(card).lost, ::testing::IsEmpty());
      undo();
      EXPECT_EQ(shownChildren(one).size(), 2U);
      redo();
      EXPECT_EQ(shownChildren(one).size(), 3U);
      EXPECT_THAT(changes(), ::testing::IsEmpty());
      undo();
    }
  }
  chooseInTree(card);
  choose({0, kContainers, 1});  // Tabs
  const flecs::entity tabs = shownChildren(two)[2];
  ASSERT_EQ(shownChildren(tabs).size(), 2U);
  EXPECT_FALSE(shownChildren(tabs)[0].has<Hidden>());
  EXPECT_TRUE(shownChildren(tabs)[1].has<Hidden>());
  // The other page: the widget's doing too.
  shownChildren(one)[2].ensure<Tabs>().selected = 1;
  shownChildren(one)[2].modified<Tabs>();
  frame();
  EXPECT_FALSE(shownChildren(shownChildren(one)[2])[1].has<Hidden>());
  EXPECT_THAT(changes(), ElementsAre("0 Tabs.selected"));
}

// It is not in "Add child", and tells layout how narrow it may get.
TEST_F(TemplateEditTest, WhatAMenuBarNotesForLayoutIsNoChangeOfAnInstance) {
  spawn(card, MenuBar{.menus = {{.label = "File", .submenu = {{.label = "Open"}}}}});
  templateChanged(card);
  frame();
  frame();
  ASSERT_EQ(shownChildren(one).size(), 3U);
  ASSERT_TRUE(shownChildren(one)[2].has<detail::PartLayout>());
  std::vector<std::string> added;
  for (const TemplateChange& change : changesOf(one)) {
    added.emplace_back(change.component.is_valid() ? change.component.name().c_str() : "");
  }
  EXPECT_THAT(added, ::testing::IsEmpty());
}

// "Revert all" and "Apply all" are about what somebody changed, not about what a widget gives
// the entity it is on.
TEST_F(TemplateEditTest, WhatAWidgetGivesItsEntityIsNoChange) {
  const flecs::entity slider = spawn(card, Part{"slider"}, Slider{}, LayoutItem{SizeRule::grow(), SizeRule::fixed(6)});
  templateChanged(card);
  frame();
  frame();
  const flecs::entity mine = part(one, "slider");
  ASSERT_TRUE(mine.has<Interactive>());
  ASSERT_TRUE(mine.has<Themed>());
  EXPECT_THAT(changesOf(one), ::testing::IsEmpty());
  // In a copy of the instance, whose slider finds it there already.
  const flecs::entity copy = cloneSubtree(one, root);
  frame();
  frame();
  ASSERT_TRUE(part(copy, "slider").has<Interactive>());
  EXPECT_THAT(changesOf(copy), ::testing::IsEmpty());

  // Changed, it is one: applied it is the template's, reverted the widget's again.
  const Themed given = mine.get<Themed>();
  ASSERT_TRUE(writeField<Themed>(mine, "box", R"(["Danger"])"));
  ASSERT_EQ(changesOf(one).size(), 1U);
  EXPECT_EQ(changesOf(one)[0].kind, TemplateChange::Kind::ComponentAdded);
  EXPECT_EQ(changesOf(one)[0].component, world.component<Themed>());
  chooseInTree(one);
  pressButton("Revert all");
  EXPECT_EQ(mine.get<Themed>().box, given.box);
  EXPECT_THAT(changesOf(one), ::testing::IsEmpty());
  undo();
  EXPECT_EQ(mine.get<Themed>().box, ThemeColor::Danger);
  pressButton("Apply all");
  EXPECT_EQ(slider.get<Themed>().box, ThemeColor::Danger);
  EXPECT_FALSE(slider.has<Interactive>());

  // Nor does it get into a variant made from the instance.
  mine.ensure<Slider>().value = 0.7F;
  mine.modified<Slider>();
  const flecs::entity variant = makeVariantFrom(one, "Loud");
  EXPECT_FALSE(part(variant, "slider").has<Interactive>());
  EXPECT_THAT(writeTemplate(variant).text, ::testing::HasSubstr(R"(with<&Slider::value>("slider", 0.7F))"));
  EXPECT_THAT(writeTemplate(variant).text, ::testing::Not(::testing::HasSubstr("Interactive")));
  EXPECT_THAT(changesOf(one), ::testing::IsEmpty());
}

// A widget somebody added to an instance is one change, reverted with all that came with it.
TEST_F(TemplateEditTest, AnAddedWidgetIsOneChange) {
  const flecs::entity bar = part(one, "bar");
  bar.set<Slider>({});
  frame();
  frame();
  ASSERT_TRUE(bar.has<Interactive>());
  ASSERT_EQ(changesOf(one).size(), 1U);
  EXPECT_EQ(changesOf(one)[0].component, world.component<Slider>());
  chooseInTree(one);
  pressButton("Revert all");
  EXPECT_FALSE(bar.has<Slider>());
  EXPECT_FALSE(bar.has<Interactive>());
  EXPECT_FALSE(bar.has<Themed>());
  EXPECT_THAT(changesOf(one), ::testing::IsEmpty());
  undo();
  EXPECT_TRUE(bar.has<Interactive>());
  EXPECT_EQ(changesOf(one).size(), 1U);
}

// The panes' shares move with the divider: the split's value, not the panes'.
TEST_F(TemplateEditTest, WhatASplitGivesItsPanesIsNoChange) {
  const flecs::entity split = spawn(card, Part{"split"}, SplitPane{.ratios = {1, 1}},
                                    LayoutItem{SizeRule::fixed(200), SizeRule::fixed(80)});
  spawn(split, Part{"left"}, LayoutContainer{});
  const flecs::entity right = spawn(split, Part{"right"}, LayoutContainer{}, LayoutItem{.maxSize = {500, 500}});
  templateChanged(card);
  frame();
  frame();
  EXPECT_THAT(changesOf(one), ::testing::IsEmpty());
  part(one, "split").ensure<SplitPane>().ratios = {3, 1};
  part(one, "split").modified<SplitPane>();
  frame();
  const auto is = [](const char* component, const char* field) {
    return ::testing::Truly([=](const TemplateChange& change) {
      return std::string{change.component.name().c_str()} == component && change.field == field;
    });
  };
  EXPECT_THAT(changesOf(one), ElementsAre(is("SplitPane", "ratios")));
  // What else a pane's LayoutItem says is somebody's.
  ASSERT_TRUE(writeField<LayoutItem>(part(one, "right"), "pushToEnd", "true"));
  EXPECT_THAT(changesOf(one), ElementsAre(is("SplitPane", "ratios"), is("LayoutItem", "pushToEnd")));
  EXPECT_EQ(right.get<LayoutItem>().width, SizeRule{});
}

TEST_F(TemplateEditTest, ASelectionBecomesATemplateAndUndoMakesItPlainAgain) {
  int clicks = 0;
  panel.observe([&](Click&) { ++clicks; });
  chooseInTree(panel);
  choose({11});  // Make template
  const flecs::entity made = dev::selected(ui);
  ASSERT_TRUE(made.has<Template>());
  EXPECT_EQ(std::string{made.name().c_str()}, "Column");
  EXPECT_EQ(templateOf(panel), made);
  EXPECT_THAT(templateRows(), ElementsAre("Card", "Column"));
  panel.emit<Click>({});
  EXPECT_EQ(clicks, 1);
  chooseInTree(panel);
  choose({13});  // Edit template
  EXPECT_EQ(dev::selected(ui), made);
  undo();
  EXPECT_FALSE(templateOf(panel).is_valid());
  EXPECT_FALSE(a.has<InstanceOf>());
  EXPECT_FALSE(findTemplate(world, "Column").is_valid());
  redo();
  EXPECT_EQ(templateOf(panel), made);
  EXPECT_EQ(findTemplate(world, "Column"), made);
}

TEST_F(TemplateEditTest, TemplatesAreMadeNamedDuplicatedAndDeleted) {
  chooseInTree(card);
  pressButton("New");
  const flecs::entity fresh = dev::selected(ui);
  EXPECT_THAT(templateRows(), ElementsAre("Card", "Template"));
  chooseInTree(fresh);
  choose({1, 0});  // an instance of Card in it
  EXPECT_EQ(templateOf(dev::selected(ui)), card);
  chooseInTree(card);
  keyInTree(Key::Delete);
  EXPECT_TRUE(says("Template uses Card"));
  EXPECT_TRUE(findTemplate(world, "Card").is_valid());

  // Renaming, by the name field.
  chooseInTree(fresh);
  const auto rename = [&](const std::string& name) {
    flecs::entity field;
    dev::inspectorWindow(ui).world().each([&](flecs::entity e, const TextField& f) {
      // On the tree's page: the Theme panel has a name field too.
      field = f.placeholder == "Name" && e.parent() == dev::templateTree(ui).parent().parent() ? e : field;
    });
    inInspector(ui, [field, text = name] {
      field.ensure<TextField>().text = text;
      field.emit<TextSubmitted>();
    });
    frame();
    frame();
  };
  rename("Card");
  EXPECT_TRUE(says("Not a free name"));
  rename("Tool bar");
  EXPECT_EQ(std::string{fresh.name().c_str()}, "Template");
  rename("Toolbar");
  EXPECT_EQ(findTemplate(world, "Toolbar"), fresh);
  undo();
  EXPECT_EQ(findTemplate(world, "Template"), fresh);
  redo();

  keyInTree(Key::D, primary());
  EXPECT_THAT(templateRows(), ElementsAre("Card", "Toolbar", "<Card> Column \"Title\"", "Toolbar2"));
  keyInTree(Key::Delete);
  chooseInTree(fresh);
  keyInTree(Key::Delete);
  chooseInTree(card);
  keyInTree(Key::Delete);
  EXPECT_THAT(templateRows(), ElementsAre());
  EXPECT_FALSE(templateOf(one).is_valid());
  EXPECT_TRUE(one.is_alive());
  undo();
  EXPECT_EQ(templateOf(one), card);
  writeField<TextVisual>(part(card, "title"), "text", "\"Back\"");
  frame();
  EXPECT_EQ(part(one, "title").get<TextVisual>().text, "Back");
}

TEST_F(TemplateEditTest, AVariantIsMadeOfATemplateNamedAndMarkedInTheTree) {
  chooseInTree(card);
  pressButton("New variant");
  const flecs::entity variant = dev::selected(ui);
  ASSERT_TRUE(variant.has<Template>());
  EXPECT_EQ(baseOf(variant), card);
  EXPECT_TRUE(says("In template CardVariant, a variant of Card, 0 instances"));
  flecs::entity focused;
  dev::inspectorWindow(ui).world().each([&](flecs::entity e, const TextField& field) {
    focused = e.has<Focused>() && field.placeholder == "Name" ? e : focused;
  });
  ASSERT_TRUE(focused.is_valid()) << "its name can be typed at once";
  EXPECT_EQ(focused.get<TextField>().text, "CardVariant");

  // What is as in the base is dimmed, what differs stands out, + is what it adds.
  chooseInTree(part(variant, "bar"));
  EXPECT_THAT(templateRows(),
              ElementsAre("Card", "CardVariant : Card", "title: Text \"Title\"", "bar: Box"));
  const auto colors = [&] {
    std::vector<std::optional<ThemeColor>> found;
    for (const TreeItem& item : dev::templateTree(ui).get<TreeView>().items) {
      found.push_back(item.color);
    }
    return found;
  };
  EXPECT_THAT(colors(), ElementsAre(std::nullopt, std::nullopt, ThemeColor::TextDim, ThemeColor::TextDim));
  const flecs::entity editor = dev::detailEditor(ui, world.component<BoxVisual>(), "size.x");
  ASSERT_TRUE(editor.is_valid());
  inInspector(ui, [editor] {
    editor.ensure<NumberField>().value = 77;
    editor.emit<ValueChanged>({77});
  });
  frame();
  frame();
  EXPECT_EQ(part(variant, "bar").get<BoxVisual>().size.x, 77.0F);
  EXPECT_EQ(part(card, "bar").get<BoxVisual>().size.x, 30.0F);
  EXPECT_THAT(colors(), ElementsAre(std::nullopt, std::nullopt, ThemeColor::TextDim, ThemeColor::Focus));
  chooseInTree(variant);
  choose({0, 2});  // Add child > Text
  EXPECT_THAT(templateRows().back(), ::testing::StartsWith("+ Text"));
  chooseInTree(card);
  EXPECT_TRUE(says("In template Card, 2 instances, 1 variant"));

  // The base cannot go while the variant is there; undo takes the variant back.
  keyInTree(Key::Delete);
  EXPECT_TRUE(says("CardVariant is a variant of Card: delete it first"));
  undo();
  undo();
  undo();
  EXPECT_THAT(templateRows(), ElementsAre("Card"));
  redo();
  EXPECT_EQ(findTemplate(world, "CardVariant"), variant);
  writeField<TextVisual>(part(card, "title"), "text", "\"Base\"");
  frame();
  EXPECT_EQ(part(variant, "title").get<TextVisual>().text, "Base") << "back with its base";
}

TEST_F(TemplateEditTest, AnInstanceWithItsChangesBecomesAVariantAndUndoTakesItBack) {
  chooseInTree(two);  // its title says "Own"
  choose({12});       // Make variant
  const flecs::entity variant = dev::selected(ui);
  ASSERT_TRUE(variant.has<Template>());
  EXPECT_EQ(baseOf(variant), card);
  EXPECT_EQ(part(variant, "title").get<TextVisual>().text, "Own");
  EXPECT_EQ(templateOf(two), variant);
  undo();
  EXPECT_EQ(templateOf(two), card);
  EXPECT_FALSE(findTemplate(world, "CardVariant").is_valid());
  EXPECT_TRUE(isOverridden<TextVisual>(part(two, "title"), "text"));
  redo();
  EXPECT_EQ(templateOf(two), variant);
  pressButton("Edit base");
  EXPECT_EQ(dev::selected(ui), card);
  // Only an instance's root or a template.
  chooseInTree(part(one, "title"));
  choose({12});
  EXPECT_EQ(dev::selected(ui), part(one, "title"));
  EXPECT_THAT(templatesOf(world), ElementsAre(card, variant));
}

TEST_F(TemplateEditTest, AVariantIsArrangedAroundWhatItsBaseHas) {
  const flecs::entity variant = makeVariant(world, "Red", card);
  const flecs::entity title = part(variant, "title");
  const flecs::entity bar = part(variant, "bar");
  chooseInTree(variant);
  choose({0, 1});  // Add child > Box
  const flecs::entity added = dev::selected(ui);
  keyInTree(Key::Up, {.alt = true});
  keyInTree(Key::Up, {.alt = true});
  EXPECT_EQ(shownChildren(variant), (std::vector<flecs::entity>{added, title, bar}));
  EXPECT_THAT(writeTemplate(variant).lost, ::testing::IsEmpty());
  EXPECT_THAT(writeTemplate(variant).text, ::testing::HasSubstr("before(\"title\""));

  // What the base has too: by keys, drags and Cut.
  const flecs::entity instance = instantiate(panel, variant);
  chooseInTree(bar);
  keyInTree(Key::Up, {.alt = true});
  EXPECT_EQ(shownChildren(variant), (std::vector<flecs::entity>{added, bar, title}));
  EXPECT_EQ(shownChildren(instance)[1], part(instance, "bar"));
  EXPECT_THAT(writeTemplate(variant).lost, ::testing::IsEmpty());
  EXPECT_THAT(writeTemplate(variant).text, ::testing::HasSubstr("moveBefore(\"bar\", \"title\")"));
  undo();
  EXPECT_EQ(shownChildren(variant), (std::vector<flecs::entity>{added, title, bar}));
  EXPECT_FALSE(bar.has<TemplateOverrides>()) << "nothing of it left";
  EXPECT_THAT(writeTemplate(variant).text, ::testing::Not(::testing::HasSubstr("move")));
  redo();
  EXPECT_EQ(shownChildren(variant), (std::vector<flecs::entity>{added, bar, title}));
  drag(bar, title, TreeDropPlace::After);  // back by hand: the base's place
  EXPECT_FALSE(bar.has<TemplateOverrides>());
  drag(bar, added, TreeDropPlace::Inside);
  EXPECT_EQ(bar.parent(), added);
  undo();
  chooseInTree(bar);
  keyInTree(Key::X, primary());
  chooseInTree(added);
  keyInTree(Key::V, primary());
  EXPECT_EQ(bar.parent(), added);
  undo();
  EXPECT_EQ(shownChildren(variant), (std::vector<flecs::entity>{added, title, bar}));

  // It can be left out, and comes back.
  chooseInTree(title);
  keyInTree(Key::Delete);
  EXPECT_EQ(shownChildren(variant).size(), 2U);
  EXPECT_TRUE(part(card, "title").is_valid());
  EXPECT_THAT(writeTemplate(variant).text, ::testing::HasSubstr("without(\"title\")"));
  undo();
  EXPECT_EQ(part(variant, "title"), title);
}

TEST_F(TemplateEditTest, APartStaysInsideOfItsInstanceInATemplate) {
  const flecs::entity screen = makeTemplate(world, "Screen", LayoutContainer{});
  const flecs::entity box = spawn(screen, LayoutContainer{}, Part{"box"});
  const flecs::entity nested = instantiate(screen, card, Part{"first"});
  const flecs::entity other = instantiate(screen, card, Part{"second"});
  const flecs::entity title = part(nested, "title");
  frame();
  frame();
  for (const flecs::entity target : {box, other}) {
    drag(title, target, TreeDropPlace::Inside);
    EXPECT_EQ(title.parent(), nested);
    EXPECT_TRUE(says("It is a part of this instance of Card and stays inside of it"));
  }
  drag(title, part(nested, "bar"), TreeDropPlace::Inside);
  EXPECT_EQ(title.parent(), part(nested, "bar"));
  EXPECT_FALSE(says("stays inside of it"));
  EXPECT_THAT(writeTemplate(screen).lost, ::testing::IsEmpty());
}

// The detail panel's lists of where a template is used.
class TemplateUsesTest : public TemplateEditTest {
 protected:
  // The section whose title starts with `title`, if it shows.
  [[nodiscard]] flecs::entity section(const std::string& title) const {
    flecs::entity found;
    dev::inspectorWindow(ui).world().each([&](flecs::entity e, const TextVisual& text) {
      if (text.text.starts_with(title + " (") && dev::isShown(e)) {
        found = e.parent().parent().parent();  // heading, header, section
      }
    });
    return found;
  }
  [[nodiscard]] flecs::entity list(const std::string& title) const {
    const flecs::entity in = section(title);
    flecs::entity found;
    dev::inspectorWindow(ui).world().each([&](flecs::entity e, const ListView&) {
      for (flecs::entity p = e; p.is_valid() && p.id() != 0; p = p.parent()) {
        found = p == in ? e : found;
      }
    });
    return found;
  }
  // "text | detail" of each row there is, two spaces before it per level.
  [[nodiscard]] std::vector<std::string> rows(const std::string& title) const {
    std::vector<std::string> found;
    if (const flecs::entity in = list(title); in.is_valid()) {
      in.children([&](flecs::entity row) {
        if (!row.has<ListRow>()) {
          return;
        }
        std::vector<std::string> texts;
        row.children([&](flecs::entity c) {
          if (const TextVisual* text = c.try_get<TextVisual>()) {
            texts.push_back(text->text.substr(0, text->text.find("  #")));
          }
        });
        const int level = static_cast<int>((row.get<LayoutContainer>().padding.x - 6.0F) / 14.0F);
        found.push_back(std::string(static_cast<std::size_t>(level) * 2, ' ') + texts.at(0) + " | " + texts.at(1));
      });
    }
    return found;
  }
  void unfold(const std::string& title) {
    const flecs::entity header = headerOf(title);
    ASSERT_TRUE(header.is_valid());
    inInspector(ui, [header] { header.emit<Click>({}); });
    settle();
  }
  [[nodiscard]] flecs::entity headerOf(const std::string& title) const {
    flecs::entity found;
    section(title).children([&](flecs::entity c) { found = c.has<Interactive>() ? c : found; });
    return found;
  }
  void keyInList(const std::string& title, Key key) {
    const flecs::entity in = list(title);
    inInspector(ui, [in, key] {
      KeyInput input{.event = {.key = key, .action = KeyAction::Press}};
      in.emit<KeyInput>(input);
    });
    settle();
  }
  void settle() {
    for (int i = 0; i < 4; ++i) {
      frame();
    }
  }
};

TEST_F(TemplateUsesTest, VariantsAreListedWithTheirOwnAndTheirInstances) {
  const flecs::entity red = makeVariant(world, "Red", card);
  const flecs::entity dark = makeVariant(world, "Dark", red);
  makeVariant(world, "Blue", card);
  instantiate(root, dark);
  instantiate(root, red);
  instantiate(root, red);
  chooseInTree(card);
  settle();
  EXPECT_THAT(rows("Variants"), ElementsAre("Red | 2 instances", "  Dark | 1 instance", "Blue | 0 instances"));
  EXPECT_TRUE(says("2 instances, 3 variants")) << "the line above counts the same";
  // A row selects its variant, whose lists show then.
  const flecs::entity row = listRow(list("Variants"), red.id());
  inInspector(ui, [row] { row.emit<Click>({}); });
  settle();
  EXPECT_EQ(dev::selected(ui), red);
  EXPECT_THAT(rows("Variants"), ElementsAre("Dark | 1 instance"));
}

TEST_F(TemplateUsesTest, TemplatesWithInstancesInsideAreListedUnlessTheyHaveThemFromTheirBase) {
  const flecs::entity bar = makeTemplate(world, "Toolbar", LayoutContainer{});
  const flecs::entity inner = instantiate(bar, card);
  instantiate(bar, card);
  makeVariant(world, "Wide", bar);
  const flecs::entity screen = makeTemplate(world, "Screen", LayoutContainer{});
  instantiate(screen, bar);
  chooseInTree(card);
  settle();
  EXPECT_THAT(rows("Used in templates"), ElementsAre("Toolbar | 2 times"));
  const flecs::entity row = listRow(list("Used in templates"), inner.id());
  ASSERT_TRUE(row.is_valid());
  inInspector(ui, [row] { row.emit<Click>({}); });
  settle();
  EXPECT_EQ(dev::selected(ui), inner);
}

TEST_F(TemplateUsesTest, InstancesAreFoldedAtFirstAndFollowTheApplication) {
  chooseInTree(card);
  settle();
  EXPECT_TRUE(section("Instances").is_valid());
  EXPECT_TRUE(says("Instances (2)")) << "without the preview";
  EXPECT_FALSE(section("Variants").is_valid());
  EXPECT_FALSE(section("Used in templates").is_valid());
  EXPECT_FALSE(dev::isShown(list("Instances")));
  unfold("Instances");
  EXPECT_TRUE(dev::isShown(list("Instances")));
  EXPECT_THAT(rows("Instances"), ElementsAre("Column \"Title\" | in Root", "Column \"Own\" | in Root"));
  two.set_name("Second");
  instantiate(panel, card);
  dev::select(ui, one);  // looks again when it comes back
  settle();
  EXPECT_FALSE(section("Instances").is_valid()) << "for templates only";
  chooseInTree(part(card, "title"));
  settle();
  EXPECT_FALSE(section("Instances").is_valid()) << "... as a whole";
  chooseInTree(card);
  settle();
  EXPECT_THAT(rows("Instances"), ElementsAre("Column \"Title\" | in Root", "Second Column | in Root", "Column \"Title\" | in Column"));
}

TEST_F(TemplateUsesTest, ArrowsGoThroughTheListAndEnterSelects) {
  chooseInTree(card);
  settle();
  unfold("Instances");
  keyInList("Instances", Key::Down);
  keyInList("Instances", Key::Down);
  EXPECT_EQ(dev::selected(ui), card);
  keyInList("Instances", Key::Enter);
  EXPECT_EQ(dev::selected(ui), two);
}

// The template stays selected, so one can look through its instances.
TEST_F(TemplateUsesTest, AClickOnAnInstanceOutlinesItInTheApplicationAndADoubleClickSelectsIt) {
  one.set<Transform2D>({.position = {50, 60}});
  two.set<Transform2D>({.position = {300, 200}});
  chooseInTree(card);
  settle();
  unfold("Instances");
  EXPECT_FALSE(dev::handlePosition(ui, dev::Handle::Right));
  const auto clickRow = [&](flecs::entity instance) {
    const flecs::entity row = listRow(list("Instances"), instance.id());
    ASSERT_TRUE(row.is_valid());
    inInspector(ui, [row] { row.emit<Click>({}); });
    settle();
  };
  const auto outlined = [&] { return dev::handlePosition(ui, dev::Handle::Move).value_or(glm::vec2{-1}); };
  clickRow(one);
  EXPECT_EQ(dev::selected(ui), card);
  EXPECT_EQ(outlined(), centerOf(one));
  // So do the arrow keys in the list.
  keyInList("Instances", Key::Down);
  EXPECT_EQ(dev::selected(ui), card);
  EXPECT_EQ(outlined(), centerOf(two));
  // Arrow keys in the application move the instance, not the template.
  const glm::vec2 before = two.get<Transform2D>().position;
  frame({press(Key::Right)});
  EXPECT_EQ(two.get<Transform2D>().position, before + glm::vec2(1, 0));
  EXPECT_EQ(dev::selected(ui), card);
  // Folded away, the list points at nothing.
  unfold("Instances");
  EXPECT_FALSE(dev::handlePosition(ui, dev::Handle::Right));
  unfold("Instances");
  EXPECT_EQ(outlined(), centerOf(two));
  // A deleted one is no longer outlined.
  two.destruct();
  settle();
  EXPECT_FALSE(dev::handlePosition(ui, dev::Handle::Right));

  const flecs::entity row = listRow(list("Instances"), one.id());
  inInspector(ui, [row] {
    row.emit<Click>({});
    row.emit<Click>({});
  });
  settle();
  EXPECT_EQ(dev::selected(ui), one);
  EXPECT_EQ(outlined(), centerOf(one));
}

TEST_F(TemplateUsesTest, ManyInstancesHaveRowsInViewOnly) {
  for (int i = 0; i < 1000; ++i) {
    instantiate(panel, card);
  }
  chooseInTree(card);
  settle();
  unfold("Instances");
  EXPECT_TRUE(says("Instances (1002)"));
  EXPECT_GE(rows("Instances").size(), 10U);
  EXPECT_LT(rows("Instances").size(), 60U);
  const flecs::entity area = list("Instances").parent();
  ASSERT_TRUE(area.has<ScrollContainer>());
  EXPECT_LT(area.get<LayoutRect>().size.y, 300.0F);
  keyInList("Instances", Key::End);
  EXPECT_GT(area.get<ScrollState>().target.y, 1000.0F);
  EXPECT_FALSE(rows("Instances").empty());
}

// The components are below the lists: what is in view of them stays there.
TEST_F(TemplateUsesTest, AFieldInViewStaysThereWhenAListGrows) {
  compose(card, Transform2D{}, ShadowVisual{}, Themed{}, LayoutItem{}, DrawOrder{}, Draggable{}, TextVisual{});
  templateChanged(card);  // more than fits the panel
  frame();
  chooseInTree(card);
  settle();
  const auto offset = [&] { return section("Instances").parent().parent().get<ScrollState>().offset.y; };
  const flecs::entity area = section("Instances").parent().parent();
  ASSERT_TRUE(area.has<ScrollContainer>());
  inInspector(ui, [area] {
    ScrollState& view = area.ensure<ScrollState>();
    view.offset.y = view.target.y = 40;
    area.modified<ScrollContainer>();
  });
  settle();
  ASSERT_EQ(offset(), 40.0F);
  unfold("Instances");
  EXPECT_EQ(offset(), 40.0F) << "the header that was clicked stays";
  const flecs::entity editor = dev::detailEditor(ui, world.component<LayoutContainer>(), "gap");
  ASSERT_TRUE(editor.is_valid());
  const float before = editor.get<WorldTransform2D>().matrix[2].y;
  instantiate(root, card);
  instantiate(root, card);
  inInspector(ui, [editor] {
    editor.ensure<NumberField>().value = 9;
    editor.emit<ValueChanged>({9});
  });
  settle();
  EXPECT_THAT(rows("Instances"), ::testing::SizeIs(4));
  EXPECT_GT(offset(), 40.0F);
  EXPECT_NEAR(editor.get<WorldTransform2D>().matrix[2].y, before, 1.0F);
}

// The rows of the detail panel's list of changes, and pressing their buttons.
class ChangesListTest : public TemplateEditTest {
 protected:
  [[nodiscard]] flecs::entity list() const {
    flecs::entity found;
    dev::inspectorWindow(ui).world().each([&](flecs::entity e, const TextVisual& text) {
      if (text.text.starts_with("Changes to ") || text.text.starts_with("Not here, ") ||
          text.text.starts_with("Unlike in ")) {
        found = e.parent().parent().parent();  // the title is in a row in the section's header
      }
    });
    return found;
  }
  [[nodiscard]] std::vector<std::pair<std::string, flecs::entity>> rowsAndButtons() const {
    std::vector<std::pair<std::string, flecs::entity>> rows;
    const flecs::entity section = list();
    if (!section.is_valid()) {
      return rows;
    }
    shownChildren(section).back().children([&](flecs::entity row) {
      const std::vector<flecs::entity> parts = shownChildren(row);
      if (parts.size() >= 3) {  // the text, perhaps a color's swatch, Revert (Remove, Restore), Apply
        rows.emplace_back(parts[0].get<TextVisual>().text, parts[parts.size() - 2]);
      }
    });
    return rows;
  }
  [[nodiscard]] std::vector<std::string> rows() const {
    std::vector<std::string> texts;
    for (const auto& [text, button] : rowsAndButtons()) {
      texts.push_back(text + " [" + button.get<Button>().label.get<TextVisual>().text + "]");
    }
    return texts;
  }
  void press(std::size_t row) { pressIt(rowsAndButtons().at(row).second); }
  // The Apply button of the row whose text starts with `start`.
  [[nodiscard]] flecs::entity applyOf(std::string_view start) const {
    for (const auto& [text, button] : rowsAndButtons()) {
      if (text.starts_with(start)) {
        return shownChildren(button.parent()).back();
      }
    }
    return {};
  }
  void pressIt(flecs::entity button) {
    ASSERT_TRUE(button.is_valid());
    inInspector(ui, [button] {
      Click click{};
      bubble(button, click);
    });
    frame();
    frame();
  }
};

TEST_F(ChangesListTest, AFreshInstanceOrVariantHasNone) {
  chooseInTree(one);
  EXPECT_THAT(rows(), ElementsAre());
  EXPECT_THAT(changesOf(one), ::testing::IsEmpty()) << "nothing of what layout did to it";
  chooseInTree(makeVariant(world, "Red", card));
  EXPECT_THAT(rows(), ElementsAre());
  EXPECT_TRUE(says("Changes to Card (0)"));
}

TEST_F(ChangesListTest, ValuesAreShownAsPeopleReadThem) {
  one.set<LayoutItem>({.width = SizeRule::fixed(164), .height = SizeRule::percent(50)});
  card.set<LayoutItem>({});
  templateChanged(card);
  frame();
  const auto write = [this]<typename C>(const char* field, const char* json) { ASSERT_TRUE(writeField<C>(one, field, json)) << field; };
  write.operator()<BoxVisual>("color", R"({"x":0.2,"y":0.4,"z":0.6,"w":1})");
  write.operator()<BoxVisual>("size", R"({"x":12.5,"y":30})");
  write.operator()<LayoutContainer>("gap", "7.25");
  write.operator()<LayoutContainer>("align", "\"End\"");
  write.operator()<LayoutContainer>("wrap", "true");
  ASSERT_TRUE(writeField<TextVisual>(part(one, "title"), "text", R"("Say \"hi\"")"));
  chooseInTree(one);
  EXPECT_THAT(rows(), ::testing::IsSupersetOf({
                          "BoxVisual.color = #336699 [Revert]",
                          "BoxVisual.size = 12.5, 30 [Revert]",
                          "LayoutContainer.gap = 7.25 [Revert]",
                          "LayoutContainer.align = End [Revert]",
                          "LayoutContainer.wrap = yes [Revert]",
                          "LayoutItem.width = 164 px [Revert]",
                          "LayoutItem.height = 50 % [Revert]",
                          "title: TextVisual.text = \"Say \"hi\"\" [Revert]",
                      }));
  for (const std::string& row : rows()) {
    EXPECT_THAT(row, ::testing::Not(::testing::HasSubstr("{"))) << "no JSON";
  }
  // The color's row has a swatch of it; the others have none.
  for (const auto& [text, button] : rowsAndButtons()) {
    const std::vector<flecs::entity> parts = shownChildren(button.parent());
    ASSERT_EQ(parts.size(), text.starts_with("BoxVisual.color") ? 4U : 3U) << text;
    if (parts.size() == 4) {
      bool shown = false;
      parts[1].children([&](flecs::entity inside) {
        inside.children([&](flecs::entity e) {
          const BoxVisual* box = e.try_get<BoxVisual>();
          shown = shown || (box != nullptr && box->color == glm::vec4{0.2F, 0.4F, 0.6F, 1.0F});
        });
      });
      EXPECT_TRUE(shown);
    }
  }
}

// With a real font from the start: texts have widths.
class ChangesListWidthTest : public ChangesListTest {
 protected:
  void SetUp() override {
    const auto font = std::make_shared<SlugFont>(
        FontFace{testing_support::testAssets() / "fonts/Inter-Regular.ttf"},
        U"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 .,:;()[]{}+-=/#\"");
    ON_CALL(renderer, font(_)).WillByDefault(Return(font));
    ChangesListTest::SetUp();
  }
};

TEST_F(ChangesListWidthTest, ALongTitleAndItsButtonsStayInTheirPane) {
  const flecs::entity base = makeVariant(world, "CardWithALongName", card);
  const flecs::entity variant = makeVariant(world, "Tight", base);
  ASSERT_TRUE(writeField<LayoutContainer>(variant, "gap", "7"));
  chooseInTree(variant);
  // As it opens, and narrower.
  for (const float width : {760.0F, 620.0F}) {
    inInspector(ui, [this, width] {
      const flecs::entity window = dev::inspectorWindow(ui);
      window.ensure<NativeWindow>().size.x = width;
      window.modified<NativeWindow>();
    });
    for (int i = 0; i < 4; ++i) {
      frame();
    }
    ASSERT_TRUE(says("Changes to CardWithALongName (1)"));
    const flecs::entity section = list();
    flecs::entity split = section;
    while (!split.has<SplitPane>()) {
      split = split.parent();
    }
    const auto right = [](flecs::entity e) {
      return e.get<WorldTransform2D>().matrix[2].x + e.get<LayoutRect>().size.x;
    };
    ASSERT_NEAR(right(split), width - 12.0F, 1.0F) << "the window has that width";
    for (flecs::entity e = section; e != split; e = e.parent()) {
      EXPECT_LE(right(e), right(split) + 0.5F) << width;
    }
    const std::vector<flecs::entity> header = shownChildren(shownChildren(section).front());
    ASSERT_EQ(header.size(), 3U) << "the arrow with the title, Revert all changes, Apply all changes";
    for (const flecs::entity part : header) {
      EXPECT_LE(right(part), right(section) + 0.5F) << width;
    }
  }
}

TEST_F(ChangesListTest, WhatIsInViewStaysThereWhenTheListGrows) {
  compose(card, Transform2D{}, ShadowVisual{}, Themed{}, LayoutItem{}, DrawOrder{}, Draggable{}, TextVisual{});
  templateChanged(card);  // more than fits the panel
  frame();
  chooseInTree(one);
  const flecs::entity area = list().parent().parent();
  ASSERT_TRUE(area.has<ScrollContainer>());
  inInspector(ui, [area] {
    ScrollState& view = area.ensure<ScrollState>();
    view.offset.y = view.target.y = 40;
    area.modified<ScrollContainer>();
  });
  frame();
  frame();
  const flecs::entity editor = dev::detailEditor(ui, world.component<LayoutContainer>(), "gap");
  ASSERT_TRUE(editor.is_valid());
  ASSERT_EQ(area.get<ScrollState>().offset.y, 40.0F);
  const float before = editor.get<WorldTransform2D>().matrix[2].y;
  inInspector(ui, [editor] {
    editor.ensure<NumberField>().value = 9;
    editor.emit<ValueChanged>({9});
  });
  frame();
  frame();
  frame();
  frame();
  EXPECT_EQ(rows().size(), 1U);
  EXPECT_NEAR(editor.get<WorldTransform2D>().matrix[2].y, before, 1.0F) << "to the pixel";
}

TEST_F(ChangesListTest, EveryChangeOfAVariantIsListedAndTakenBackAsAStep) {
  const flecs::entity variant = makeVariant(world, "Red", card);
  const flecs::entity instance = instantiate(panel, variant);
  chooseInTree(variant);
  writeField<TextVisual>(part(variant, "title"), "text", "\"Red\"");
  part(variant, "title").add<Interactive>();
  variant.remove<BoxVisual>();
  part(variant, "bar").destruct();
  spawn(variant, TextVisual{.text = "!"}, Part{"mark"});
  templateChanged(variant);
  chooseInTree(card);
  chooseInTree(variant);
  EXPECT_TRUE(says("Changes to Card (5)"));
  const std::vector<std::string> all{"\xE2\x88\x92 BoxVisual [Restore]", "\xE2\x88\x92 bar [Restore]",
                                     "title: TextVisual.text = \"Red\" [Revert]", "+ title: Interactive [Remove]",
                                     "+ mark [Remove]"};
  EXPECT_THAT(rows(), ::testing::UnorderedElementsAreArray(all));
  const auto pressRow = [&](std::string_view start) {
    const auto shown = rowsAndButtons();
    const auto at = std::ranges::find_if(shown, [&](const auto& row) { return row.first.starts_with(start); });
    ASSERT_NE(at, shown.end()) << start;
    press(static_cast<std::size_t>(at - shown.begin()));
  };

  pressRow("\xE2\x88\x92 bar");
  EXPECT_TRUE(part(variant, "bar").is_valid());
  EXPECT_EQ(shownChildren(variant)[1], part(variant, "bar")) << "in its place, before what was added";
  EXPECT_TRUE(part(instance, "bar").is_valid()) << "in the instances, too";
  pressRow("\xE2\x88\x92 BoxVisual");
  EXPECT_EQ(variant.get<BoxVisual>().color, card.get<BoxVisual>().color);
  EXPECT_TRUE(instance.has<BoxVisual>());
  pressRow("title: ");
  EXPECT_EQ(part(instance, "title").get<TextVisual>().text, "Title");
  pressRow("+ title");
  EXPECT_FALSE(part(instance, "title").has<Interactive>());
  pressRow("+ mark");
  EXPECT_FALSE(part(instance, "mark").is_valid());
  EXPECT_THAT(rows(), ElementsAre());
  EXPECT_THAT(changesOf(variant), ::testing::IsEmpty());

  for (int i = 0; i < 5; ++i) {
    undo();
  }
  frame();
  EXPECT_THAT(rows(), ::testing::UnorderedElementsAreArray(all));
  EXPECT_EQ(part(instance, "title").get<TextVisual>().text, "Red");
  EXPECT_FALSE(part(instance, "bar").is_valid());

  // All at once, one step.
  pressButton("Revert all");
  EXPECT_THAT(changesOf(variant), ::testing::IsEmpty());
  EXPECT_THAT(shownChildren(variant), ::testing::SizeIs(2));
  undo();
  frame();
  EXPECT_THAT(rows(), ::testing::UnorderedElementsAreArray(all));
}

TEST_F(ChangesListTest, AMovedPartIsListedPutBackAndAppliedAsAStep) {
  const flecs::entity box = spawn(card, LayoutContainer{}, Part{"box"});
  templateChanged(card);
  frame();
  const flecs::entity variant = makeVariant(world, "Red", card);
  const flecs::entity instance = instantiate(panel, variant);
  const flecs::entity title = part(variant, "title");
  const std::vector<flecs::entity> before = shownChildren(variant);
  drag(title, part(variant, "box"), TreeDropPlace::Inside);
  chooseInTree(variant);
  EXPECT_THAT(rows(), ElementsAre("title: moved into box [Put back]"));
  EXPECT_EQ(part(instance, "title").parent(), part(instance, "box"));
  chooseInTree(title);
  EXPECT_TRUE(says("Unlike in Card (1)"));
  EXPECT_THAT(rows(), ElementsAre("title: moved into box [Put back]"));
  chooseInTree(variant);
  press(0);
  EXPECT_THAT(rows(), ElementsAre());
  EXPECT_EQ(shownChildren(variant), before);
  EXPECT_EQ(part(instance, "title").parent(), instance);
  undo();
  frame();
  EXPECT_THAT(rows(), ElementsAre("title: moved into box [Put back]"));

  pressIt(applyOf("title: moved"));
  EXPECT_THAT(rows(), ElementsAre());
  EXPECT_EQ(part(card, "title").parent(), box);
  EXPECT_EQ(part(one, "title").parent(), part(one, "box"));
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Apply the place of " + dev::entityShortLabel(title) + " to Card");
  undo();
  frame();
  EXPECT_EQ(shownChildren(card).front(), part(card, "title"));
  EXPECT_EQ(shownChildren(one).front(), part(one, "title"));
  EXPECT_EQ(title.parent(), part(variant, "box"));
  EXPECT_THAT(rows(), ElementsAre("title: moved into box [Put back]"));
  redo();
  frame();
  EXPECT_EQ(part(card, "title").parent(), box);
  EXPECT_THAT(rows(), ElementsAre());
  undo();
  frame();

  // Among its siblings, and into something the variant adds.
  drag(title, part(variant, "bar"), TreeDropPlace::After);
  chooseInTree(variant);
  EXPECT_THAT(rows(), ElementsAre("title: moved before box [Put back]"));
  const flecs::entity group = spawn(variant, LayoutContainer{}, Part{"group"});
  drag(title, group, TreeDropPlace::Inside);
  chooseInTree(card);
  chooseInTree(variant);
  EXPECT_THAT(rows(), ::testing::UnorderedElementsAre("+ group [Remove]", "title: moved into group [Put back]"));
  EXPECT_THAT(applyOf("title").get<Tooltip>().text, ::testing::HasSubstr("it is in \"group\" here, which Card does not have"));
  // Without the group, what was moved there goes back; all of it, too.
  const auto removeGroup = [&] {
    const auto shown = rowsAndButtons();
    pressIt(std::ranges::find_if(shown, [](const auto& row) { return row.first == "+ group"; })->second);
  };
  removeGroup();
  EXPECT_THAT(rows(), ElementsAre());
  EXPECT_EQ(shownChildren(variant), before);
  undo();
  EXPECT_EQ(title.parent(), group);
  pressButton("Revert all");
  EXPECT_EQ(shownChildren(variant), before);
  undo();
  frame();
  EXPECT_EQ(title.parent(), group);
  pressButton("Apply all");
  EXPECT_THAT(rows(), ElementsAre());
  EXPECT_EQ(part(card, "title").parent(), part(card, "group"));
  EXPECT_EQ(part(one, "title").parent(), part(one, "group"));
  undo();
  frame();
  EXPECT_FALSE(part(card, "group").is_valid());
  EXPECT_EQ(part(card, "title").parent(), card);
  EXPECT_EQ(part(one, "title").parent(), one);
  EXPECT_EQ(title.parent(), group);
}

TEST_F(ChangesListTest, ARowSelectsItsEntityWhichSaysWhatIsGoneFromIt) {
  chooseInTree(two);
  EXPECT_THAT(rows(), ElementsAre("title: TextVisual.text = \"Own\" [Revert]"));
  const flecs::entity row = rowsAndButtons().at(0).second.parent();
  inInspector(ui, [row] { row.emit<Click>({}); });
  frame();
  frame();
  EXPECT_EQ(dev::selected(ui), part(two, "title"));
  EXPECT_THAT(rows(), ElementsAre()) << "its fields are marked below";
  part(two, "title").remove<TextVisual>();
  chooseInTree(two);
  chooseInTree(part(two, "title"));
  EXPECT_TRUE(says("Not here, unlike in Card (1)"));
  EXPECT_THAT(rows(), ElementsAre("\xE2\x88\x92 TextVisual [Restore]"));
  press(0);
  EXPECT_EQ(part(two, "title").get<TextVisual>().text, "Title");
}

TEST_F(ChangesListTest, AFieldIsAppliedToTheTemplateAndUndone) {
  chooseInTree(part(two, "title"));
  pressButton("Apply");
  EXPECT_EQ(part(card, "title").get<TextVisual>().text, "Own");
  EXPECT_EQ(part(one, "title").get<TextVisual>().text, "Own");
  EXPECT_FALSE(isOverridden<TextVisual>(part(two, "title"), "text"));
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Apply TextVisual.text to Card");
  undo();
  EXPECT_EQ(part(card, "title").get<TextVisual>().text, "Title");
  EXPECT_EQ(part(one, "title").get<TextVisual>().text, "Title");
  EXPECT_EQ(part(two, "title").get<TextVisual>().text, "Own") << "its own again";
  EXPECT_TRUE(isOverridden<TextVisual>(part(two, "title"), "text"));
  EXPECT_FALSE(part(two, "title").has<TemplateOverrides>()) << "as before, not recorded";
  redo();
  EXPECT_EQ(part(one, "title").get<TextVisual>().text, "Own");
  EXPECT_FALSE(isOverridden<TextVisual>(part(two, "title"), "text"));
}

TEST_F(ChangesListTest, EveryKindOfChangeIsAppliedInOneStepAndUndone) {
  const flecs::entity variant = makeVariant(world, "Red", card);
  const flecs::entity red = instantiate(panel, variant);
  int clicks = 0;
  const flecs::entity title = part(two, "title");
  title.set<Tooltip>({.text = "Tip"});
  two.remove<BoxVisual>();
  part(two, "bar").destruct();
  const flecs::entity mark = spawn(two, TextVisual{.text = "!"}, Part{"mark"});
  mark.observe<Click>([&](Click&) { ++clicks; });
  title.set<Draggable>({.target = mark});  // which adds Interactive
  chooseInTree(two);
  const std::vector<std::string> before = rows();
  ASSERT_EQ(before.size(), 7U) << ::testing::PrintToString(before);
  const auto isBefore = [&] {
    EXPECT_THAT(rows(), ::testing::UnorderedElementsAreArray(before));
    EXPECT_TRUE(card.has<BoxVisual>());
    EXPECT_EQ(card.get<BoxVisual>().color, (glm::vec4{1, 0, 0, 1}));
    EXPECT_TRUE(part(card, "bar").is_valid());
    EXPECT_FALSE(part(card, "mark").is_valid());
    EXPECT_FALSE(part(card, "title").has<Tooltip>());
    for (const flecs::entity e : {one, red}) {
      EXPECT_EQ(e.get<BoxVisual>().color, (glm::vec4{1, 0, 0, 1}));
      EXPECT_TRUE(part(e, "bar").is_valid());
      EXPECT_FALSE(part(e, "mark").is_valid());
      EXPECT_EQ(part(e, "title").get<TextVisual>().text, "Title");
    }
    EXPECT_FALSE(two.has<BoxVisual>());
    EXPECT_FALSE(part(two, "bar").is_valid());
    EXPECT_EQ(part(two, "mark"), mark);
    EXPECT_EQ(title.get<TextVisual>().text, "Own");
    EXPECT_EQ(title.get<Draggable>().target, mark);
    EXPECT_FALSE(templateOf(mark).is_valid());
  };
  const auto isApplied = [&] {
    EXPECT_THAT(rows(), ElementsAre());
    for (const flecs::entity e : {card, variant, one, red}) {
      EXPECT_FALSE(e.has<BoxVisual>());
      EXPECT_FALSE(part(e, "bar").is_valid());
      ASSERT_TRUE(part(e, "mark").is_valid());
      EXPECT_EQ(part(e, "title").get<TextVisual>().text, "Own");
      EXPECT_EQ(part(e, "title").get<Tooltip>().text, "Tip");
      EXPECT_EQ(part(e, "title").get<Draggable>().target, part(e, "mark"));
    }
    EXPECT_EQ(part(two, "mark"), mark) << "the entity itself";
    EXPECT_EQ(templateOf(mark), card);
  };
  pressButton("Apply all");
  isApplied();
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Apply changes to Card");
  for (int i = 0; i < 2; ++i) {
    undo();
    frame();
    isBefore();
    redo();
    frame();
    isApplied();
  }
  mark.emit<Click>({});
  EXPECT_EQ(clicks, 1);
}

TEST_F(ChangesListTest, SingleChangesAreAppliedAndWhatCannotBeSaysWhy) {
  const flecs::entity free = instantiate(root, card, Floating{}, Transform2D{.position = {50, 60}});
  const flecs::entity outside = spawn(root, Transform2D{}, BoxVisual{}, Part{"outside"});
  part(free, "title").set<Draggable>({.target = outside});
  part(free, "bar").destruct();
  chooseInTree(free);
  const auto tip = [&](std::string_view start) { return applyOf(start).get<Tooltip>().text; };
  EXPECT_EQ(tip("+ title: Draggable"), "Cannot be applied: it refers to \"outside\", which Card does not have");
  EXPECT_THAT(tip("\xE2\x88\x92 bar"), ::testing::HasSubstr("Card has no file")) << "made in code";
  const std::size_t steps = dev::undoStack(ui)->undoCount();
  pressIt(applyOf("+ title: Draggable"));
  EXPECT_TRUE(says("Not applied:\n+ title: Draggable: it refers to \"outside\", which Card does not have"));
  EXPECT_FALSE(part(card, "title").has<Draggable>());
  EXPECT_EQ(dev::undoStack(ui)->undoCount(), steps) << "no step";

  pressIt(applyOf("\xE2\x88\x92 bar"));
  EXPECT_FALSE(says("Not applied"));
  EXPECT_FALSE(part(one, "bar").is_valid());
  EXPECT_THAT(dev::undoStack(ui)->undoLabel().get(), ::testing::HasSubstr("from Card"));
  undo();
  EXPECT_TRUE(part(one, "bar").is_valid());
  EXPECT_FALSE(part(free, "bar").is_valid());

  pressButton("Apply all");
  EXPECT_TRUE(says("where an instance is placed is its own"));
  EXPECT_FALSE(card.has<Floating>());
  EXPECT_FALSE(part(card, "bar").is_valid());
  EXPECT_TRUE(part(free, "title").has<Draggable>());
}

TEST_F(TemplateEditTest, AComponentTakenFromATemplateLeavesItsInstancesInTheSameFrame) {
  chooseInTree(card);
  flecs::entity remove;
  dev::inspectorWindow(ui).world().each([&](flecs::entity e, const Tooltip& tip) {
    remove = tip.text == "Remove BoxVisual" ? e : remove;
  });
  ASSERT_TRUE(remove.is_valid());
  inInspector(ui, [remove] { remove.emit<Click>({}); });
  frame();
  EXPECT_FALSE(card.has<BoxVisual>());
  EXPECT_FALSE(one.has<BoxVisual>());
  undo();
  EXPECT_EQ(one.get<BoxVisual>().color, (glm::vec4{1, 0, 0, 1}));
}

TEST_F(TemplateEditTest, ADeletedTemplatesNameTakenMeanwhileGetsANumber) {
  chooseInTree(card);
  keyInTree(Key::Delete);
  const flecs::entity other = makeTemplate(world, "Card");
  ASSERT_TRUE(other.is_valid());
  undo();
  EXPECT_EQ(std::string{card.name().c_str()}, "Card2");
  EXPECT_EQ(findTemplate(world, "Card"), other);
}

TEST_F(TemplateEditTest, ThePartsBehaviorsAskForAreChosenFromThoseThereAre) {
  struct Parts {
    PartRef heading{"heading"};
    PartRef bar{"bar"};
    PartRef icon{"icon", PartRef::Optional};
  };
  std::vector<flecs::entity> headings;
  behavior<Parts>(world, "b", [&](flecs::entity, const Parts& parts) { headings.push_back(parts.heading); });
  const flecs::entity inner = makeTemplate(world, "Inner");
  spawn(inner, TextVisual{.text = "Inner"}, Part{"label"});
  instantiate(card, inner, Part{"nested"});
  card.set<Behaviors>({.names = {"b"}});
  templateChanged(card);
  const flecs::entity variant = makeVariant(world, "Fitted", card);
  const flecs::entity shown = instantiate(root, variant);
  frame();
  EXPECT_TRUE(headings.empty());

  chooseInTree(variant);
  EXPECT_TRUE(says("needs the part \"heading\""));
  const auto list = [&](const char* name) { return dev::detailEditor(ui, world.component<Behaviors>(), "aliases." + std::string{name}); };
  ASSERT_TRUE(list("heading").is_valid());
  EXPECT_TRUE(list("icon").is_valid()) << "optional ones too";
  EXPECT_FALSE(list("other").is_valid());
  EXPECT_EQ(list("heading").get<Dropdown>().options,
            (std::vector<std::string>{"by its name", "title", "bar", "nested", "nested.label"}));
  EXPECT_EQ(list("heading").get<Dropdown>().selected, 0);

  const auto choose = [&](const char* name, int index) {
    inInspector(ui, [e = list(name), index] { e.emit<SelectionChanged>({.index = index}); });
    frame();
    frame();
  };
  choose("heading", 1);
  EXPECT_EQ(variant.get<Behaviors>().aliases, (std::vector<PartAlias>{{.name = "heading", .part = "title"}}));
  EXPECT_TRUE(card.get<Behaviors>().aliases.empty()) << "the variant only";
  EXPECT_EQ(list("heading").get<Dropdown>().selected, 1);
  EXPECT_FALSE(says("needs the part"));
  ASSERT_FALSE(headings.empty());
  EXPECT_EQ(headings.back(), part(shown, "title"));

  choose("heading", 4);
  EXPECT_EQ(headings.back(), part(shown, "nested.label"));
  undo();
  EXPECT_EQ(headings.back(), part(shown, "title"));
  choose("heading", 0);
  EXPECT_TRUE(variant.get<Behaviors>().aliases.empty());
  EXPECT_TRUE(says("needs the part \"heading\""));

  // An alias for a part that is gone is still shown, and what it stood for can be chosen anew.
  writeField<Behaviors>(variant, "aliases", R"([{"name": "heading", "part": "old"}])");
  chooseInTree(card);
  chooseInTree(variant);
  EXPECT_EQ(list("heading").get<Dropdown>().selected, -1);
  EXPECT_EQ(list("heading").get<Dropdown>().placeholder, "old (missing)");
}

TEST_F(TemplateEditTest, TheRenderViewShowsAnInstanceWhoseHandlesEditTheTemplate) {
  int runs = 0;
  struct Parts {
    PartRef gone{"gone"};
  };
  behavior<Parts>(world, "b", [&](flecs::entity, const Parts&) { ++runs; });
  card.set<Behaviors>({{"b"}}).set<Persist>({"card"});
  templateChanged(card);
  const flecs::entity bar = part(card, "bar");
  chooseInTree(bar);
  EXPECT_TRUE(says("needs the part \"gone\"")) << "problems of the template";
  const flecs::entity shown = preview();
  ASSERT_TRUE(shown.is_valid());
  EXPECT_EQ(templateOf(shown), card);
  EXPECT_FALSE(shown.has<Persist>());
  EXPECT_FALSE(shown.has<BehaviorErrors>());
  EXPECT_FALSE(dev::handlePosition(ui, dev::Handle::Right).has_value()) << "it is not in the application";
  ASSERT_TRUE(dev::renderViewTransform(ui).has_value());
  const std::optional<glm::vec2> right = dev::renderViewHandlePosition(ui, dev::Handle::Right);
  ASSERT_TRUE(right.has_value());
  const float zoom = (*dev::renderViewTransform(ui))[0][0];

  const flecs::entity view = dev::renderView(ui);
  const auto hold = [&](glm::vec2 at, bool released) {
    inInspector(ui, [view, at, released] { view.emit<PointerHeld>({.position = at, .released = released}); });
    frame();
  };
  hold(*right, false);
  hold(*right + glm::vec2{10.0F * zoom, 0}, false);
  // While dragging: the template, and with it the preview and the other instances.
  EXPECT_EQ(bar.get<LayoutItem>().width.value, 40.0F);
  EXPECT_EQ(part(shown, "bar").get<LayoutItem>().width.value, 40.0F);
  EXPECT_EQ(part(one, "bar").get<LayoutItem>().width.value, 40.0F);
  EXPECT_EQ(part(one, "bar").get<LayoutRect>().size.x, 40.0F) << "laid out in the same frame";
  EXPECT_FALSE(dev::undoStack(ui)->canUndo().get()) << "a step at the release";
  hold(*right + glm::vec2{10.0F * zoom, 0}, true);
  frame();
  EXPECT_EQ(dev::selected(ui), bar);
  EXPECT_EQ(bar.get<LayoutItem>().width.value, 40.0F);
  EXPECT_EQ(part(one, "bar").get<LayoutItem>().width.value, 40.0F);
  EXPECT_EQ(part(shown, "bar").get<LayoutItem>().width.value, 40.0F);
  EXPECT_FALSE(isOverridden<LayoutItem>(part(shown, "bar"), "width"));
  undo();
  frame();
  EXPECT_EQ(part(one, "bar").get<LayoutItem>().width.value, 30.0F);
  EXPECT_EQ(part(shown, "bar").get<LayoutItem>().width.value, 30.0F);
  EXPECT_EQ(runs, 0);

  // Closing the Inspector takes the preview away.
  dev::setEnabled(ui, false);
  frame();
  frame();
  EXPECT_FALSE(preview().is_valid());
}

// A free, turned dot of a template, dragged in the preview.
TEST_F(TemplateEditTest, ADragInThePreviewIsOneStepAndLeavesNothingWhenItIsCanceled) {
  const Transform2D placed{.position = {10.1F, 20.3F}, .rotation = 0.3F, .scale = {1.1F, 0.7F}};
  spawn(card, Floating{}, placed, BoxVisual{.size = {60, 60}}, Part{"dot"});
  templateChanged(card);
  frame();
  const flecs::entity dot = part(card, "dot");
  const flecs::entity follower = part(one, "dot");
  part(two, "dot").ensure<Transform2D>().rotation = 1.0F;  // its own
  chooseInTree(dot);
  const flecs::entity shown = part(preview(), "dot");
  ASSERT_TRUE(shown.is_valid());
  const auto same = [](const Transform2D& now, const Transform2D& before) {
    return now.position == before.position && now.rotation == before.rotation && now.scale == before.scale;
  };
  const flecs::entity view = dev::renderView(ui);
  const auto hold = [&](glm::vec2 at, bool released = false) {
    inInspector(ui, [view, at, released] { view.emit<PointerHeld>({.position = at, .released = released}); });
    frame();
  };
  int written = 0;
  flecs::observer sets =
      world.observer<const Transform2D>().with(flecs::Prefab).event(flecs::OnSet).each([&](flecs::entity e, const Transform2D&) {
        written += e == dot ? 1 : 0;
      });

  for (const dev::Handle which : {dev::Handle::Move, dev::Handle::Rotate, dev::Handle::BottomRight}) {
    const glm::vec2 beside = which == dev::Handle::Move ? glm::vec2{12, 12} : glm::vec2{0};  // not on the pivot
    const glm::vec2 from = *dev::renderViewHandlePosition(ui, which) + beside;
    written = 0;
    hold(from);
    EXPECT_EQ(written, 0) << "a press changes nothing";
    hold(from + glm::vec2{20, 14});
    const Transform2D during = dot.get<Transform2D>();
    EXPECT_FALSE(same(during, placed));
    EXPECT_TRUE(same(follower.get<Transform2D>(), during));
    EXPECT_TRUE(same(shown.get<Transform2D>(), during));
    EXPECT_EQ(part(two, "dot").get<Transform2D>().rotation, 1.0F);
    EXPECT_THAT(changesOf(preview()), ::testing::IsEmpty());
    EXPECT_GT(written, 0);
    written = 0;
    hold(from + glm::vec2{20, 14});
    EXPECT_EQ(written, 0) << "held still";
    // Escape: exactly what it was, everywhere, without a step.
    system.made.front()->events = {press(Key::Escape)};
    frame();
    system.made.front()->events.clear();
    frame();
    EXPECT_TRUE(same(dot.get<Transform2D>(), placed));
    EXPECT_TRUE(same(follower.get<Transform2D>(), placed));
    EXPECT_TRUE(same(shown.get<Transform2D>(), placed));
    EXPECT_THAT(changesOf(preview()), ::testing::IsEmpty());
    hold(from, true);
    EXPECT_FALSE(dev::undoStack(ui)->canUndo().get());
  }

  // Released: one step for the drag.
  const glm::vec2 corner = *dev::renderViewHandlePosition(ui, dev::Handle::BottomRight);
  hold(corner);
  hold(corner + glm::vec2{10, 10});
  hold(corner + glm::vec2{30, 20});
  hold(corner + glm::vec2{30, 20}, true);
  const Transform2D after = dot.get<Transform2D>();
  EXPECT_FALSE(same(after, placed));
  undo();
  EXPECT_TRUE(same(dot.get<Transform2D>(), placed));
  EXPECT_TRUE(same(follower.get<Transform2D>(), placed));
  EXPECT_FALSE(dev::undoStack(ui)->canUndo().get());
  redo();
  EXPECT_TRUE(same(follower.get<Transform2D>(), after));
  undo();
  frame();

  sets.destruct();

  // The Inspector closes in the middle of one.
  const glm::vec2 again = *dev::renderViewHandlePosition(ui, dev::Handle::BottomRight);
  hold(again);
  hold(again + glm::vec2{30, 20});
  EXPECT_FALSE(same(follower.get<Transform2D>(), placed));
  dev::setEnabled(ui, false);
  frame();
  frame();
  EXPECT_TRUE(same(dot.get<Transform2D>(), placed));
  EXPECT_TRUE(same(follower.get<Transform2D>(), placed));
  EXPECT_FALSE(dev::undoStack(ui)->canUndo().get());
}

// What layout did to the preview during a drag is no change of the template.
TEST_F(TemplateEditTest, AResizeInThePreviewLeavesPositionsToLayout) {
  card.set<LayoutContainer>({.align = LayoutAlign::Center});
  card.set<LayoutItem>({SizeRule::fixed(200), SizeRule::fixed(100)});
  templateChanged(card);
  const flecs::entity bar = part(card, "bar");
  chooseInTree(bar);
  const glm::vec2 before = bar.get<Transform2D>().position;
  const flecs::entity view = dev::renderView(ui);
  const auto hold = [&](glm::vec2 at, bool released) {
    inInspector(ui, [view, at, released] { view.emit<PointerHeld>({.position = at, .released = released}); });
    frame();
  };
  const glm::vec2 right = *dev::renderViewHandlePosition(ui, dev::Handle::Right);
  const float placed = part(preview(), "bar").get<Transform2D>().position.x;
  hold(right, false);
  hold(right + glm::vec2{40, 0}, false);
  EXPECT_LT(part(preview(), "bar").get<Transform2D>().position.x, placed) << "centered anew";
  hold(right + glm::vec2{40, 0}, true);
  EXPECT_GT(bar.get<LayoutItem>().width.value, 30.0F);
  EXPECT_EQ(bar.get<Transform2D>().position, before);
  EXPECT_THAT(changesOf(preview()), ::testing::IsEmpty());
}

TEST_F(TemplateEditTest, AGroupsVersionIsPreviewedAsItselfWhateverIsShown) {
  const flecs::entity group = makeTemplateGroup(world, "Fantasy");
  const flecs::entity version = makeGroupTemplate(group, "Card", TextVisual{.text = "Ornate"}, Transform2D{});
  chooseInTree(version);
  EXPECT_EQ(templateOf(preview()), version) << "the regular one is shown in the scene";
  enableTemplateGroup(group);
  frame();
  frame();
  EXPECT_EQ(templateOf(one), version);
  EXPECT_EQ(templateOf(preview()), version);
  chooseInTree(card);
  EXPECT_EQ(templateOf(preview()), card);
  frame();
  EXPECT_EQ(templateOf(preview()), card);
}

TEST_F(TemplateEditTest, ATemplateGroupIsMadeFilledAndEnabled) {
  const auto field = [&](const std::string& placeholder) {
    flecs::entity found;
    dev::inspectorWindow(ui).world().each(
        [&](flecs::entity e, const TextField& f) { found = f.placeholder == placeholder ? e : found; });
    return found;
  };
  const auto rename = [&](const std::string& name) {
    inInspector(ui, [field = field("Group name"), text = name] {
      field.ensure<TextField>().text = text;
      field.emit<TextSubmitted>();
    });
    frame();
    frame();
  };
  const auto box = [&] {
    flecs::entity found;
    dev::inspectorWindow(ui).world().each(
        [&](flecs::entity e, const Checkbox& c) { found = c.label.starts_with("Enabled") ? e : found; });
    return found;
  };
  const auto toggle = [&] {
    inInspector(ui, [e = box()] { e.emit<Click>({}); });
    frame();
    frame();
  };
  chooseInTree(card);
  openGroups();
  pressButton("New group");
  const flecs::entity group = findTemplateGroup(world, "Group");
  ASSERT_TRUE(group.is_valid());
  rename("Not one");
  EXPECT_TRUE(says("Not a free name for a template group"));
  rename("Fantasy");
  EXPECT_EQ(findTemplateGroup(world, "Fantasy"), group);
  undo();
  EXPECT_EQ(findTemplateGroup(world, "Group"), group);
  redo();

  // A variant of the regular one: not shown until the group is enabled.
  pressButton("Add version");
  const flecs::entity version = findGroupTemplate(group, "Card");
  ASSERT_TRUE(version.is_valid());
  EXPECT_EQ(dev::selected(ui), version);
  EXPECT_EQ(baseOf(version), card);
  EXPECT_THAT(templateRows(), ::testing::Contains("Fantasy / Card : Card"));
  ASSERT_TRUE(writeField<TextVisual>(part(version, "title"), "text", "\"Rune\""));
  frame();
  EXPECT_EQ(part(one, "title").get<TextVisual>().text, "Title");
  toggle();
  EXPECT_EQ(templateOf(one), version);
  EXPECT_EQ(part(one, "title").get<TextVisual>().text, "Rune");
  EXPECT_EQ(part(two, "title").get<TextVisual>().text, "Own");
  EXPECT_TRUE(box().get<Checkbox>().checked);
  EXPECT_THAT(templateRows(), ::testing::Contains("Fantasy / Card : Card (shown)"));
  undo();
  frame();
  EXPECT_EQ(templateOf(one), card);
  EXPECT_FALSE(box().get<Checkbox>().checked);
  redo();
  chooseInTree(card);
  pressButton("Add version");
  EXPECT_TRUE(says("Fantasy / Card is there already"));
  EXPECT_EQ(dev::selected(ui), version);

  // It can be deleted while it is shown: the regular one is, then; also by undoing its step.
  keyInTree(Key::Delete);
  frame();
  EXPECT_FALSE(findGroupTemplate(group, "Card").is_valid());
  EXPECT_EQ(templateOf(one), card);
  EXPECT_EQ(part(one, "title").get<TextVisual>().text, "Title");
  EXPECT_EQ(part(two, "title").get<TextVisual>().text, "Own");
  undo();
  frame();
  EXPECT_EQ(templateOf(one), version);
  EXPECT_EQ(part(two, "title").get<TextVisual>().text, "Own");
  // The regular one is its base.
  chooseInTree(card);
  keyInTree(Key::Delete);
  EXPECT_TRUE(says("Fantasy / Card is a variant of Card"));

  // The theme's groups are told apart from the program's; all steps can be undone.
  toggle();
  setThemeTemplateGroups(world, currentTheme(world), {"Fantasy"});
  frame();
  frame();
  EXPECT_EQ(box().get<Checkbox>().label, "Enabled (by theme)");
  EXPECT_FALSE(box().get<Checkbox>().checked);
  setThemeTemplateGroups(world, currentTheme(world), {});
  while (dev::undoStack(ui)->canUndo().get()) {
    undo();
  }
  frame();
  EXPECT_THAT(templateGroupsOf(world), ::testing::IsEmpty());
  EXPECT_EQ(templateOf(one), card);
  while (dev::undoStack(ui)->canRedo().get()) {
    redo();
  }
  frame();
  EXPECT_THAT(templateGroupsOf(world), ElementsAre(group));
  EXPECT_EQ(findGroupTemplate(group, "Card"), version);
}

TEST_F(TemplateEditTest, WhatThereIsForTemplateGroupsIsFoldedUntilThereAreSome) {
  chooseInTree(card);
  const auto shows = [&](std::string_view label) {
    return dev::isShown(findInInspector<TextVisual>(ui, [label](const TextVisual& t) { return t.text == label; }));
  };
  EXPECT_FALSE(shows("New group"));
  // A version is selected: its group's settings show.
  const flecs::entity group = makeTemplateGroup(world, "Fantasy");
  frame();
  EXPECT_FALSE(shows("New group")) << "folded by hand or not yet opened: stays so";
  const flecs::entity version = makeGroupVariant(group, card);
  ASSERT_TRUE(version.is_valid());
  dev::select(ui, version);
  frame();
  frame();
  EXPECT_TRUE(shows("New group"));
  EXPECT_TRUE(shows("Add version"));
  EXPECT_TRUE(says("Template groups (1)"));
}

TEST_F(TemplateSaveTest, SaveStandsOutWhileTheSelectedTemplateIsUnsaved) {
  write("plain.plum", "node(\"Plain\", TextVisual{.text = \"A\"})\n");
  dev::watchTemplates(world, {.directory = path, .files = {}}, {.reloaded = [](const dev::TemplateReload&) {}});
  const flecs::entity plain = findTemplate(world, "Plain");
  chooseInTree(plain);
  const auto role = [&] {
    // The Templates tab's, whose row has New too.
    const flecs::entity variant = findInInspector<TextVisual>(ui, [](const TextVisual& t) { return t.text == "New variant"; }).parent();
    std::optional<ThemeColor> found;
    variant.parent().children([&](flecs::entity e) {
      found = e.get<Button>().label.get<TextVisual>().text == "Save" ? e.get<Themed>().box : found;
    });
    return found;
  };
  EXPECT_EQ(role(), ThemeColor::Raised);
  const flecs::entity editor = dev::detailEditor(ui, world.component<TextVisual>(), "text");
  ASSERT_TRUE(editor.is_valid());
  inInspector(ui, [editor] {
    editor.ensure<TextField>().text = "Edited";
    editor.emit<TextChanged>();
  });
  frame();
  frame();
  EXPECT_EQ(role(), ThemeColor::Accent);
  EXPECT_THAT(templateRows(), ::testing::Contains(::testing::StartsWith("Plain \u2022")));
  pressButton("Save");
  EXPECT_EQ(role(), ThemeColor::Raised);
}

TEST_F(TemplateEditTest, AGroupsCopyFollowsNothingAndCannotContainItself) {
  const flecs::entity bar = makeTemplate(world, "Bar", LayoutContainer{});
  instantiate(bar, card);
  const flecs::entity group = makeTemplateGroup(world, "Fantasy");
  enableTemplateGroup(group);
  chooseInTree(card);
  openGroups();
  pressButton("Add copy");
  const flecs::entity version = findGroupTemplate(group, "Card");
  ASSERT_TRUE(version.is_valid());
  EXPECT_FALSE(baseOf(version).is_valid());
  EXPECT_EQ(templateOf(one), version);
  EXPECT_EQ(part(two, "title").get<TextVisual>().text, "Own");
  EXPECT_EQ(templateRows().back(), "Fantasy / Card (shown)");
  // Neither its regular version nor what contains that may go into it.
  const std::vector<MenuItem> items = dev::treeMenuItems(version, {})[1].submenu;
  ASSERT_EQ(items.size(), 2U);
  EXPECT_FALSE(items[0].enabled) << items[0].label;
  EXPECT_FALSE(items[1].enabled) << items[1].label;
  // While it is shown in Bar the regular one is still what Bar uses.
  chooseInTree(card);
  keyInTree(Key::Delete);
  EXPECT_TRUE(says("Bar uses Card"));
}

TEST_F(TemplateEditTest, ThePreviewIsAsLargeAsItsContentAndEachTemplateIsFitted) {
  const auto zoom = [&] { return (*dev::renderViewTransform(ui))[0][0]; };
  // Without a LayoutItem, and one that grows: in the application a container around them
  // gives them their size; the preview must not fill the window (800 x 600) with them.
  const flecs::entity bare = makeTemplate(world, "Bare", LayoutContainer{.padding = {5, 5, 5, 5}}, BoxVisual{});
  spawn(bare, LayoutItem{SizeRule::fixed(40), SizeRule::fixed(20)}, BoxVisual{});
  const flecs::entity growing = makeTemplate(world, "Growing", LayoutContainer{}, BoxVisual{},
                                             LayoutItem{SizeRule::grow(), SizeRule::grow()});
  spawn(growing, LayoutItem{SizeRule::fixed(40), SizeRule::fixed(20)}, BoxVisual{});
  chooseInTree(bare);
  EXPECT_EQ(preview().get<LayoutRect>().size, glm::vec2(50, 30));
  const float fitted = zoom();
  EXPECT_GT(fitted, 1.0F);
  chooseInTree(growing);
  EXPECT_EQ(preview().get<LayoutRect>().size, glm::vec2(40, 20));

  // Zoomed out by hand; the next template is fitted, and the first again after it.
  const flecs::entity view = dev::renderView(ui);
  inInspector(ui, [view] {
    WheelTurned wheel{.steps = {0, -10}, .position = {400, 400}, .local = {}, .modifiers = {.control = true}};
    view.emit<WheelTurned>(wheel);
  });
  frame();
  ASSERT_LT(zoom(), 1.0F);
  chooseInTree(bare);
  EXPECT_FLOAT_EQ(zoom(), fitted);

  // Not laid out: as large as its visual says.
  const flecs::entity box = makeTemplate(world, "Box", BoxVisual{.size = {60, 30}}, Transform2D{});
  chooseInTree(box);
  EXPECT_FALSE(preview().has<LayoutRect>());
  EXPECT_GT(zoom(), 1.0F);
}

TEST_F(TemplateEditTest, ReorderingInATemplateShowsInItsInstances) {
  const flecs::entity inner = spawn(card, LayoutContainer{.direction = LayoutDirection::Column}, Part{"inner"});
  const auto row = [&](const char* name) {
    return spawn(inner, BoxVisual{}, LayoutItem{SizeRule::fixed(10), SizeRule::fixed(10)}, Part{name});
  };
  const flecs::entity first = row("first");
  row("second");
  templateChanged(card);
  frame();
  frame();
  const auto at = [](flecs::entity instance, const char* name) { return part(instance, name).get<Transform2D>().position; };
  ASSERT_LT(at(one, "first").y, at(one, "second").y);
  ASSERT_LT(at(one, "title").y, at(one, "bar").y);

  chooseInTree(part(card, "title"));
  keyInTree(Key::Down, {.alt = true});
  EXPECT_LT(at(one, "bar").y, at(one, "title").y);
  EXPECT_LT(at(two, "bar").y, at(two, "title").y) << "its title has a text of its own";

  chooseInTree(first);
  keyInTree(Key::Down, {.alt = true});
  EXPECT_LT(at(one, "second").y, at(one, "first").y) << "in a container inside";
  undo();
  frame();
  EXPECT_LT(at(one, "first").y, at(one, "second").y);
}

// --- Several entities ---

class SeveralEditTest : public StructureEditTest {
 protected:
  void SetUp() override {
    StructureEditTest::SetUp();
    c = spawn(panel, Transform2D{.rotation = 0.4F}, BoxVisual{.size = {20, 20}}, LayoutItem{SizeRule::fixed(20), SizeRule::fixed(20)});
    d = spawn(panel, BoxVisual{.size = {20, 20}}, LayoutItem{SizeRule::fixed(20), SizeRule::fixed(20)});
    inA = spawn(a, BoxVisual{.size = {5, 5}});
    frame();
  }
  void chooseSeveral(const std::vector<flecs::entity>& entities) {
    dev::selectSeveral(ui, entities);
    frame();
    frame();
  }
  // The keys the entity tree has chosen, as entities.
  std::vector<flecs::entity> chosenInTree() {
    std::vector<flecs::entity> found;
    for (const std::uint64_t key : dev::entityTree(ui).get<TreeView>().selection.keys) {
      found.emplace_back(world, key);
    }
    return found;
  }
  bool says(std::string_view text) {
    return std::ranges::any_of(inspectorTexts(), [&](const std::string& t) { return t.contains(text); });
  }
  std::size_t steps() { return dev::undoStack(ui)->undoCount(); }

  flecs::entity c;
  flecs::entity d;
  flecs::entity inA;
};

TEST_F(SeveralEditTest, ShiftAndTheArrowsSelectSeveralInTheTree) {
  chooseInTree(b);
  keyInTree(Key::Down, {.shift = true});
  EXPECT_THAT(dev::selectedAll(ui), ::testing::UnorderedElementsAre(b, c));
  EXPECT_EQ(dev::selected(ui), c) << "the row the keys are at is the current one";
  keyInTree(Key::Down, {.shift = true});
  EXPECT_THAT(dev::selectedAll(ui), ::testing::UnorderedElementsAre(b, c, d));
  keyInTree(Key::Up);
  EXPECT_THAT(dev::selectedAll(ui), ElementsAre(c));
  // From code, the tree shows them, their ancestors open.
  chooseSeveral({inA, d});
  EXPECT_THAT(chosenInTree(), ::testing::UnorderedElementsAre(inA, d));
  // One of them goes: the rest stays selected.
  inA.destruct();
  frame();
  EXPECT_THAT(dev::selectedAll(ui), ElementsAre(d));
}

TEST_F(SeveralEditTest, DeleteTakesAllInOneStepAndUndoPutsThemBack) {
  chooseSeveral({d, a, inA});  // inA goes with a
  keyInTree(Key::Delete);
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{b, c}));
  EXPECT_EQ(steps(), 1U);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Delete 2 entities");
  EXPECT_EQ(dev::selected(ui), panel);
  undo();
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{a, b, c, d}));
  EXPECT_EQ(inA.parent(), a);
  redo();
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{b, c}));
}

TEST_F(SeveralEditTest, DuplicateAndCopyKeepTheOrderOfTheTree) {
  chooseSeveral({c, a});
  keyInTree(Key::D, primary());
  std::vector<flecs::entity> now = shownChildren(panel);
  ASSERT_EQ(now.size(), 6U);
  EXPECT_EQ(now[0], a);
  EXPECT_EQ(now[2], b);
  EXPECT_EQ(now[3], c);
  EXPECT_THAT(dev::selectedAll(ui), ElementsAre(now[1], now[4])) << "the copies are selected";
  EXPECT_EQ(now[4].get<Transform2D>().rotation, 0.4F);
  EXPECT_EQ(steps(), 1U);
  undo();
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{a, b, c, d}));

  chooseSeveral({d, c});
  keyInTree(Key::C, primary());
  chooseInTree(b);
  keyInTree(Key::V, primary());
  EXPECT_EQ(shownChildren(b).size(), 2U);
  EXPECT_EQ(shownChildren(b)[0].get<Transform2D>().rotation, 0.4F) << "c first, as in the tree";
  undo();
  // Cut and paste moves them.
  chooseSeveral({c, d});
  keyInTree(Key::X, primary());
  chooseInTree(b);
  keyInTree(Key::V, primary());
  EXPECT_EQ(shownChildren(b), (std::vector<flecs::entity>{c, d}));
  EXPECT_THAT(dev::selectedAll(ui), ElementsAre(c, d));
  undo();
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{a, b, c, d}));
}

TEST_F(SeveralEditTest, ADropAndTheArrowsMoveAllSideBySide) {
  const flecs::entity tree = dev::entityTree(ui);
  chooseSeveral({a, c});
  inInspector(ui, [&] {
    tree.emit<TreeMoveRequested>({.key = c.id(), .target = d.id(), .place = TreeDropPlace::After, .keys = {a.id(), c.id()}});
  });
  frame();
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{b, d, a, c}));
  EXPECT_EQ(steps(), 1U);
  undo();
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{a, b, c, d}));
  frame();
  keyInTree(Key::Down, {.alt = true});  // the tree's own keys
  EXPECT_EQ(steps(), 1U);
  EXPECT_EQ(shownChildren(panel).size(), 4U);
  undo();
  // Move down of the menu: each past its next sibling, those at the end stay.
  chooseSeveral({a, c, d});
  choose({9});
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{b, a, c, d}));
  EXPECT_EQ(steps(), 1U);
}

TEST_F(SeveralEditTest, WhatCannotBeDoneForOneIsRefusedForAllWithTheReason) {
  chooseSeveral({b, root});
  keyInTree(Key::Delete);
  EXPECT_EQ(shownChildren(panel).size(), 4U) << "the root is an ancestor of b: it counts alone";
  EXPECT_TRUE(says("is the root of the tree."));
  const flecs::entity check = spawn(panel, Checkbox{.label = "On"}, LayoutItem{});
  frame();
  flecs::entity part;
  check.children([&](flecs::entity child) { part = child.has<WidgetPart>() ? child : part; });
  ASSERT_TRUE(part.is_valid());
  chooseSeveral({b, part});
  EXPECT_FALSE(says("is the root of the tree.")) << "said until something else is selected";
  keyInTree(Key::Delete);
  EXPECT_TRUE(says("is part of a widget"));
  EXPECT_EQ(shownChildren(panel).size(), 5U);
  EXPECT_EQ(steps(), 0U);
  // One place to paste into.
  chooseSeveral({a, b});
  keyInTree(Key::C, primary());
  keyInTree(Key::V, primary());
  EXPECT_TRUE(says("Select one entity to paste into."));
  EXPECT_EQ(steps(), 0U);
}

TEST_F(SeveralEditTest, TemplatesGoWithTheOnesThatUseThem) {
  const flecs::entity inner = makeTemplate(world, "Inner", BoxVisual{.size = {5, 5}});
  const flecs::entity outer = makeTemplate(world, "Outer", LayoutContainer{});
  instantiate(outer, inner);
  const flecs::entity third = makeTemplate(world, "Third", BoxVisual{});
  frame();
  chooseSeveral({inner, third});
  keyInTree(Key::Delete);
  EXPECT_TRUE(inner.has<Template>() && third.has<Template>());
  EXPECT_TRUE(says("Outer uses Inner"));
  chooseSeveral({inner, outer});
  keyInTree(Key::Delete);
  EXPECT_FALSE(inner.has<Template>() || outer.has<Template>());
  EXPECT_EQ(steps(), 1U);
  undo();
  EXPECT_TRUE(inner.has<Template>() && outer.has<Template>());
  EXPECT_TRUE(usesTemplate(outer, inner));
}

}  // namespace
}  // namespace plum

#endif
