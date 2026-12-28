// SPDX-License-Identifier: MPL-2.0
// Templates (plum/ecs/templates.hpp): instances are plain copies marked InstanceOf; template
// changes reach them (values unless overridden, added/removed components, added, removed,
// moved and reordered entities); nested templates pass changes on; cycles are refused;
// parts are found by name.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "plum/ecs/clone.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/template_file.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/undo.hpp"
#include "plum/ecs/widgets.hpp"
#include "ui_fixture.hpp"

namespace {

using namespace plum;
using ::testing::ElementsAre;
using ::testing::Return;

class TemplatesTest : public plum::testing_support::UiFixture {
 protected:
  TemplatesTest() { root.set<LayoutContainer>({.direction = LayoutDirection::Column}); }
  void SetUp() override {
    ON_CALL(renderer, contentScale()).WillByDefault(Return(1.0F));
  }
  void frame() { ui.update(root, {}, renderer); }

  static std::vector<flecs::entity> childrenOf(flecs::entity e) {
    std::vector<flecs::entity> found;
    e.children([&](flecs::entity c) { found.push_back(c); });
    return found;
  }
  static std::vector<std::string> texts(flecs::entity e) {
    std::vector<std::string> found;
    for (const flecs::entity c : childrenOf(e)) {
      found.push_back(c.has<TextVisual>() ? c.get<TextVisual>().text : "-");
    }
    return found;
  }

  // A card: a box with a title and a note.
  flecs::entity makeCard() {
    const flecs::entity card = makeTemplate(world, "Card", LayoutContainer{.direction = LayoutDirection::Column},
                                            BoxVisual{.size = {120, 60}, .color = {1, 0, 0, 1}});
    spawn(card, TextVisual{.text = "Title"}, Part{"title"}).set_name("title");
    spawn(card, TextVisual{.text = "Note"}, Part{"note"}).set_name("note");
    return card;
  }
};

TEST_F(TemplatesTest, AnInstanceIsAPlainCopyMarkedWithTheTemplateEntitiesItWasMadeFrom) {
  const flecs::entity card = makeCard();
  ASSERT_TRUE(card.is_valid());
  EXPECT_EQ(findTemplate(world, "Card"), card);
  EXPECT_THAT(templatesOf(world), ElementsAre(card));
  EXPECT_FALSE(makeTemplate(world, "Card").is_valid()) << "names are unique";

  const flecs::entity first = instantiate(root, card, Transform2D{.position = {5, 5}});
  ASSERT_TRUE(first.is_valid());
  EXPECT_FALSE(first.has(flecs::Prefab));
  EXPECT_EQ(first.get<InstanceOf>().node, card.id());
  EXPECT_EQ(templateOf(first), card);
  EXPECT_EQ(first.get<BoxVisual>().size, glm::vec2(120, 60));
  EXPECT_THAT(texts(first), ElementsAre("Title", "Note"));
  const flecs::entity title = part(first, "title");
  ASSERT_TRUE(title.is_valid());
  EXPECT_EQ(title.name(), "title");
  EXPECT_EQ(title.get<InstanceOf>().node, card.lookup("title").id());
  EXPECT_EQ(instanceRoot(title), first);
  EXPECT_TRUE(isTemplateEntity(card.lookup("title")));
  EXPECT_FALSE(isTemplateEntity(title));
  EXPECT_FALSE(part(first, "missing").is_valid());

  frame();  // instances are laid out; the template is not
  EXPECT_TRUE(title.has<LayoutRect>());
  EXPECT_FALSE(card.lookup("title").has<LayoutRect>());
  EXPECT_FALSE(card.has<WorldTransform2D>());
}

TEST_F(TemplatesTest, AChangedValueReachesInstancesExceptWhereTheyOverrideIt) {
  const flecs::entity card = makeCard();
  const flecs::entity a = instantiate(root, card);
  const flecs::entity b = instantiate(root, card);
  part(b, "title").set<TextVisual>({.text = "Own"});  // b's own title
  frame();

  // Through writeField (the Inspector's way): marked as changed by itself.
  ASSERT_TRUE(writeField<TextVisual>(card.lookup("title"), "text", "\"Heading\""));
  ASSERT_TRUE(writeField<BoxVisual>(card, "size", R"({"x":200, "y":60})"));
  frame();
  EXPECT_EQ(part(a, "title").get<TextVisual>().text, "Heading");
  EXPECT_EQ(part(b, "title").get<TextVisual>().text, "Own");
  EXPECT_EQ(a.get<BoxVisual>().size, glm::vec2(200, 60));
  EXPECT_EQ(b.get<BoxVisual>().size, glm::vec2(200, 60));
  EXPECT_FALSE(isOverridden<TextVisual>(part(a, "title"), "text"));
  EXPECT_TRUE(isOverridden<TextVisual>(part(b, "title"), "text"));
  ASSERT_TRUE(part(b, "title").has<TemplateOverrides>());
  EXPECT_THAT(part(b, "title").get<TemplateOverrides>().fields,
              ElementsAre(OverriddenField{world.component<TextVisual>().id(), "text"}));

  // An override stays one, even when the template comes to the same value.
  writeField<TextVisual>(card.lookup("title"), "text", "\"Own\"");
  frame();
  writeField<TextVisual>(card.lookup("title"), "text", "\"Later\"");
  frame();
  EXPECT_EQ(part(a, "title").get<TextVisual>().text, "Later");
  EXPECT_EQ(part(b, "title").get<TextVisual>().text, "Own");

  // Reverting takes the template's value again, and later changes follow.
  EXPECT_TRUE(revertOverride<TextVisual>(part(b, "title"), "text"));
  EXPECT_EQ(part(b, "title").get<TextVisual>().text, "Later");
  EXPECT_FALSE(isOverridden<TextVisual>(part(b, "title"), "text"));
  writeField<TextVisual>(card.lookup("title"), "text", "\"Last\"");
  frame();
  EXPECT_EQ(part(b, "title").get<TextVisual>().text, "Last");

  // Fields not changed in the template are left alone, overridden or not.
  part(a, "note").set<TextVisual>({.text = "Mine", .size = 30});
  writeField<TextVisual>(card.lookup("note"), "size", "20");
  frame();
  EXPECT_EQ(part(a, "note").get<TextVisual>().text, "Mine");
  EXPECT_EQ(part(a, "note").get<TextVisual>().size, 30.0F);
  EXPECT_EQ(part(b, "note").get<TextVisual>().size, 20.0F);
}

TEST_F(TemplatesTest, ChangesMadeInCodeFollowAfterTemplateChanged) {
  const flecs::entity card = makeCard();
  const flecs::entity a = instantiate(root, card);
  frame();
  card.lookup("note").set<TextVisual>({.text = "Changed"});
  frame();
  EXPECT_EQ(part(a, "note").get<TextVisual>().text, "Note") << "not marked yet";
  templateChanged(card.lookup("note"));
  frame();
  EXPECT_EQ(part(a, "note").get<TextVisual>().text, "Changed");
  EXPECT_FALSE(syncTemplates(world)) << "nothing left to do";
}

TEST_F(TemplatesTest, AddedAndRemovedComponentsReachInstances) {
  const flecs::entity card = makeCard();
  const flecs::entity a = instantiate(root, card);
  frame();
  card.set<ShadowVisual>({.offset = {0, 2}, .blur = 4});
  card.lookup("note").add<Hidden>();
  card.lookup("title").remove<Part>();
  templateChanged(card);
  frame();
  ASSERT_TRUE(a.has<ShadowVisual>());
  EXPECT_EQ(a.get<ShadowVisual>().blur, 4.0F);
  EXPECT_TRUE(part(a, "note").has<Hidden>());
  EXPECT_FALSE(part(a, "title").is_valid());
  EXPECT_FALSE(a.lookup("title").has<Part>());
}

TEST_F(TemplatesTest, AddedRemovedMovedAndReorderedEntitiesReachInstancesAndTheApplicationsStay) {
  const flecs::entity card = makeCard();
  const flecs::entity a = instantiate(root, card);
  const flecs::entity b = instantiate(root, card);
  spawn(a, TextVisual{.text = "Extra"});  // the application's own child
  frame();

  // Added, with a child of its own.
  const flecs::entity footer = spawn(card, LayoutContainer{}, Part{"footer"});
  footer.set_name("footer");
  spawn(footer, TextVisual{.text = "Footer"});
  templateChanged(card);
  frame();
  EXPECT_THAT(texts(a), ElementsAre("Title", "Note", "Extra", "-"));
  EXPECT_THAT(texts(b), ElementsAre("Title", "Note", "-"));
  ASSERT_TRUE(part(a, "footer").is_valid());
  EXPECT_EQ(part(a, "footer").name(), "footer");
  EXPECT_THAT(texts(part(a, "footer")), ElementsAre("Footer"));
  EXPECT_TRUE(part(a, "footer").has<LayoutRect>()) << "laid out in the same frame";

  // Reordered: the template's entities take the template's order in the places they
  // hold; the application's child keeps its place.
  std::vector<flecs::entity_t> order{card.lookup("note").id(), card.lookup("title").id(), footer.id()};
  card.add(flecs::OrderedChildren);
  ecs_set_child_order(world.c_ptr(), card.id(), order.data(), 3);
  templateChanged(card);
  frame();
  EXPECT_THAT(texts(a), ElementsAre("Note", "Title", "Extra", "-"));
  EXPECT_THAT(texts(b), ElementsAre("Note", "Title", "-"));

  // Moved into another template entity.
  card.lookup("note").child_of(footer);
  templateChanged(card);
  frame();
  EXPECT_THAT(texts(a), ElementsAre("Title", "Extra", "-"));
  EXPECT_THAT(texts(part(a, "footer")), ElementsAre("Footer", "Note"));
  EXPECT_EQ(part(a, "note").parent(), part(a, "footer"));

  // Removed, with what is under it.
  const flecs::entity aFooter = part(a, "footer");
  footer.destruct();
  templateChanged(card);
  frame();
  EXPECT_FALSE(aFooter.is_alive());
  EXPECT_THAT(texts(a), ElementsAre("Title", "Extra"));
  EXPECT_THAT(texts(b), ElementsAre("Title"));
}

TEST_F(TemplatesTest, NestedTemplatesPassChangesOnAndKeepTheOuterTemplatesOverrides) {
  const flecs::entity button = makeTemplate(world, "Button", LayoutContainer{}, BoxVisual{.color = {0, 0, 1, 1}});
  spawn(button, TextVisual{.text = "Button"}, Part{"label"});
  const flecs::entity toolbar = makeTemplate(world, "Toolbar", LayoutContainer{.direction = LayoutDirection::Row});
  const flecs::entity save = instantiate(toolbar, button, Part{"save"});
  const flecs::entity open = instantiate(toolbar, button, Part{"open"});
  ASSERT_TRUE(save.is_valid());
  EXPECT_TRUE(save.has(flecs::Prefab)) << "an instance inside a template is part of the template";
  part(save, "label").set<TextVisual>({.text = "Save"});
  templateChanged(save);

  const flecs::entity bar = instantiate(root, toolbar);
  frame();
  EXPECT_EQ(part(bar, "save.label").get<TextVisual>().text, "Save");
  EXPECT_EQ(part(bar, "open.label").get<TextVisual>().text, "Button");
  EXPECT_FALSE(part(bar, "label").is_valid()) << "nested parts only through their instance";
  EXPECT_EQ(templateOf(part(bar, "save")), toolbar);
  EXPECT_EQ(templateOf(save), button);

  // The inner template's changes reach the outer one's instances, but not where the outer
  // template overrides them.
  writeField<BoxVisual>(button, "color", R"({"x":0, "y":1, "z":0, "w":1})");
  writeField<TextVisual>(part(button, "label"), "text", "\"Go\"");
  frame();
  EXPECT_EQ(part(bar, "save").get<BoxVisual>().color, glm::vec4(0, 1, 0, 1));
  EXPECT_EQ(part(bar, "open").get<BoxVisual>().color, glm::vec4(0, 1, 0, 1));
  EXPECT_EQ(part(bar, "open.label").get<TextVisual>().text, "Go");
  EXPECT_EQ(part(bar, "save.label").get<TextVisual>().text, "Save");
  EXPECT_TRUE(isOverridden<TextVisual>(part(save, "label"), "text"));

  // Structure travels too.
  spawn(button, BoxVisual{.size = {8, 8}}, Part{"icon"});
  templateChanged(button);
  frame();
  EXPECT_TRUE(part(bar, "save.icon").is_valid());
  EXPECT_TRUE(part(bar, "open.icon").is_valid());
  (void)open;
}

TEST_F(TemplatesTest, ATemplateCannotContainItself) {
  const flecs::entity a = makeTemplate(world, "A", LayoutContainer{});
  const flecs::entity b = makeTemplate(world, "B", LayoutContainer{});
  const flecs::entity c = makeTemplate(world, "C", LayoutContainer{});
  EXPECT_FALSE(instantiate(a, a).is_valid());
  const flecs::entity inner = spawn(a, LayoutContainer{});
  EXPECT_FALSE(instantiate(inner, a).is_valid());
  ASSERT_TRUE(instantiate(a, b).is_valid());
  ASSERT_TRUE(instantiate(b, c).is_valid());
  EXPECT_FALSE(instantiate(c, a).is_valid()) << "A holds B, which holds C";
  EXPECT_FALSE(instantiate(c, b).is_valid());
  EXPECT_TRUE(instantiate(root, a).is_valid());
  EXPECT_FALSE(instantiate(root, root).is_valid()) << "not a template";
}

TEST_F(TemplatesTest, ReferencesInsideATemplatePointIntoTheInstance) {
  const flecs::entity panel = makeTemplate(world, "Panel", LayoutContainer{});
  const flecs::entity grip = spawn(panel, BoxVisual{.size = {10, 10}});
  grip.set_name("grip");
  panel.set<ResizeHandle>({.target = panel});
  const flecs::entity first = instantiate(root, panel);
  EXPECT_EQ(first.get<ResizeHandle>().target, first);
  frame();
  // A changed reference follows into each instance as that instance's entity.
  writeField<ResizeHandle>(panel, "target", "\"plum.templates.Panel.grip\"");
  frame();
  EXPECT_EQ(first.get<ResizeHandle>().target, first.lookup("grip"));
}

TEST_F(TemplatesTest, ReferencesInWhatATemplateGetsLaterPointIntoTheInstance) {
  const flecs::entity card = makeCard();
  const flecs::entity one = instantiate(root, card);
  frame();
  // A component of an entity that was there, and an entity, both referring to others.
  const flecs::entity title = part(card, "title");
  const flecs::entity note = part(card, "note");
  title.set<Draggable>({.target = note});
  const flecs::entity line = spawn(card, PathThrough{.points = {title, note}}, Part{"line"});
  templateChanged(card);
  frame();
  EXPECT_EQ(part(one, "title").get<Draggable>().target, part(one, "note"));
  EXPECT_THAT(part(one, "line").get<PathThrough>().points, ElementsAre(part(one, "title"), part(one, "note")));
  EXPECT_THAT(changesOf(one), ::testing::IsEmpty());

  // Brought back in the instance, and without what the instance lacks.
  part(one, "line").destruct();
  part(one, "title").remove<Draggable>();
  ASSERT_TRUE(restorePart(one, line).is_valid());
  EXPECT_THAT(part(one, "line").get<PathThrough>().points, ElementsAre(part(one, "title"), part(one, "note")));
  ASSERT_TRUE(revertOverride<Draggable>(part(one, "title"), ""));
  EXPECT_EQ(part(one, "title").get<Draggable>().target, part(one, "note"));
  part(one, "note").destruct();
  spawn(card, PathThrough{.points = {title, note}}, Part{"other"});
  templateChanged(card);
  frame();
  EXPECT_THAT(part(one, "other").get<PathThrough>().points, ElementsAre(part(one, "title")));
}

TEST_F(TemplatesTest, TextsThatReadLikeAnEntitysPathFollowUnchanged) {
  const flecs::entity card = makeTemplate(world, "Card", LayoutContainer{});
  spawn(card, TextVisual{.text = "Title"}, Part{"title"});
  const flecs::entity instance = instantiate(root, card);
  writeField<TextVisual>(part(card, "title"), "text", "\"plum.templates.Card\"");
  EXPECT_FALSE(isOverridden(part(card, "title"), world.component<TextVisual>(), "text"));
  frame();
  EXPECT_EQ(part(instance, "title").get<TextVisual>().text, "plum.templates.Card");
  EXPECT_FALSE(isOverridden(part(instance, "title"), world.component<TextVisual>(), "text"));
}

TEST_F(TemplatesTest, WidgetsInATemplateAreSetUpInEachInstanceOnly) {
  const flecs::entity form = makeTemplate(world, "Form", LayoutContainer{.direction = LayoutDirection::Column});
  spawn(form, Checkbox{.label = "Agree"}, Part{"agree"});
  frame();
  EXPECT_EQ(childrenOf(part(form, "agree")).size(), 0U) << "no widget parts in the template";
  const flecs::entity a = instantiate(root, form);
  frame();
  EXPECT_GT(childrenOf(part(a, "agree")).size(), 0U);
  // The user's click is the instance's own state, kept when the template changes.
  part(a, "agree").set<Checkbox>({.checked = true, .label = "Agree"});
  writeField<Checkbox>(part(form, "agree"), "label", "\"I agree\"");
  writeField<Checkbox>(part(form, "agree"), "checked", "false");
  frame();
  EXPECT_EQ(part(a, "agree").get<Checkbox>().label, "I agree");
  EXPECT_TRUE(part(a, "agree").get<Checkbox>().checked);
}

TEST_F(TemplatesTest, InstancesCanBeMadeInEventHandlers) {
  const flecs::entity card = makeCard();
  const flecs::entity add = makeButton(root, "Add");
  flecs::entity made;
  int clicks = 0;
  add.observe([&](Click&) {
    ++clicks;
    made = instantiate(root, card, floatingAt({1, 2}));
  });
  frame();
  const glm::vec2 at = add.get<WorldTransform2D>().matrix * glm::vec3{4, 4, 1};
  ui.update(root, {.pointer = {.position = at, .inside = true}}, renderer);
  ui.update(root, {.pointer = {.position = at, .primaryDown = true, .inside = true}}, renderer);
  ui.update(root, {.pointer = {.position = at, .inside = true}}, renderer);  // the click
  ASSERT_EQ(clicks, 1);
  ASSERT_TRUE(made.is_valid());
  frame();
  EXPECT_THAT(texts(made), ElementsAre("Title", "Note"));
  EXPECT_EQ(made.get<Transform2D>().position, glm::vec2(1, 2));
  EXPECT_TRUE(part(made, "title").has<LayoutRect>());
}

TEST_F(TemplatesTest, ACopyOfAnInstanceIsAnInstanceAndUndoOfATemplateEditReachesInstances) {
  const flecs::entity card = makeCard();
  const flecs::entity a = instantiate(root, card);
  frame();
  UndoStack stack;
  ASSERT_TRUE(writeField<TextVisual>(stack, "Edit", card.lookup("title"), "text", "\"Edited\""));
  frame();
  EXPECT_EQ(part(a, "title").get<TextVisual>().text, "Edited");
  stack.undo();
  frame();
  EXPECT_EQ(part(a, "title").get<TextVisual>().text, "Title");
}

TEST_F(TemplatesTest, ADeletedTemplateLeavesItsInstancesAsPlainEntities) {
  const flecs::entity card = makeCard();
  const flecs::entity a = instantiate(root, card);
  frame();
  card.destruct();
  templateChanged(a);  // not a template's entity: nothing to do
  frame();
  EXPECT_TRUE(a.is_alive());
  EXPECT_FALSE(templateOf(a).is_valid());
  EXPECT_THAT(texts(a), ElementsAre("Title", "Note"));
  EXPECT_FALSE(findTemplate(world, "Card").is_valid());
}

TEST_F(TemplatesTest, ATemplateDeletedWithChangesNotYetPassedOnLeavesItsInstancesAsTheyWere) {
  const flecs::entity card = makeCard();
  const flecs::entity bar = makeTemplate(world, "Bar", LayoutContainer{});
  const flecs::entity a = instantiate(root, card);
  const flecs::entity b = instantiate(root, bar);
  frame();
  part(card, "title").ensure<TextVisual>().text = "Never seen";
  templateChanged(card);
  spawn(bar, TextVisual{.text = "New"});
  templateChanged(bar);
  card.destruct();
  frame();
  EXPECT_THAT(texts(a), ElementsAre("Title", "Note"));
  EXPECT_THAT(texts(b), ElementsAre("New")) << "the others follow";
  frame();
  // Another one of the name is another template.
  const flecs::entity again = makeCard();
  part(again, "title").ensure<TextVisual>().text = "Other";
  templateChanged(again);
  frame();
  EXPECT_THAT(texts(a), ElementsAre("Title", "Note"));
}

TEST_F(TemplatesTest, AnEntityBecomesATemplateAndItsFirstInstance) {
  const flecs::entity panel = spawn(root, LayoutContainer{}, BoxVisual{.color = {1, 0, 0, 1}}, Persist{"panel"});
  const flecs::entity first = spawn(panel, TextVisual{.text = "First"}, Part{"first"});
  const flecs::entity second = spawn(panel, TextVisual{.text = "Second"});
  int clicks = 0;
  panel.observe([&](Click&) { ++clicks; });
  frame();

  EXPECT_FALSE(makeTemplateFrom(panel, "").is_valid());
  const flecs::entity templ = makeTemplateFrom(panel, "Panel", true);
  ASSERT_TRUE(templ.is_valid());
  EXPECT_FALSE(makeTemplateFrom(panel, "Panel").is_valid()) << "taken";
  EXPECT_EQ(findTemplate(world, "Panel"), templ);
  EXPECT_TRUE(isTemplateEntity(part(templ, "first")));
  EXPECT_FALSE(templ.has<Persist>());
  EXPECT_TRUE(panel.has<Persist>());
  EXPECT_THAT(texts(templ), ElementsAre("First", "Second"));
  EXPECT_EQ(templateOf(panel), templ);
  EXPECT_EQ(instanceRoot(second), panel);
  EXPECT_EQ(part(panel, "first"), first);
  EXPECT_THAT(instancesOf(templ), ElementsAre(panel));
  EXPECT_FALSE(isOverridden<Transform2D>(second, "position")) << "layout wrote it";
  panel.emit<Click>({});
  EXPECT_EQ(clicks, 1) << "the same entity";

  // It follows, and so do others.
  const flecs::entity other = instantiate(root, templ);
  writeField<TextVisual>(part(templ, "first"), "text", "\"Changed\"");
  frame();
  EXPECT_EQ(first.get<TextVisual>().text, "Changed");
  EXPECT_EQ(part(other, "first").get<TextVisual>().text, "Changed");
}

TEST_F(TemplatesTest, ATemplateMadeFromAnInstanceKeepsWhatWasNested) {
  const flecs::entity card = makeCard();
  const flecs::entity bar = makeTemplate(world, "Bar", LayoutContainer{});
  instantiate(bar, card, Part{"card"});
  const flecs::entity a = instantiate(root, bar);
  part(a, "card.title").set<TextVisual>({.text = "Own"});
  const flecs::entity copy = makeTemplateFrom(a, "Bar2", true);
  ASSERT_TRUE(copy.is_valid());
  EXPECT_FALSE(copy.has<InstanceOf>()) << "not an instance of Bar";
  EXPECT_EQ(templateOf(part(copy, "card")), card);
  EXPECT_EQ(templateOf(a), copy);
  EXPECT_EQ(part(copy, "card.title").get<TextVisual>().text, "Own");
  EXPECT_TRUE(isOverridden<TextVisual>(part(copy, "card.title"), "text"));
  EXPECT_TRUE(usesTemplate(copy, card));
  EXPECT_FALSE(usesTemplate(copy, bar));
  frame();
  // The nested template's change reaches the instance through the new one, and no longer Bar's.
  writeField<TextVisual>(part(card, "note"), "text", "\"N\"");
  spawn(bar, TextVisual{});
  templateChanged(bar);
  frame();
  EXPECT_EQ(part(a, "card.note").get<TextVisual>().text, "N");
  EXPECT_EQ(part(a, "card.title").get<TextVisual>().text, "Own");
  EXPECT_EQ(childrenOf(a).size(), 1U);

  // A duplicate of a template is one of its own.
  const flecs::entity twin = makeTemplateFrom(copy, "Bar3");
  EXPECT_EQ(templateOf(part(twin, "card")), card);
  EXPECT_THAT(instancesOf(twin), ::testing::IsEmpty());
}

TEST_F(TemplatesTest, CopiesIntoATemplateKeepNestedInstancesAndNameTheirPartsAnew) {
  const flecs::entity card = makeCard();
  const flecs::entity bar = makeTemplate(world, "Bar", LayoutContainer{});
  const flecs::entity shown = instantiate(root, bar);
  const flecs::entity box = spawn(root, LayoutContainer{}, Part{"box"});
  instantiate(box, card, Part{"card"});
  ASSERT_TRUE(copyIntoTemplate(box, bar).is_valid());
  const flecs::entity again = copyIntoTemplate(box, bar);
  EXPECT_EQ(again.get<Part>().name, "box2");
  EXPECT_EQ(templateOf(part(bar, "card")), card);
  EXPECT_TRUE(part(bar, "card2.title").is_valid()) << "names inside a nested instance stay";
  frame();
  EXPECT_TRUE(part(shown, "card2.title").has<LayoutRect>());
  EXPECT_FALSE(copyIntoTemplate(part(bar, "card"), card).is_valid()) << "Card in Card";
  EXPECT_FALSE(copyIntoTemplate(bar, card).is_valid()) << "Bar uses Card";
  EXPECT_FALSE(copyIntoTemplate(box, root).is_valid()) << "no template";
  EXPECT_EQ(templateOf(copyIntoTemplate(card, bar)), card) << "a template: an instance of it";

  EXPECT_FALSE(renameTemplate(card, "Bar"));
  EXPECT_TRUE(renameTemplate(card, "Tile"));
  EXPECT_EQ(findTemplate(world, "Tile"), card);
  EXPECT_FALSE(findTemplate(world, "Card").is_valid());
}

// --- Variants ---

class VariantTest : public TemplatesTest {
 protected:
  static std::string text(flecs::entity instance, std::string_view name) {
    return part(instance, name).get<TextVisual>().text;
  }
  static void setText(flecs::entity instance, std::string_view name, const char* text) {
    part(instance, name).ensure<TextVisual>().text = text;
    templateChanged(instance);
  }
  // "Kind part.field" per change, to compare.
  static std::vector<std::string> changes(flecs::entity instance) {
    using Kind = TemplateChange::Kind;
    const auto name = [&](flecs::entity e) {
      const Part* p = e.try_get<Part>();
      return e == instance ? "root" : p != nullptr ? p->name : "?";
    };
    std::vector<std::string> found;
    for (const TemplateChange& c : changesOf(instance)) {
      const std::string component = c.component.is_valid() ? c.component.name().c_str() : "";
      switch (c.kind) {
        case Kind::Field: found.push_back(name(c.entity) + "." + component + "." + c.field); break;
        case Kind::ComponentAdded: found.push_back(name(c.entity) + " +" + component); break;
        case Kind::ComponentRemoved: found.push_back(name(c.entity) + " -" + component); break;
        case Kind::EntityAdded: found.push_back("+" + name(c.entity)); break;
        case Kind::EntityRemoved: found.push_back("-" + name(c.node)); break;
        case Kind::EntityMoved:
          found.push_back(name(c.entity) + " moved");
          break;
      }
    }
    return found;
  }
  // Component ids of an entity and what is below it, without the marks of a template.
  static std::vector<std::vector<flecs::entity_t>> shape(flecs::entity e) {
    std::vector<std::vector<flecs::entity_t>> found(1);
    e.each([&](flecs::id id) {
      if (!id.is_pair()) {
        found[0].push_back(id.raw_id());
      }
    });
    for (const flecs::entity c : childrenOf(e)) {
      std::ranges::copy(shape(c), std::back_inserter(found));
    }
    return found;
  }
};

TEST_F(VariantTest, AVariantFollowsItsBaseExceptForWhatItChanges) {
  const flecs::entity card = makeCard();
  const flecs::entity red = makeVariant(world, "RedCard", card);
  ASSERT_TRUE(red.is_valid());
  EXPECT_EQ(baseOf(red), card);
  EXPECT_FALSE(baseOf(card).is_valid());
  EXPECT_THAT(variantsOf(card), ElementsAre(red));
  EXPECT_EQ(templateOf(red), card);
  EXPECT_TRUE(usesTemplate(red, card));
  EXPECT_FALSE(usesTemplate(card, red));
  EXPECT_TRUE(red.has(flecs::Prefab));
  EXPECT_THAT(changes(red), ElementsAre());
  setText(red, "title", "Red");
  EXPECT_THAT(changes(red), ElementsAre("title.TextVisual.text"));

  const flecs::entity plain = instantiate(root, card);
  const flecs::entity one = instantiate(root, red);
  EXPECT_EQ(templateOf(one), red);
  EXPECT_THAT(texts(one), ElementsAre("Red", "Note"));
  EXPECT_THAT(instancesOf(card), ElementsAre(plain)) << "neither the variant nor its instances";

  setText(card, "title", "Base");
  setText(card, "note", "New note");
  frame();
  EXPECT_THAT(texts(plain), ElementsAre("Base", "New note"));
  EXPECT_THAT(texts(red), ElementsAre("Red", "New note"));
  EXPECT_THAT(texts(one), ElementsAre("Red", "New note")) << "in the same frame";

  ASSERT_TRUE(revertOverride<TextVisual>(part(red, "title"), "text"));
  frame();
  EXPECT_THAT(texts(one), ElementsAre("Base", "New note"));
}

TEST_F(VariantTest, WhatAVariantAddsAndRemovesStaysWhenTheBaseChanges) {
  const flecs::entity card = makeCard();
  const flecs::entity variant = makeVariant(world, "Variant", card, Hidden{});
  part(variant, "note").destruct();
  part(variant, "title").remove<TextVisual>();
  spawn(variant, TextVisual{.text = "Badge"}, Part{"badge"});
  EXPECT_THAT(changes(variant), ElementsAre("root +Hidden", "-note", "title -TextVisual", "+badge"));
  const flecs::entity one = instantiate(root, variant);

  setText(card, "note", "Changed");
  part(card, "title").ensure<TextVisual>().text = "Changed";
  spawn(part(card, "note"), TextVisual{.text = "Below"});  // under what the variant left out
  spawn(card, TextVisual{.text = "Footer"}, Part{"footer"});
  templateChanged(card);
  frame();
  for (const flecs::entity e : {variant, one}) {
    EXPECT_FALSE(part(e, "note").is_valid());
    EXPECT_FALSE(part(e, "title").has<TextVisual>());
    EXPECT_TRUE(e.has<Hidden>());
    EXPECT_THAT(texts(e), ElementsAre("-", "Footer", "Badge")) << "what it adds comes last, as in a file";
  }

  const std::vector<flecs::entity> removed = removedParts(variant);
  ASSERT_EQ(removed.size(), 1U);
  EXPECT_EQ(removed[0], part(card, "note"));
  ASSERT_TRUE(restorePart(variant, removed[0]).is_valid());
  EXPECT_FALSE(restorePart(variant, removed[0]).is_valid()) << "it is there";
  EXPECT_TRUE(removedParts(variant).empty());
  ASSERT_TRUE(revertOverride<TextVisual>(part(variant, "title"), "text"));  // the component again
  templateChanged(variant);
  frame();
  EXPECT_THAT(texts(one), ElementsAre("Changed", "Changed", "Footer", "Badge"));
  EXPECT_THAT(texts(part(one, "note")), ElementsAre("Below"));
}

TEST_F(VariantTest, AddedChildrenKeepTheirPlaceBeforeWhatFollowsThem) {
  const flecs::entity card = makeCard();
  const flecs::entity variant = makeVariant(world, "Variant", card);
  const flecs::entity icon = spawn(variant, TextVisual{.text = "Icon"}, Part{"icon"});
  spawn(variant, TextVisual{.text = "Last"});
  const auto order = [&](flecs::entity parent, std::vector<flecs::entity_t> ids) {
    parent.add(flecs::OrderedChildren);
    ecs_set_child_order(world.c_ptr(), parent.id(), ids.data(), static_cast<std::int32_t>(ids.size()));
    templateChanged(parent);
  };
  order(variant, {part(variant, "title").id(), icon.id(), part(variant, "note").id(), childrenOf(variant).back().id()});
  const flecs::entity one = instantiate(root, variant);
  EXPECT_THAT(texts(one), ElementsAre("Title", "Icon", "Note", "Last"));

  // The base puts something between: the icon stays with the note.
  const flecs::entity middle = spawn(card, TextVisual{.text = "Middle"}, Part{"middle"});
  order(card, {part(card, "title").id(), middle.id(), part(card, "note").id()});
  frame();
  EXPECT_THAT(texts(variant), ElementsAre("Title", "Middle", "Icon", "Note", "Last"));
  EXPECT_THAT(texts(one), ElementsAre("Title", "Middle", "Icon", "Note", "Last"));

  // It turns the order round, then drops the note.
  order(card, {part(card, "note").id(), middle.id(), part(card, "title").id()});
  frame();
  EXPECT_THAT(texts(variant), ElementsAre("Icon", "Note", "Middle", "Title", "Last"));
  part(card, "note").destruct();
  templateChanged(card);
  frame();
  EXPECT_THAT(texts(one), ElementsAre("Icon", "Middle", "Title", "Last"));
}

TEST_F(VariantTest, VariantsOfVariantsAndTemplatesThatUseThemFollowInOneSync) {
  const flecs::entity card = makeCard();
  const flecs::entity second = makeVariant(world, "Second", card);
  setText(second, "title", "Second");
  const flecs::entity third = makeVariant(world, "Third", second);
  setText(third, "note", "Third");
  const flecs::entity panel = makeTemplate(world, "Panel", LayoutContainer{});
  instantiate(panel, third, Part{"card"});
  const flecs::entity one = instantiate(root, panel);
  EXPECT_THAT(texts(part(one, "card")), ElementsAre("Second", "Third"));
  EXPECT_THAT(variantsOf(card), ElementsAre(second));
  EXPECT_TRUE(usesTemplate(panel, card));

  writeField<BoxVisual>(card, "color", R"({"x":0, "y":1, "z":0, "w":1})");
  setText(card, "title", "Base");
  setText(second, "note", "Note 2");
  frame();
  EXPECT_THAT(texts(part(one, "card")), ElementsAre("Second", "Third"));
  EXPECT_EQ(part(one, "card").get<BoxVisual>().color, (glm::vec4{0, 1, 0, 1}));
  EXPECT_FALSE(syncTemplates(world)) << "nothing is left to do";

  // No template gets into itself, through its variants neither.
  EXPECT_FALSE(instantiate(card, third).is_valid());
  EXPECT_FALSE(instantiate(second, panel).is_valid());
  EXPECT_FALSE(makeVariant(world, "Third", card).is_valid()) << "the name is taken";
  EXPECT_FALSE(makeVariant(world, "Fourth", one).is_valid()) << "no template";
}

TEST_F(VariantTest, AnInstanceOfAVariantIsNoLargerThanOneOfAPlainTemplate) {
  const flecs::entity card = makeCard();
  const flecs::entity variant = makeVariant(world, "Variant", makeVariant(world, "Between", card));
  const flecs::entity flat = instantiate(root, card);
  const flecs::entity one = instantiate(root, variant);
  EXPECT_EQ(shape(one), shape(flat));
  frame();
  EXPECT_EQ(shape(one), shape(flat)) << "laid out, too";
}

TEST_F(VariantTest, ACopyOfAVariantIsAVariantOfTheSameBase) {
  const flecs::entity card = makeCard();
  const flecs::entity variant = makeVariant(world, "Variant", card);
  setText(variant, "title", "Own");
  part(variant, "note").destruct();
  const flecs::entity twin = makeTemplateFrom(variant, "Twin");
  EXPECT_EQ(baseOf(twin), card);
  EXPECT_THAT(changes(twin), ElementsAre("-note", "title.TextVisual.text"));
  setText(card, "title", "Base");
  writeField<BoxVisual>(card, "color", R"({"x":0, "y":1, "z":0, "w":1})");
  frame();
  EXPECT_THAT(texts(twin), ElementsAre("Own"));
  EXPECT_EQ(twin.get<BoxVisual>().color, (glm::vec4{0, 1, 0, 1}));
}

TEST_F(VariantTest, AnInstanceWithItsChangesBecomesAVariant) {
  const flecs::entity card = makeCard();
  const flecs::entity one = instantiate(root, card, Part{"mine"}, Floating{}, Transform2D{.position = {50, 60}});
  int clicks = 0;
  one.observe<Click>([&](Click&) { ++clicks; });
  setText(one, "title", "Mine");
  part(one, "note").destruct();
  spawn(one, TextVisual{.text = "Badge"}, Part{"badge"});
  frame();
  const flecs::entity variant = makeVariantFrom(one, "Mine");
  ASSERT_TRUE(variant.is_valid());
  EXPECT_EQ(baseOf(variant), card);
  EXPECT_THAT(texts(variant), ElementsAre("Mine", "Badge"));
  EXPECT_FALSE(variant.has<Part>());
  EXPECT_EQ(templateOf(one), variant);
  EXPECT_EQ(templateOf(part(one, "badge")), variant);
  EXPECT_EQ(one.get<Transform2D>().position, (glm::vec2{50, 60}));
  one.emit<Click>({});
  EXPECT_EQ(clicks, 1) << "in place: its handlers stay";

  writeField<BoxVisual>(card, "color", R"({"x":0, "y":1, "z":0, "w":1})");
  setText(variant, "badge", "New");
  frame();
  EXPECT_EQ(one.get<BoxVisual>().color, (glm::vec4{0, 1, 0, 1}));
  EXPECT_THAT(texts(one), ElementsAre("Mine", "-", "New")) << "between them the event handler";
  EXPECT_FALSE(makeVariantFrom(part(one, "title"), "Part").is_valid()) << "not an instance's root";
  EXPECT_FALSE(makeVariantFrom(root, "Root").is_valid());
}

TEST_F(VariantTest, AReferenceToARemovedPartIsNoChangeOfItsOwn) {
  const flecs::entity base = makeTemplate(world, "Pair", LayoutContainer{});
  const flecs::entity grip = spawn(base, BoxVisual{}, Part{"grip"});
  const flecs::entity target = spawn(base, BoxVisual{}, Part{"target"});
  spawn(base, BoxVisual{}, Part{"other"});
  grip.set<Draggable>({.target = target});
  const flecs::entity variant = makeVariant(world, "Variant", base);
  part(variant, "target").destruct();
  EXPECT_THAT(changes(variant), ElementsAre("-target"));
  const flecs::entity one = instantiate(root, variant);
  ASSERT_TRUE(one.is_valid());
  frame();

  // The base refers to another part: the variant has that one and follows.
  grip.ensure<Draggable>().target = part(base, "other");
  templateChanged(base);
  frame();
  EXPECT_EQ(part(variant, "grip").get<Draggable>().target, part(variant, "other"));
  EXPECT_EQ(part(one, "grip").get<Draggable>().target, part(one, "other"));
  grip.ensure<Draggable>().target = target;
  templateChanged(base);
  frame();
  EXPECT_FALSE(part(variant, "grip").get<Draggable>().target.is_valid()) << "not the base's";
  EXPECT_THAT(changes(variant), ElementsAre("-target"));

  ASSERT_TRUE(restorePart(variant, target).is_valid());
  EXPECT_EQ(part(variant, "grip").get<Draggable>().target, part(variant, "target"));
  EXPECT_THAT(changes(variant), ElementsAre());
  frame();
  EXPECT_TRUE(part(one, "target").is_valid());
}

TEST_F(VariantTest, WithoutItsBaseAVariantIsATemplateOfItsOwn) {
  const flecs::entity card = makeCard();
  const flecs::entity variant = makeVariant(world, "Variant", card);
  const flecs::entity one = instantiate(root, variant);
  card.destruct();
  frame();
  EXPECT_FALSE(baseOf(variant).is_valid());
  EXPECT_THAT(texts(one), ElementsAre("Title", "Note"));
  setText(variant, "title", "Own");
  frame();
  EXPECT_THAT(texts(one), ElementsAre("Own", "Note"));
}

// Apply to template: applyChange(), applyChanges(), applyProblem().
class ApplyTest : public VariantTest {
 protected:
  void SetUp() override {
    VariantTest::SetUp();
    card = makeCard();
    one = instantiate(root, card);
    two = instantiate(root, card);
    frame();
  }
  using Kind = TemplateChange::Kind;
  static TemplateChange change(flecs::entity instance, Kind kind) {
    for (const TemplateChange& c : changesOf(instance)) {
      if (c.kind == kind) {
        return c;
      }
    }
    ADD_FAILURE() << "no such change";
    return {};
  }

  flecs::entity card;
  flecs::entity one;
  flecs::entity two;
};

TEST_F(ApplyTest, AValueReachesEveryInstanceWithoutOneOfItsOwn) {
  const flecs::entity three = instantiate(root, card);
  setText(one, "title", "One");
  setText(three, "title", "Three");
  const TemplateChange mine = change(one, Kind::Field);
  EXPECT_EQ(applyProblem(mine), "");
  ASSERT_TRUE(applyChange(mine));
  EXPECT_THAT(texts(card), ElementsAre("One", "Note"));
  EXPECT_THAT(texts(two), ElementsAre("One", "Note")) << "at once, without a frame";
  EXPECT_THAT(texts(three), ElementsAre("Three", "Note"));
  EXPECT_THAT(changes(one), ElementsAre());
  EXPECT_THAT(changes(three), ElementsAre("title.TextVisual.text"));

  EXPECT_FALSE(applyChange(mine)) << "no change any more";
  EXPECT_EQ(applyProblem(mine), "it is as in the template");
  setText(card, "title", "Later");
  frame();
  EXPECT_THAT(texts(one), ElementsAre("Later", "Note")) << "it follows again";
}

TEST_F(ApplyTest, ARecordedOverrideIsForgotten) {
  setText(one, "title", "One");
  setText(card, "title", "Card");
  frame();
  ASSERT_TRUE(part(one, "title").has<TemplateOverrides>());
  ASSERT_TRUE(applyChange(change(one, Kind::Field)));
  EXPECT_FALSE(part(one, "title").has<TemplateOverrides>());
  EXPECT_THAT(texts(two), ElementsAre("One", "Note"));
}

TEST_F(ApplyTest, ComponentsComeAndGo) {
  part(one, "title").set<Tooltip>({.text = "Tip"});
  part(one, "title").add<Interactive>();
  one.remove<BoxVisual>();
  EXPECT_THAT(changes(one), ::testing::UnorderedElementsAre("root -BoxVisual", "title +Tooltip", "title +Interactive"));
  EXPECT_THAT(applyChanges(one), ::testing::IsEmpty());
  EXPECT_EQ(part(two, "title").get<Tooltip>().text, "Tip");
  EXPECT_TRUE(part(two, "title").has<Interactive>());
  EXPECT_FALSE(two.has<BoxVisual>());
  EXPECT_THAT(changes(one), ElementsAre());
  EXPECT_THAT(changes(two), ElementsAre());
}

TEST_F(ApplyTest, AnAddedEntityBecomesTheTemplatesInItsPlace) {
  int clicks = 0;
  const flecs::entity mark = spawn(one, TextVisual{.text = "!"}, Part{"title"}, LayoutContainer{});
  spawn(mark, TextVisual{.text = "inner"}, Part{"inner"});
  mark.observe<Click>([&](Click&) { ++clicks; });
  // Before the note.
  one.add(flecs::OrderedChildren);
  const std::vector<flecs::entity_t> order{part(one, "title").id(), mark.id(), part(one, "note").id()};
  ecs_set_child_order(world, one, order.data(), 3);
  EXPECT_THAT(changes(one), ElementsAre("+title"));
  ASSERT_TRUE(applyChange(change(one, Kind::EntityAdded)));
  EXPECT_THAT(texts(card), ElementsAre("Title", "!", "Note"));
  EXPECT_THAT(texts(two), ElementsAre("Title", "!", "Note"));
  EXPECT_THAT(texts(one), ElementsAre("Title", "!", "Note")) << "no second one";
  EXPECT_EQ(part(card, "title2").get<TextVisual>().text, "!") << "the name was taken";
  EXPECT_EQ(part(one, "title2"), mark) << "the same entity";
  EXPECT_TRUE(part(two, "inner").is_valid());
  EXPECT_THAT(changes(one), ElementsAre());
  mark.emit<Click>({});
  EXPECT_EQ(clicks, 1) << "with its handler";
  setText(card, "title2", "?");
  frame();
  EXPECT_EQ(mark.get<TextVisual>().text, "?");
}

TEST_F(ApplyTest, ARemovedEntityGoesEverywhere) {
  setText(two, "note", "Two");
  part(one, "note").destruct();
  ASSERT_TRUE(applyChange(change(one, Kind::EntityRemoved)));
  EXPECT_THAT(texts(card), ElementsAre("Title"));
  EXPECT_THAT(texts(two), ElementsAre("Title")) << "as when it is deleted in the template";
  EXPECT_THAT(changes(one), ElementsAre());
}

TEST_F(ApplyTest, AVariantIsTheNearestTemplateAndPassesItOnToItsBase) {
  const flecs::entity variant = makeVariant(world, "Red", card);
  const flecs::entity red = instantiate(root, variant);
  setText(red, "title", "Red");
  spawn(red, TextVisual{.text = "!"}, Part{"mark"});
  part(red, "note").destruct();
  EXPECT_THAT(applyChanges(red), ::testing::IsEmpty());
  EXPECT_THAT(changes(red), ElementsAre());
  EXPECT_THAT(texts(variant), ElementsAre("Red", "!"));
  EXPECT_THAT(texts(card), ElementsAre("Title", "Note")) << "only the variant";
  EXPECT_THAT(texts(one), ElementsAre("Title", "Note"));

  EXPECT_THAT(applyChanges(variant), ::testing::IsEmpty());
  EXPECT_THAT(changes(variant), ElementsAre());
  EXPECT_THAT(texts(card), ElementsAre("Red", "!"));
  EXPECT_THAT(texts(one), ElementsAre("Red", "!"));
  EXPECT_THAT(texts(red), ElementsAre("Red", "!"));
  EXPECT_EQ(part(variant, "mark").get<InstanceOf>().node, part(card, "mark").id());
  EXPECT_EQ(part(red, "mark").get<InstanceOf>().node, part(variant, "mark").id());
  setText(card, "mark", "?");
  frame();
  EXPECT_THAT(texts(red), ElementsAre("Red", "?")) << "from the base through the variant";
}

TEST_F(ApplyTest, AnInstanceInsideATemplatePassesItsChangesToItsOwn) {
  const flecs::entity panel = makeTemplate(world, "Panel", LayoutContainer{});
  instantiate(panel, card, Part{"card"});
  const flecs::entity shown = instantiate(root, panel);
  setText(part(panel, "card"), "title", "Inner");
  frame();
  EXPECT_EQ(part(shown, "card.title").get<TextVisual>().text, "Inner");
  // The one in the scene differs from the panel, the one in the panel from the card.
  setText(shown, "card.note", "Shown");
  ASSERT_TRUE(applyChange(change(shown, Kind::Field)));
  EXPECT_EQ(part(panel, "card.note").get<TextVisual>().text, "Shown");
  EXPECT_THAT(texts(card), ElementsAre("Title", "Note"));
  const std::vector<TemplateChange> left = applyChanges(part(panel, "card"));
  EXPECT_THAT(texts(card), ElementsAre("Inner", "Shown"));
  EXPECT_THAT(texts(one), ElementsAre("Inner", "Shown"));
  ASSERT_EQ(left.size(), 1U);
  EXPECT_EQ(applyProblem(left[0]), "the name an instance has where it is used is its own");
}

TEST_F(ApplyTest, AnAddedInstanceBecomesANestedOneButNotOfItself) {
  const flecs::entity dot = makeTemplate(world, "Dot", BoxVisual{.size = {8, 8}});
  const flecs::entity added = instantiate(one, dot, Part{"dot"});
  added.ensure<BoxVisual>().size = {9, 9};
  ASSERT_TRUE(applyChange(change(one, Kind::EntityAdded)));
  EXPECT_EQ(templateOf(part(card, "dot")), dot);
  EXPECT_EQ(part(two, "dot").get<BoxVisual>().size, (glm::vec2{9, 9}));
  EXPECT_THAT(changes(one), ElementsAre());
  dot.ensure<BoxVisual>().color = {0, 0, 1, 1};
  templateChanged(dot);
  frame();
  EXPECT_EQ(added.get<BoxVisual>().color, (glm::vec4{0, 0, 1, 1})) << "through the card";

  instantiate(one, card);
  const TemplateChange self = change(one, Kind::EntityAdded);
  EXPECT_EQ(applyProblem(self), "it would put Card into itself");
  EXPECT_FALSE(applyChange(self));
}

TEST_F(ApplyTest, ReferencesTurnToTheTemplatesEntities) {
  const flecs::entity outside = spawn(root, BoxVisual{}, Part{"outside"});
  part(one, "title").set<Draggable>({.target = part(one, "note")});  // which adds Interactive
  EXPECT_THAT(applyChanges(one), ::testing::IsEmpty());
  EXPECT_EQ(part(card, "title").get<Draggable>().target, part(card, "note"));
  EXPECT_EQ(part(two, "title").get<Draggable>().target, part(two, "note"));
  EXPECT_THAT(changes(one), ElementsAre());

  part(one, "title").ensure<Draggable>().target = outside;
  const TemplateChange field = change(one, Kind::Field);
  EXPECT_EQ(applyProblem(field), "it refers to \"outside\", which Card does not have");
  EXPECT_FALSE(applyChange(field));
  EXPECT_EQ(part(two, "title").get<Draggable>().target, part(two, "note"));
  spawn(one, Draggable{.target = outside}, Part{"grip"});
  EXPECT_EQ(applyProblem(change(one, Kind::EntityAdded)), "it refers to \"outside\", which Card does not have");
  part(one, "grip").destruct();

  // To an entity that is itself an addition: that one first. Both ways in lists, too.
  const flecs::entity mark = spawn(one, BoxVisual{}, Part{"mark"});
  part(one, "title").ensure<Draggable>().target = mark;
  EXPECT_FALSE(applyChange(change(one, Kind::Field)));
  spawn(one, PathThrough{.points = {mark, part(one, "title")}}, Part{"line"});
  EXPECT_THAT(applyChanges(one), ::testing::IsEmpty());
  EXPECT_EQ(part(two, "title").get<Draggable>().target, part(two, "mark"));
  EXPECT_THAT(part(two, "line").get<PathThrough>().points, ElementsAre(part(two, "mark"), part(two, "title")));
  EXPECT_THAT(part(card, "line").get<PathThrough>().points, ElementsAre(part(card, "mark"), part(card, "title")));
  EXPECT_THAT(changes(one), ElementsAre());
}

TEST_F(ApplyTest, WhatIsAnInstancesOwnStaysOutAndIsNamed) {
  const flecs::entity placed =
      instantiate(root, card, Transform2D{.position = {50, 60}}, Floating{}, Part{"mine"}, Persist{"mine"});
  setText(placed, "title", "Mine");
  frame();
  const std::vector<TemplateChange> left = applyChanges(placed);
  EXPECT_THAT(texts(two), ElementsAre("Mine", "Note"));
  EXPECT_FALSE(card.has<Part>());
  EXPECT_FALSE(card.has<Persist>());
  EXPECT_FALSE(card.has<Floating>());
  EXPECT_EQ(two.get<Transform2D>().position.x, 0.0F);
  std::vector<std::string> reasons;
  std::ranges::transform(left, std::back_inserter(reasons), applyProblem);
  EXPECT_THAT(reasons, ::testing::UnorderedElementsAre("where an instance is placed is its own",
                                                       "where an instance is placed is its own",
                                                       "the name an instance has where it is used is its own",
                                                       "every instance would be saved under the same key"));
  EXPECT_FALSE(applyChange({.kind = Kind::EntityAdded, .entity = root}));
  EXPECT_EQ(applyProblem({.kind = Kind::EntityAdded, .entity = root}), "it is in no instance of a template");
}

TEST_F(ApplyTest, AVariantsFileLosesWhatItsBasesFileGets) {
  const flecs::entity variant = makeVariant(world, "Red", card);
  setText(variant, "title", "Red");
  spawn(variant, TextVisual{.text = "!"}, Part{"mark"});
  EXPECT_THAT(writeTemplate(variant).text, ::testing::HasSubstr("mark"));
  EXPECT_THAT(applyChanges(variant), ::testing::IsEmpty());
  EXPECT_THAT(writeTemplate(variant).text, ::testing::HasSubstr("variant(\"Red\", \"Card\")"));
  EXPECT_THAT(writeTemplate(card).text, ::testing::HasSubstr("node(\"mark\""));
}

TEST_F(TemplatesTest, PartPathsAreThosePartFindsSomethingBy) {
  const flecs::entity inner = makeTemplate(world, "PathInner");
  spawn(inner, Part{"label"});
  const flecs::entity outer = makeTemplate(world, "PathOuter");
  const flecs::entity group = spawn(outer, LayoutContainer{});  // without a name: looked through
  spawn(group, Part{"title"});
  spawn(outer, Part{"title"});  // the second of a name is not found
  instantiate(outer, inner, Part{"save"});
  instantiate(outer, inner);  // nothing leads into it
  const std::vector<std::string> expected{"title", "save", "save.label"};
  for (const flecs::entity e : {outer, instantiate(root, outer), makeVariant(world, "PathVariant", outer)}) {
    EXPECT_EQ(partPaths(e), expected);
    for (const std::string& path : partPaths(e)) {
      EXPECT_TRUE(part(e, path).is_valid()) << path;
    }
  }
  EXPECT_TRUE(partPaths({}).empty());
}

TEST_F(TemplatesTest, PlacingATemplatesChildrenReachesItsInstances) {
  const flecs::entity card = makeTemplate(world, "Rows", LayoutContainer{.direction = LayoutDirection::Column});
  const auto row = [](flecs::entity parent, const char* name, float height) {
    const flecs::entity made = spawn(parent, BoxVisual{}, LayoutItem{SizeRule::fixed(40), SizeRule::fixed(height)}, Part{name});
    made.set_name(name);
    return made;
  };
  const flecs::entity one = row(card, "one", 10);
  const flecs::entity two = row(card, "two", 20);
  const flecs::entity inner = spawn(card, LayoutContainer{.direction = LayoutDirection::Column}, Part{"inner"});
  const flecs::entity three = row(inner, "three", 10);
  const flecs::entity four = row(inner, "four", 20);
  const flecs::entity instance = instantiate(root, card);
  frame();
  frame();
  const auto y = [&](const char* name) { return part(instance, name).get<Transform2D>().position.y; };
  EXPECT_LT(y("one"), y("two"));
  EXPECT_LT(y("three"), y("four"));

  placeAfter(one, two);  // marks the template by itself
  frame();
  EXPECT_LT(y("two"), y("one"));
  placeBefore(four, three);  // in a container inside
  frame();
  EXPECT_LT(y("four"), y("three"));
}

TEST_F(TemplatesTest, AnInstanceWithACopyOfAPartIsReorderedToo) {
  const flecs::entity card = makeCard();
  const flecs::entity instance = instantiate(root, card);
  const flecs::entity copy = cloneSubtree(part(instance, "title"), instance);  // made from the same entity
  ASSERT_TRUE(copy.has<InstanceOf>());
  frame();
  placeAfter(card.lookup("title"), card.lookup("note"));
  frame();
  EXPECT_THAT(childrenOf(instance), ElementsAre(part(instance, "note"), part(instance, "title"), copy));
}

}  // namespace
