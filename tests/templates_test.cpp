// Templates (plum/ecs/templates.hpp): instances are plain copies marked InstanceOf; template
// changes reach them (values unless overridden, added/removed components, added, removed,
// moved and reordered entities); nested templates pass changes on; cycles are refused;
// parts are found by name.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/undo.hpp"
#include "plum/ecs/widgets.hpp"
#include "mocks.hpp"

namespace {

using namespace plum;
using ::testing::ElementsAre;
using ::testing::NiceMock;
using ::testing::Return;

class TemplatesTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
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

  flecs::world world;
  UiSystem ui{world};
  NiceMock<testing_support::MockRenderer> renderer;
  flecs::entity root = spawn(world.entity(), LayoutContainer{.direction = LayoutDirection::Column});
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

}  // namespace
