// SPDX-License-Identifier: MPL-2.0
// Template groups (plum/ecs/template_groups.hpp): which version is shown, and what happens to
// instances, in the scene and inside templates, when another one is.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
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
#include "plum/ecs/template_folder.hpp"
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
  const flecs::entity later = makeTemplateGroup(world, "Later");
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
  EXPECT_EQ(text(one, "label"), "later") << "of the same priority the group made last";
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
  const auto mine = std::ranges::find(themes.list, "Mine", &NamedTheme::name);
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
  EXPECT_EQ(templateGroupOf(ornate), fantasy);
  EXPECT_FALSE(templateGroupOf(button).is_valid());
}

TEST_F(TemplateGroupsTest, FilesOfAFolderGoIntoAGroup) {
  static constexpr auto kDefine = [](const flecs::world& w) {
    return readTemplate(w, R"(variant("Button", "Button", without("icon"), at("label", TextVisual{.text = "Rune"})))");
  };
  static constexpr std::array<CompiledTemplate, 1> kFiles{{{"button.plum", kDefine}}};
  EXPECT_THAT(defineTemplates(world, TemplateFolder{.directory = {}, .files = kFiles}, fantasy), IsEmpty());
  const flecs::entity version = findGroupTemplate(fantasy, "Button");
  ASSERT_TRUE(version.is_valid());
  EXPECT_EQ(findTemplate(world, "Button"), button);
  EXPECT_THAT(templatesOf(world), ElementsAre(button));
  EXPECT_THAT(groupTemplatesOf(fantasy), ElementsAre(version));
  const flecs::entity one = instantiate(root, button);
  show(fantasy);
  EXPECT_EQ(text(one, "label"), "Rune");
  // Read again while it is shown.
  ASSERT_TRUE(updateTemplate(version, R"(variant("Button", "Button", at("label", TextVisual{.text = "Sigil"})))"));
  frame();
  EXPECT_EQ(baseOf(version), button);
  EXPECT_EQ(text(one, "label"), "Sigil");
  EXPECT_EQ(text(one, "icon"), "Icon");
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
