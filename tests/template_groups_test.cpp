// SPDX-License-Identifier: MPL-2.0
// Template groups (plum/ecs/template_groups.hpp): which version is shown, and what happens to
// instances, in the scene and inside templates, when another one is.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <functional>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "plum/ecs/advanced.hpp"
#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/template_file.hpp"
#include "plum/ecs/template_groups.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/themes.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/settings/settings_store.hpp"
#include "ui_fixture.hpp"

namespace {

using namespace plum;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Return;

class TemplateGroupsTest : public plum::testing_support::UiFixture {
 protected:
  TemplateGroupsTest() { root.set<LayoutContainer>({.direction = LayoutDirection::Column}); }
  void SetUp() override {
    ON_CALL(renderer, contentScale()).WillByDefault(Return(1.0F));
    button = makeTemplate(world, "Button", LayoutContainer{}, BoxVisual{.size = {80, 24}});
    spawn(button, TextVisual{.text = "Label"}, Part{"label"});
    spawn(button, TextVisual{.text = "Icon"}, Part{"icon"});
    fantasy = makeTemplateGroup(world, "Fantasy");
  }
  void frame() { ui.update(root, {}, renderer); }
  void show(flecs::entity group, bool on = true) {
    enableTemplateGroup(group, on);
    frame();
  }

  // The label inside a frame, another text, no icon.
  flecs::entity makeOrnate(flecs::entity group, const std::string& text = "Ornate") {
    const flecs::entity made = makeGroupTemplate(group, "Button", LayoutContainer{}, BoxVisual{.size = {100, 40}});
    const flecs::entity border = spawn(made, LayoutContainer{}, Part{"frame"});
    spawn(border, TextVisual{.text = text}, Part{"label"});
    return made;
  }
  static std::string text(flecs::entity instance, std::string_view path) {
    const flecs::entity found = part(instance, path);
    return found.is_valid() ? found.get<TextVisual>().text : "-";
  }
  static void setText(flecs::entity instance, std::string_view path, std::string value) {
    part(instance, path).ensure<TextVisual>().text = std::move(value);
    part(instance, path).modified<TextVisual>();
  }
  static int count(flecs::entity e) {
    int n = 1;
    e.children([&](flecs::entity c) { n += count(c); });
    return n;
  }

  flecs::entity button;
  flecs::entity fantasy;
};

TEST_F(TemplateGroupsTest, InstancesFollowAGroupAndComeBack) {
  const flecs::entity ornate = makeOrnate(fantasy);
  const flecs::entity one = instantiate(root, button);
  frame();
  EXPECT_EQ(text(one, "label"), "Label");
  const flecs::entity label = part(one, "label");
  show(fantasy);
  EXPECT_TRUE(isTemplateGroupEnabled(fantasy));
  EXPECT_EQ(shownTemplate(button), ornate);
  EXPECT_EQ(templateOf(one), ornate);
  EXPECT_EQ(text(one, "label"), "Ornate");
  EXPECT_EQ(part(one, "label"), label) << "the same entity, also below another parent";
  EXPECT_EQ(label.parent(), part(one, "frame"));
  EXPECT_FALSE(part(one, "icon").is_valid());
  EXPECT_EQ(one.get<BoxVisual>().size, glm::vec2(100, 40));
  EXPECT_EQ(count(one), 3);
  const flecs::entity two = instantiate(root, button);
  EXPECT_EQ(templateOf(two), ornate) << "new ones are of the version shown";

  show(fantasy, false);
  EXPECT_EQ(shownTemplate(button), button);
  for (const flecs::entity e : {one, two}) {
    EXPECT_EQ(templateOf(e), button);
    EXPECT_EQ(text(e, "label"), "Label");
    EXPECT_EQ(text(e, "icon"), "Icon");
    EXPECT_FALSE(part(e, "frame").is_valid());
    EXPECT_EQ(e.get<BoxVisual>().size, glm::vec2(80, 24));
    EXPECT_EQ(count(e), 3);
    EXPECT_THAT(changesOf(e), IsEmpty());
  }
  EXPECT_EQ(part(one, "label"), label);
}

TEST_F(TemplateGroupsTest, TheHighestEnabledPriorityIsShownWhateverTheOrder) {
  const flecs::entity high = makeTemplateGroup(world, "High", 5);
  const flecs::entity low = makeTemplateGroup(world, "Low", -1);
  const flecs::entity later = makeTemplateGroup(world, "Another");
  makeOrnate(fantasy, "fantasy");
  makeOrnate(high, "high");
  makeOrnate(low, "low");
  makeOrnate(later, "later");
  const flecs::entity one = instantiate(root, button);
  show(high);
  show(low);
  EXPECT_EQ(text(one, "label"), "high");
  show(high, false);
  EXPECT_EQ(text(one, "label"), "low") << "the next one, not the regular one";
  enableTemplateGroup(later);
  show(fantasy);
  EXPECT_EQ(text(one, "label"), "later") << "of the same priority the first by name";
  EXPECT_THAT(templateGroupProblems(world),
              ElementsAre(HasSubstr("\"Another\" and \"Fantasy\" have the same priority and both a version of \"Button\"")));
  setTemplateGroupPriority(later, 1);
  frame();
  EXPECT_EQ(text(one, "label"), "later");
  EXPECT_THAT(templateGroupProblems(world), IsEmpty()) << "settled, though the order is the same";
  show(later, false);
  EXPECT_EQ(text(one, "label"), "fantasy");
  EXPECT_THAT(templateGroupsOf(world), ElementsAre(fantasy, high, low, later));
}

TEST_F(TemplateGroupsTest, WhatAnInstanceChangedStaysItsOwn) {
  makeOrnate(fantasy);
  const flecs::entity one = instantiate(root, button);
  const flecs::entity same = instantiate(root, button);
  setText(one, "label", "Mine");
  setText(same, "label", "Ornate");  // happens to be what the other version says
  int clicks = 0;
  part(one, "label").observe<Click>([&](Click&) { ++clicks; });
  const flecs::entity own = spawn(one, TextVisual{.text = "Added"});
  for (int round = 0; round < 2; ++round) {
    show(fantasy);
    EXPECT_EQ(text(one, "label"), "Mine");
    EXPECT_EQ(text(same, "label"), "Ornate");
    show(fantasy, false);
    EXPECT_EQ(text(one, "label"), "Mine");
    EXPECT_EQ(text(same, "label"), "Ornate");
  }
  EXPECT_TRUE(own.is_alive());
  part(one, "label").emit<Click>({});
  EXPECT_EQ(clicks, 1);
}

TEST_F(TemplateGroupsTest, AComponentTheOtherVersionLacksStaysWhenChanged) {
  part(button, "label").set<BoxVisual>({.size = {10, 10}});
  makeOrnate(fantasy);
  const flecs::entity plain = instantiate(root, button);
  const flecs::entity changed = instantiate(root, button);
  part(changed, "label").set<BoxVisual>({.size = {10, 10}, .color = {1, 0, 0, 1}});
  show(fantasy);
  EXPECT_FALSE(part(plain, "label").has<BoxVisual>());
  EXPECT_TRUE(part(changed, "label").has<BoxVisual>());
  show(fantasy, false);
  EXPECT_TRUE(part(plain, "label").has<BoxVisual>());
  EXPECT_EQ(part(changed, "label").get<BoxVisual>().color, glm::vec4(1, 0, 0, 1));
}

TEST_F(TemplateGroupsTest, AVariantOfTheRegularTemplateFollowsIt) {
  const flecs::entity variant = makeGroupVariant(fantasy, button, BoxVisual{.size = {90, 30}});
  spawn(variant, TextVisual{.text = "Star"}, Part{"star"});
  EXPECT_EQ(baseOf(variant), button);
  EXPECT_FALSE(makeGroupVariant(fantasy, button).is_valid()) << "taken";
  const flecs::entity one = instantiate(root, button);
  const flecs::entity icon = part(one, "icon");
  show(fantasy);
  EXPECT_EQ(baseOf(variant), button) << "a version does not become its own base";
  EXPECT_EQ(text(one, "star"), "Star");
  EXPECT_EQ(part(one, "icon"), icon);
  setText(button, "label", "New");
  templateChanged(button);
  frame();
  EXPECT_EQ(text(one, "label"), "New");
  show(fantasy, false);
  EXPECT_EQ(text(one, "label"), "New");
  EXPECT_FALSE(part(one, "star").is_valid());
  EXPECT_EQ(part(one, "icon"), icon);
}

// Templates that use others are definitions: what they say must not be lost by looking at
// another theme for a moment.
TEST_F(TemplateGroupsTest, TemplatesThatUseItComeBackAsTheyWere) {
  makeOrnate(fantasy);
  const flecs::entity dialog = makeTemplate(world, "Dialog", LayoutContainer{});
  const flecs::entity ok = instantiate(dialog, button, Part{"ok"});
  setText(ok, "label", "OK");
  setText(ok, "icon", "Check");
  const flecs::entity cancel = instantiate(dialog, button, Part{"cancel"});
  part(cancel, "icon").destruct();
  const flecs::entity danger = makeVariant(world, "Danger", button);
  setText(danger, "icon", "Skull");
  const flecs::entity question = makeVariant(world, "Question", dialog);
  setText(question, "ok.icon", "Mark");
  const std::string dialogText = writeTemplate(dialog).text;
  const std::string dangerText = writeTemplate(danger).text;
  const std::string questionText = writeTemplate(question).text;

  const flecs::entity shown = instantiate(root, dialog);
  const flecs::entity asked = instantiate(root, question);
  const flecs::entity red = instantiate(root, danger);
  for (int round = 0; round < 2; ++round) {
    show(fantasy);
    EXPECT_EQ(text(shown, "ok.label"), "OK");
    EXPECT_EQ(text(shown, "cancel.label"), "Ornate");
    EXPECT_FALSE(part(shown, "ok.icon").is_valid());
    EXPECT_TRUE(part(shown, "ok.frame").is_valid());
    EXPECT_FALSE(part(red, "icon").is_valid());
    EXPECT_EQ(text(red, "label"), "Ornate");
    show(fantasy, false);
    EXPECT_EQ(writeTemplate(dialog).text, dialogText);
    EXPECT_EQ(writeTemplate(danger).text, dangerText);
    EXPECT_EQ(writeTemplate(question).text, questionText);
    EXPECT_EQ(text(shown, "ok.icon"), "Check");
    EXPECT_FALSE(part(shown, "cancel.icon").is_valid()) << "taken out there";
    EXPECT_EQ(text(asked, "ok.icon"), "Mark");
    EXPECT_EQ(text(red, "icon"), "Skull");
    EXPECT_THAT(changesOf(shown), IsEmpty());
  }
}

TEST_F(TemplateGroupsTest, WhatWasAddedInTemplatesComesBackToItsPlace) {
  makeOrnate(fantasy);  // no icon, the label in a frame
  const auto partsOf = [](flecs::entity entity) {
    std::vector<std::string> parts;
    entity.children([&](flecs::entity child) {
      if (const Part* p = child.try_get<Part>()) {
        parts.push_back(p->name);
      }
    });
    return parts;
  };
  ASSERT_TRUE(readTemplate(world, R"(variant("Marked", "Button", before("label", node("mark"), node("mark2")),
      before("icon", node("gap")), node("last")))")
                  .has_value());
  ASSERT_TRUE(readTemplate(world, R"(variant("Twice", "Marked", before("mark2", node("own"))))").has_value());
  ASSERT_TRUE(readTemplate(world, R"(node("Dialog", use("Button", "ok", before("icon", node("dot")))))").has_value());
  ASSERT_TRUE(readTemplate(world, R"(variant("Question", "Dialog"))").has_value());
  const flecs::entity marked = findTemplate(world, "Marked");
  const flecs::entity twice = findTemplate(world, "Twice");
  const flecs::entity dialog = findTemplate(world, "Dialog");
  const flecs::entity question = findTemplate(world, "Question");
  const flecs::entity scene = instantiate(root, twice);
  const std::array<std::string, 4> texts{writeTemplate(marked).text, writeTemplate(twice).text,
                                         writeTemplate(dialog).text, writeTemplate(question).text};
  const auto expectAsBefore = [&] {
    EXPECT_EQ(writeTemplate(marked).text, texts[0]);
    EXPECT_EQ(writeTemplate(twice).text, texts[1]);
    EXPECT_EQ(writeTemplate(dialog).text, texts[2]);
    EXPECT_EQ(writeTemplate(question).text, texts[3]);
  };
  for (int round = 0; round < 2; ++round) {
    show(fantasy);
    EXPECT_FALSE(part(marked, "icon").is_valid());
    expectAsBefore();
    show(fantasy, false);
    expectAsBefore();
    EXPECT_THAT(partsOf(marked), ElementsAre("mark", "mark2", "label", "gap", "icon", "last"));
    EXPECT_THAT(partsOf(twice), ElementsAre("mark", "own", "mark2", "label", "gap", "icon", "last"));
    EXPECT_THAT(partsOf(scene), ElementsAre("mark", "own", "mark2", "label", "gap", "icon", "last"));
    EXPECT_THAT(partsOf(part(question, "ok")), ElementsAre("label", "dot", "icon"));
  }

  // Also when the regular one is changed meanwhile, or the file is taken again.
  show(fantasy);
  spawn(button, TextVisual{.text = "New"}, Part{"new"});
  templateChanged(button);
  frame();
  ASSERT_TRUE(updateTemplate(marked, R"(variant("Marked", "Button", before("label", node("mark2"), node("mark")),
      before("icon", node("gap"))))")
                  .has_value());
  frame();
  show(fantasy, false);
  EXPECT_THAT(partsOf(marked), ElementsAre("mark2", "mark", "label", "gap", "icon", "new"));
  EXPECT_THAT(partsOf(part(dialog, "ok")), ElementsAre("label", "dot", "icon", "new"));
  EXPECT_THAT(partsOf(part(question, "ok")), ElementsAre("label", "dot", "icon", "new"));
}

// What a variant, or an instance in a template, put elsewhere is there again too, also when the
// other version lacks the place, or the part.
TEST_F(TemplateGroupsTest, WhatWasMovedInTemplatesComesBackToItsPlace) {
  makeOrnate(fantasy);  // no icon and no row, the label in a frame
  spawn(button, LayoutContainer{}, Part{"row"});
  ASSERT_TRUE(readTemplate(world, R"(variant("Turned", "Button", moveBefore("icon", "label")))").has_value());
  ASSERT_TRUE(readTemplate(world, R"(variant("Inside", "Button", move("label", "row"), move("icon", "row")))").has_value());
  ASSERT_TRUE(readTemplate(world, R"(variant("Twice", "Inside", move("label", "")))").has_value());
  ASSERT_TRUE(readTemplate(world, R"(variant("Added", "Button", node("box"), move("label", "box")))").has_value());
  ASSERT_TRUE(readTemplate(world, R"(node("Dialog", use("Button", "ok", move("label", "row"))))").has_value());
  std::vector<std::pair<flecs::entity, std::string>> texts;
  std::vector<flecs::entity> scenes;
  for (const char* name : {"Turned", "Inside", "Twice", "Added", "Dialog"}) {
    const flecs::entity templ = findTemplate(world, name);
    texts.emplace_back(templ, writeTemplate(templ).text);
    scenes.push_back(instantiate(root, templ));
  }
  frame();
  const std::function<std::string(flecs::entity)> tree = [&](flecs::entity entity) {
    std::string found;
    entity.children([&](flecs::entity child) {
      const Part* named = child.try_get<Part>();
      found += (named != nullptr ? named->name : "?") + "(" + tree(child) + ")";
    });
    return found;
  };
  std::vector<std::string> before;
  std::ranges::transform(scenes, std::back_inserter(before), tree);
  for (int round = 0; round < 2; ++round) {
    for (const bool on : {true, false}) {
      show(fantasy, on);
      for (const auto& [templ, text] : texts) {
        EXPECT_EQ(writeTemplate(templ).text, text) << on;
      }
    }
    for (std::size_t i = 0; i < scenes.size(); ++i) {
      EXPECT_EQ(tree(scenes[i]), before[i]);
      EXPECT_EQ(tree(texts[i].first), before[i]);
    }
  }
}

TEST_F(TemplateGroupsTest, TemplatesMadeWhileAGroupIsShownStartFromTheRegularOne) {
  makeOrnate(fantasy);
  show(fantasy);
  const auto dialog = readTemplate(world, R"(node("Dialog", use("Button", "ok", at("icon", TextVisual{.text = "Check"}))))");
  ASSERT_TRUE(dialog) << dialog.error().message;
  const flecs::entity shown = instantiate(root, *dialog);
  frame();
  EXPECT_EQ(text(shown, "ok.label"), "Ornate");
  show(fantasy, false);
  EXPECT_EQ(text(shown, "ok.icon"), "Check");

  show(fantasy);
  const flecs::entity label = part(shown, "ok.label");
  const auto updated = updateTemplate(*dialog, R"(node("Dialog", use("Button", "ok", at("icon", TextVisual{.text = "Tick"}))))");
  ASSERT_TRUE(updated) << updated.error().message;
  frame();
  EXPECT_EQ(part(shown, "ok.label"), label);
  show(fantasy, false);
  EXPECT_EQ(text(shown, "ok.icon"), "Tick");
}

TEST_F(TemplateGroupsTest, ReferencesPointAtTheInstancesOwnParts) {
  button.set<Button>({.label = part(button, "label")});
  const flecs::entity ornate = makeOrnate(fantasy);
  ornate.set<Button>({.label = part(ornate, "label")});
  const flecs::entity one = instantiate(root, button);
  show(fantasy);
  EXPECT_EQ(one.get<Button>().label, part(one, "label"));
  show(fantasy, false);
  EXPECT_EQ(one.get<Button>().label, part(one, "label"));
}

TEST_F(TemplateGroupsTest, SeveralTemplatesInEachOtherSwitchTogether) {
  const flecs::entity panel = makeTemplate(world, "Panel", LayoutContainer{});
  instantiate(panel, button, Part{"close"});
  makeOrnate(fantasy);
  const flecs::entity other = makeGroupTemplate(fantasy, "Panel", LayoutContainer{});
  instantiate(spawn(other, LayoutContainer{}), button, Part{"close"});
  const flecs::entity one = instantiate(root, panel);
  const flecs::entity label = part(one, "close.label");
  show(fantasy);
  EXPECT_EQ(templateOf(one), other);
  EXPECT_EQ(text(one, "close.label"), "Ornate");
  EXPECT_EQ(part(one, "close.label"), label);
  show(fantasy, false);
  EXPECT_EQ(templateOf(one), panel);
  EXPECT_EQ(text(one, "close.label"), "Label");
  EXPECT_EQ(text(one, "close.icon"), "Icon");
}

TEST_F(TemplateGroupsTest, ProblemsAreNamedAndTheRegularTemplateStays) {
  makeGroupTemplate(fantasy, "Nowhere");
  const flecs::entity dialog = makeTemplate(world, "Dialog", LayoutContainer{});
  instantiate(dialog, button);
  instantiate(makeGroupTemplate(fantasy, "Button", LayoutContainer{}), dialog);
  const flecs::entity one = instantiate(root, dialog);
  show(fantasy);
  EXPECT_EQ(shownTemplate(button), button);
  EXPECT_TRUE(one.is_alive());
  EXPECT_THAT(templateGroupProblems(world),
              ElementsAre(HasSubstr("\"Nowhere\" of the template group \"Fantasy\" is not shown: there is no regular"),
                          HasSubstr("\"Button\" of the template group \"Fantasy\" is not shown: it would contain itself")));
  makeTemplate(world, "Nowhere");
  frame();
  EXPECT_EQ(templateGroupProblems(world).size(), 1U);
}

TEST_F(TemplateGroupsTest, AThemeEnablesItsGroups) {
  makeOrnate(fantasy);
  const flecs::entity one = instantiate(root, button);
  setTheme(world, "Parchment", Theme::dark());  // the same values: told apart by its name
  EXPECT_FALSE(setThemeTemplateGroups(world, "No such theme", {"Fantasy"}));
  ASSERT_TRUE(setThemeTemplateGroups(world, "Parchment", {"Fantasy"}));
  frame();
  EXPECT_EQ(text(one, "label"), "Label");
  useTheme(world, "Parchment");
  frame();
  EXPECT_EQ(text(one, "label"), "Ornate");
  changeCurrentTheme(world, Theme::light());  // the Inspector's edits: the same theme
  frame();
  EXPECT_EQ(text(one, "label"), "Ornate");
  useTheme(world, "Dark");
  frame();
  EXPECT_EQ(text(one, "label"), "Label");
  enableTemplateGroup(fantasy);
  useTheme(world, "Parchment");
  frame();
  useTheme(world, "Dark");
  frame();
  EXPECT_EQ(text(one, "label"), "Ornate") << "the program enabled it too";

  setThemeTemplateGroups(world, "Dark", {"Missing"});
  frame();
  enableTemplateGroup(fantasy, false);
  frame();
  EXPECT_THAT(templateGroupProblems(world), ElementsAre(HasSubstr("\"Missing\"")));
}

TEST_F(TemplateGroupsTest, ThemesTheUserAddedKeepTheirGroups) {
  SettingsStore store;
  {
    flecs::world first;
    first.set<Themes>({});
    keepThemes(first, store);
    setTheme(first, "Mine", Theme::light());
    setThemeTemplateGroups(first, "Mine", {"Fantasy"});
  }
  keepThemes(world, store);
  const Themes& themes = themesOf(world);
  const auto mine = std::ranges::find(themes.list, std::string{"Mine"}, &NamedTheme::name);
  ASSERT_NE(mine, themes.list.end());
  EXPECT_THAT(mine->templateGroups, ElementsAre("Fantasy"));
}

TEST_F(TemplateGroupsTest, BehaviorsRunAgainWithTheNewParts) {
  struct Parts {
    PartRef label{"label"};
    PartRef icon{"icon", PartRef::Optional};
  };
  int runs = 0;
  bool icon = false;
  behavior<Parts>(world, "press", [&](flecs::entity, const Parts& parts) {
    ++runs;
    icon = static_cast<bool>(parts.icon);
  });
  button.set<Behaviors>({.names = {"press"}});
  makeOrnate(fantasy).set<Behaviors>({.names = {"press"}});
  instantiate(root, button);
  EXPECT_TRUE(icon);
  show(fantasy);
  EXPECT_EQ(runs, 2);
  EXPECT_FALSE(icon);
}

TEST_F(TemplateGroupsTest, EditsReachInstancesOfTheVersionShown) {
  const flecs::entity ornate = makeOrnate(fantasy);
  const flecs::entity one = instantiate(root, button);
  show(fantasy);
  writeField<TextVisual>(part(ornate, "label"), "text", "\"Gilded\"");
  writeField<TextVisual>(part(button, "icon"), "text", "\"Dot\"");
  frame();
  EXPECT_EQ(text(one, "label"), "Gilded");
  show(fantasy, false);
  EXPECT_EQ(text(one, "label"), "Label");
  EXPECT_EQ(text(one, "icon"), "Dot");
}

TEST_F(TemplateGroupsTest, RenamingKeepsTheVersions) {
  const flecs::entity ornate = makeOrnate(fantasy);
  const flecs::entity one = instantiate(root, button);
  show(fantasy);
  ASSERT_TRUE(renameTemplate(button, "Knob"));
  frame();
  EXPECT_EQ(findGroupTemplate(fantasy, "Knob"), ornate);
  EXPECT_EQ(templateOf(one), ornate);
  EXPECT_THAT(groupsOfTemplate(ornate), ElementsAre(fantasy));
  EXPECT_THAT(groupsOfTemplate(button), IsEmpty());
}

TEST_F(TemplateGroupsTest, ATemplateIsWrittenAsItIsWithoutTheGroup) {
  makeOrnate(fantasy);
  const flecs::entity bar = makeTemplate(world, "Bar", LayoutContainer{});
  const flecs::entity ok = instantiate(bar, button);
  ok.set<Part>({"ok"});
  part(ok, "label").set<TextVisual>({.text = "OK"});
  part(ok, "icon").set<TextVisual>({.text = "Check"});  // the other version has no icon
  const flecs::entity page = makeTemplate(world, "Page", LayoutContainer{});
  instantiate(page, bar).set<Part>({"bar"});  // two levels down
  frame();
  const std::string barText = writeTemplate(bar).text;
  const std::string pageText = writeTemplate(page).text;
  EXPECT_THAT(barText, HasSubstr("Check"));

  const flecs::entity scene = instantiate(root, page);
  show(fantasy);
  part(scene, "bar.ok.label").set<TextVisual>({.text = "Mine"});
  frame();
  const flecs::entity label = part(scene, "bar.ok.label");
  int changes = 0;
  world.observer<const TextVisual>().event(flecs::OnSet).each([&](flecs::entity e, const TextVisual&) {
    changes += e.has(flecs::Prefab) ? 0 : 1;
  });
  EXPECT_EQ(writeTemplate(bar).text, barText);
  EXPECT_EQ(writeTemplate(page).text, pageText);
  frame();
  EXPECT_EQ(changes, 0) << "the scene does not take part";
  EXPECT_EQ(part(scene, "bar.ok.label"), label);
  EXPECT_EQ(label.get<TextVisual>().text, "Mine");
  EXPECT_FALSE(part(bar, "ok.icon").is_valid()) << "the group's version is shown again";
  EXPECT_FALSE(syncTemplates(world)) << "nothing is left to do";

  // An edit that the scene has not got yet still arrives.
  bar.set<BoxVisual>({.size = {7, 7}});
  templateChanged(bar);
  EXPECT_NE(writeTemplate(bar).text, barText);
  frame();
  EXPECT_EQ(part(scene, "bar").get<BoxVisual>().size, glm::vec2(7, 7));

  // Copies are made of the definition too.
  const flecs::entity twin = makeTemplateFrom(bar, "Twin");
  show(fantasy, false);
  EXPECT_EQ(part(twin, "ok.icon").get<TextVisual>().text, "Check");
  EXPECT_EQ(part(bar, "ok.icon").get<TextVisual>().text, "Check");
}

TEST_F(TemplateGroupsTest, AGroupIsRenamedAndGetsAnotherPriority) {
  const flecs::entity high = makeTemplateGroup(world, "High", 5);
  makeOrnate(fantasy, "Fantasy");
  makeOrnate(high, "High");
  setTheme(world, "Parchment", Theme::light());
  setThemeTemplateGroups(world, "Parchment", {"High", "Fantasy"});
  useTheme(world, "Parchment");
  const flecs::entity instance = instantiate(root, button);
  frame();
  EXPECT_EQ(part(instance, "label").get<TextVisual>().text, "High");
  setTemplateGroupPriority(fantasy, 6);
  frame();
  EXPECT_EQ(part(instance, "label").get<TextVisual>().text, "Fantasy");

  EXPECT_EQ(makeTemplateGroup(world, "Fantasy", 6), fantasy) << "there already";
  EXPECT_FALSE(makeTemplateGroup(world, "").is_valid());
  EXPECT_FALSE(renameTemplateGroup(fantasy, "High")) << "taken";
  EXPECT_FALSE(renameTemplateGroup(fantasy, ""));
  EXPECT_TRUE(renameTemplateGroup(fantasy, "Medieval"));
  frame();
  EXPECT_EQ(findTemplateGroup(world, "Medieval"), fantasy);
  EXPECT_THAT(themesOf(world).list.back().templateGroups, ElementsAre("High", "Medieval"));
  EXPECT_EQ(part(instance, "label").get<TextVisual>().text, "Fantasy");
  EXPECT_THAT(templateGroupProblems(world), IsEmpty());
}

TEST_F(TemplateGroupsTest, AVersionCanBeForSeveralGroups) {
  const flecs::entity rounded = makeTemplateGroup(world, "Rounded");
  const flecs::entity plain = makeTemplateGroup(world, "Plain");
  const flecs::entity ornate = makeOrnate(fantasy);
  const flecs::entity other = makeOrnate(plain, "Plain");
  EXPECT_FALSE(setGroupsOfTemplate(button, {fantasy})) << "a regular one";
  EXPECT_FALSE(setGroupsOfTemplate(ornate, {}));
  EXPECT_FALSE(setGroupsOfTemplate(ornate, {fantasy, plain})) << "has another one";
  ASSERT_TRUE(setGroupsOfTemplate(ornate, {fantasy, rounded}));
  EXPECT_THAT(groupsOfTemplate(ornate), ElementsAre(fantasy, rounded));
  EXPECT_EQ(findGroupTemplate(rounded, "Button"), ornate);
  EXPECT_THAT(groupTemplatesOf(rounded), ElementsAre(ornate));
  EXPECT_FALSE(makeGroupVariant(rounded, button).is_valid()) << "it has one";
  EXPECT_FALSE(makeGroupTemplate(rounded, "Button").is_valid()) << "it has one";

  const flecs::entity one = instantiate(root, button);
  show(rounded);
  EXPECT_EQ(templateOf(one), ornate);
  show(fantasy);  // the same version for both: nothing to decide
  EXPECT_THAT(templateGroupProblems(world), IsEmpty());
  show(rounded, false);
  EXPECT_EQ(templateOf(one), ornate);
  show(fantasy, false);
  EXPECT_EQ(templateOf(one), button);

  // A new name for all versions must be free in every group.
  makeGroupTemplate(rounded, "Key");
  EXPECT_FALSE(renameTemplate(button, "Key"));
  EXPECT_STREQ(ornate.name(), "Button");

  // Another first group: it moves, and stays the same template.
  show(rounded);
  ASSERT_TRUE(setGroupsOfTemplate(ornate, {rounded}));
  frame();
  EXPECT_EQ(templateOf(one), ornate);
  EXPECT_FALSE(findGroupTemplate(fantasy, "Button").is_valid());
  ASSERT_TRUE(setGroupsOfTemplate(ornate, {fantasy}));
  frame();
  EXPECT_EQ(templateOf(one), button) << "Rounded has none any more";
  EXPECT_THAT(groupsOfTemplate(other), ElementsAre(plain));
  // A copy is a template of its own.
  ASSERT_TRUE(setGroupsOfTemplate(ornate, {fantasy, rounded}));
  EXPECT_THAT(groupsOfTemplate(makeTemplateFrom(ornate, "Copy")), IsEmpty());
}

TEST_F(TemplateGroupsTest, FilesNameTheirGroups) {
  const auto made = readTemplate(
      world, R"(variant("Button", "Button", groups("Medieval", "Fantasy"), without("icon"), at("label", TextVisual{.text = "Rune"})))");
  ASSERT_TRUE(made.has_value()) << made.error().message;
  const flecs::entity medieval = findTemplateGroup(world, "Medieval");
  ASSERT_TRUE(medieval.is_valid()) << "made for the file";
  EXPECT_EQ(medieval.get<TemplateGroup>().priority, 0);
  EXPECT_EQ(findGroupTemplate(fantasy, "Button"), *made);
  EXPECT_EQ(findTemplate(world, "Button"), button);
  EXPECT_THAT(templatesOf(world), ElementsAre(button));
  EXPECT_THAT(writeTemplate(*made).text, HasSubstr("variant(\"Button\", \"Button\",\n  groups(\"Medieval\", \"Fantasy\"),"));
  EXPECT_THAT(writeTemplate(*made).lost, IsEmpty());
  const flecs::entity one = instantiate(root, button);
  show(fantasy);
  EXPECT_EQ(text(one, "label"), "Rune");
  // Read again while it is shown.
  ASSERT_TRUE(updateTemplate(*made, R"(variant("Button", "Button", groups("Fantasy"), at("label", TextVisual{.text = "Sigil"})))"));
  frame();
  EXPECT_EQ(baseOf(*made), button);
  EXPECT_THAT(groupsOfTemplate(*made), ElementsAre(fantasy));
  EXPECT_EQ(text(one, "label"), "Sigil");
  EXPECT_EQ(text(one, "icon"), "Icon");

  // Compiled ones say the same.
  using namespace plum::template_file;
  const auto compiled = defineTemplate(world, node("Button", groups("Medieval", "Compiled"), node("label", TextVisual{.text = "C"})));
  ASSERT_TRUE(compiled.has_value());
  EXPECT_THAT(groupsOfTemplate(*compiled), ElementsAre(medieval, findTemplateGroup(world, "Compiled")));
  EXPECT_FALSE(defineTemplate(world, node("Outer", node("in", groups("Fantasy")))).has_value());

  // Mistakes; a group only they name is not made.
  const auto error = [&](std::string_view file) {
    const auto read = readTemplate(world, file);
    return read ? std::string{"none"} : read.error().message;
  };
  EXPECT_THAT(error(R"(node("Button", groups("New", "Fantasy")))"), HasSubstr("the template group 'Fantasy' has a version of 'Button'"));
  EXPECT_THAT(error(R"(node("Outer", groups("New"), use("Missing", "")))"), HasSubstr("no template 'Missing'"));
  EXPECT_THAT(error(R"(node("Outer", groups("New"), groups("New")))"), HasSubstr("twice"));
  EXPECT_THAT(error(R"(node("Outer", node("in", groups("New"))))"), HasSubstr("belongs to the template"));
  EXPECT_NE(error(R"(node("Outer", groups()))"), "none");
  EXPECT_FALSE(findTemplateGroup(world, "New").is_valid());
  EXPECT_FALSE(findTemplate(world, "Outer").is_valid());
  EXPECT_FALSE(updateTemplate(button, R"(node("Button", groups("New")))").has_value());
  EXPECT_FALSE(updateTemplate(*made, R"(node("Button"))").has_value());
}

// An ordinary edit had the same mistake: a part that moves out of an entity that goes was
// deleted with it.
TEST_F(TemplateGroupsTest, APartMovedOutOfARemovedEntityStays) {
  const flecs::entity wrapped = makeOrnate(makeTemplateGroup(world, "Unused"));
  const flecs::entity card = makeTemplateFrom(wrapped, "Card");
  const flecs::entity one = instantiate(root, card);
  const flecs::entity label = part(one, "label");
  part(card, "label").child_of(card);
  part(card, "frame").destruct();
  templateChanged(card);
  frame();
  EXPECT_EQ(part(one, "label"), label);
  EXPECT_FALSE(part(one, "frame").is_valid());
}

}  // namespace
