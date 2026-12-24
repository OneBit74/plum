// SPDX-License-Identifier: MPL-2.0
// Reflection (plum/ecs/reflection.hpp): every engine component has a role and the editable
// and computed ones are described; every described field reads as JSON and writes back
// unchanged; writes follow the engine's rules (observers see them, layout follows in the
// next update) and leave the field alone when the JSON does not fit.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <set>
#include <string>
#include <vector>

#include "describe.hpp"
#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "mocks.hpp"

namespace {

using namespace plum;
using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;

class ReflectionTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
    ON_CALL(renderer, contentScale()).WillByDefault(Return(1.0F));
    registerReflection(world);
  }

  void frame() { ui.update(root, {}, renderer); }

  // One of everything an application makes, so components registered on first use exist.
  void buildEverything() {
    const flecs::entity window = makeWindow(root, {.title = "All"});
    makeLabel(window, "Label");
    makeButton(window, "Button");
    spawn(window, Checkbox{.label = "Check"});
    spawn(window, ToggleSwitch{.label = "Switch"});
    spawn(window, RadioGroup{.options = {"A", "B"}, .selected = 0});
    spawn(window, Slider{});
    spawn(window, Dropdown{.options = {"One", "Two"}});
    spawn(window, NumberField{});
    spawn(window, ProgressBar{.value = 0.5F});
    spawn(window, ColorPicker{});
    spawn(window, Tabs{.labels = {"A", "B"}, .closable = true, .reorderable = true});
    spawn(window, TextField{.placeholder = "Type"}, LayoutItem{.width = SizeRule::fixed(100)});
    spawn(window, ContextMenu{.items = {{.label = "Item"}}}, BoxVisual{.size = {10, 10}});
    spawn(window, Tooltip{.text = "Tip"}, BoxVisual{.size = {10, 10}});
    spawn(window, ScrollContainer{}, LayoutItem{.height = SizeRule::fixed(40)});
    spawn(window, ResizeHandle{.target = window});
    spawn(window, ReorderableChildren{});
    spawn(window, TreeView{.items = {{.key = 1, .label = "Root"}, {.key = 2, .label = "Leaf", .depth = 1}},
                           .expanded = {1}, .selected = 2});
    makeNativeWindow(world, {.title = "Native"});
    const flecs::entity card = makeTemplate(world, "Card", BoxVisual{.size = {10, 10}});
    spawn(card, TextVisual{.text = "Title"}, Part{"title"});
    part(instantiate(window, card), "title").set<TextVisual>({.text = "Own"});
    writeField<TextVisual>(part(card, "title"), "text", "\"New\"");  // the instance keeps "Own": an override
    for (int i = 0; i < 3; ++i) {
      frame();
    }
  }

  // The engine's components: those flecs knows under the plum namespace.
  std::vector<flecs::entity> engineComponents() {
    std::vector<flecs::entity> components;
    world.query_builder().with<flecs::Component>().build().each([&](flecs::entity component) {
      const std::string path = component.path(".", "").c_str();
      if (path.starts_with("plum.")) {
        components.push_back(component);
      }
    });
    return components;
  }

  flecs::world world;
  NiceMock<testing_support::MockRenderer> renderer;
  UiSystem ui{world};
  flecs::entity root = spawn(world.entity(), LayoutContainer{});
};

TEST_F(ReflectionTest, EveryEngineComponentHasARoleAndTheShownOnesAreDescribed) {
  buildEverything();
  std::vector<std::string> missing;
  std::vector<std::string> undescribed;
  for (const flecs::entity component : engineComponents()) {
    const std::string path = component.path(".", "").c_str();
    const std::optional<ComponentRole> role = componentRole(component);
    if (!role) {
      missing.push_back(path);
      continue;
    }
    const bool shown = *role == ComponentRole::Editable || *role == ComponentRole::Computed;
    const bool tag = component.get<flecs::Component>().size == 0;
    if (shown && !tag && fieldsOf(component).empty()) {
      undescribed.push_back(path);
    }
  }
  EXPECT_THAT(missing, ::testing::IsEmpty()) << "give these a role in reflection.cpp";
  EXPECT_THAT(undescribed, ::testing::IsEmpty()) << "describe these fields in reflection.cpp";
}

// Tools list components by what they are for: every editable engine component is in one
// of the engine's groups.
TEST_F(ReflectionTest, EveryEditableEngineComponentHasAGroup) {
  buildEverything();
  std::vector<std::string> ungrouped;
  for (const flecs::entity component : engineComponents()) {
    if (componentRole(component) == ComponentRole::Editable &&
        !std::ranges::contains(engineComponentGroups(), std::string_view{componentGroup(component)})) {
      ungrouped.push_back(component.path(".", "").c_str());
    }
  }
  EXPECT_THAT(ungrouped, ::testing::IsEmpty()) << "give these a group in registerGroups (reflection.cpp)";
  EXPECT_EQ(componentGroup(world.component<BoxVisual>()), "Visuals");
  EXPECT_EQ(componentGroup(world.component<LayoutRect>()), "") << "computed: not added by tools";
}

// Tools offer a color picker for colors: every vec4 (or optional vec4) member of the
// engine's described types is marked as a color, unless it is one of the vectors below.
TEST_F(ReflectionTest, EveryColorMemberIsMarked) {
  buildEverything();
  const flecs::entity vec4 = world.component<glm::vec4>();
  const flecs::entity optionalVec4 = world.component<std::optional<glm::vec4>>();
  const std::set<std::string> notColors{"padding", "cornerRadii", "uv", "slices", "p0", "p1", "p2", "p3"};
  std::vector<std::string> unmarked;
  world.each([&](flecs::entity type, const EcsStruct&) {
    const std::string path = type.path(".", "").c_str();
    if (!path.starts_with("plum.")) {
      return;
    }
    for (const FieldInfo& field : fieldsOf(type)) {
      if ((field.type == vec4 || field.type == optionalVec4) && !isColorMember(type, field.name) &&
          !notColors.contains(field.name)) {
        unmarked.push_back(path + "." + field.name);
      }
    }
  });
  EXPECT_THAT(unmarked, ::testing::IsEmpty()) << "mark these with markColors in reflection.cpp (or list them here)";
  EXPECT_TRUE(isColorMember(world.component<InteractiveColors>(), "hovered"));
  EXPECT_FALSE(isColorMember(world.component<BoxVisual>(), "cornerRadii"));
}

// Every described field of every component on the entities of a full UI reads as JSON and
// writes back unchanged, one field at a time and as a whole component.
TEST_F(ReflectionTest, EveryDescribedFieldRoundTripsThroughJson) {
  buildEverything();
  int fields = 0;
  std::set<std::string> components;
  for (const flecs::entity component : engineComponents()) {
    if (componentRole(component) != ComponentRole::Editable || fieldsOf(component).empty()) {
      continue;
    }
    world.query_builder().with(component).build().each([&](flecs::entity entity) {
      const std::string name = component.path(".", "").c_str();
      components.insert(name);
      const std::optional<std::string> whole = readField(entity, component, "");
      ASSERT_TRUE(whole) << name;
      for (const FieldInfo& field : fieldsOf(component)) {
        const std::optional<std::string> before = readField(entity, component, field.name);
        ASSERT_TRUE(before) << name << "." << field.name;
        EXPECT_TRUE(writeField(entity, component, field.name, *before)) << name << "." << field.name << " = " << *before;
        EXPECT_EQ(readField(entity, component, field.name), before) << name << "." << field.name;
        ++fields;
      }
      EXPECT_TRUE(writeField(entity, component, "", *whole)) << name << " = " << *whole;
      EXPECT_EQ(readField(entity, component, ""), whole) << name;
    });
  }
  EXPECT_GT(fields, 100);
  EXPECT_TRUE(components.contains("plum.LayoutItem"));
  EXPECT_TRUE(components.contains("plum.Dropdown"));
  EXPECT_TRUE(components.contains("plum.TextField"));
}

TEST_F(ReflectionTest, FieldsReadAsJsonByNameAndDottedPath) {
  const flecs::entity box = spawn(root, BoxVisual{.size = {40, 20}, .color = {1, 0, 0, 1}});
  EXPECT_EQ(readField<BoxVisual>(box, "size"), R"({"x":40, "y":20})");
  EXPECT_EQ(readField<BoxVisual>(box, "size.y"), "20");
  EXPECT_FALSE(readField<BoxVisual>(box, "nope"));
  EXPECT_FALSE(readField<LayoutItem>(box, "width")) << "the entity has no LayoutItem";

  std::vector<std::string> names;
  for (const FieldInfo& field : fieldsOf(world.component<BoxVisual>())) {
    names.push_back(field.name);
  }
  EXPECT_THAT(names, ::testing::ElementsAre("size", "color", "pivot", "cornerRadii"));
}

TEST_F(ReflectionTest, EnumsOptionalsListsAndEntitiesHaveReadableJson) {
  const flecs::entity target = world.entity("target");
  const flecs::entity e = spawn(root, LayoutContainer{.direction = LayoutDirection::Row},
                                LayoutItem{.alignSelf = LayoutAlign::Center},
                                Draggable{.target = target}, RadioGroup{.options = {"A", "B"}});
  EXPECT_EQ(readField<LayoutContainer>(e, "direction"), R"("Row")");
  EXPECT_EQ(readField<LayoutItem>(e, "alignSelf"), R"(["Center"])");
  EXPECT_EQ(readField<Draggable>(e, "target"), R"("target")");
  EXPECT_EQ(readField<RadioGroup>(e, "options"), R"(["A", "B"])");

  EXPECT_TRUE(writeField<LayoutContainer>(e, "direction", R"("Column")"));
  EXPECT_EQ(e.get<LayoutContainer>().direction, LayoutDirection::Column);
  EXPECT_TRUE(writeField<LayoutItem>(e, "alignSelf", "[]"));
  EXPECT_FALSE(e.get<LayoutItem>().alignSelf.has_value());
  EXPECT_TRUE(writeField<LayoutItem>(e, "alignSelf", R"(["End"])"));
  EXPECT_EQ(e.get<LayoutItem>().alignSelf, LayoutAlign::End);
  EXPECT_TRUE(writeField<RadioGroup>(e, "options", R"(["X", "Y", "Z"])"));
  EXPECT_THAT(e.get<RadioGroup>().options, ::testing::ElementsAre("X", "Y", "Z"));
  EXPECT_TRUE(writeField<Draggable>(e, "target", R"("target")"));
  EXPECT_EQ(e.get<Draggable>().target, target);
}

// Keys (std::uint64_t, which is flecs::entity_t) are numbers, not entity paths.
TEST_F(ReflectionTest, TreeKeysAreNumbers) {
  const flecs::entity e = spawn(root, TreeView{.items = {{.key = 7, .label = "Seven"}}, .expanded = {7, 9},
                                               .selected = 7});
  EXPECT_EQ(readField<TreeView>(e, "selected"), "[7]");
  EXPECT_EQ(readField<TreeView>(e, "expanded"), "[7, 9]");
  EXPECT_EQ(readField<TreeView>(e, "items"), R"([{"key":7, "label":"Seven", "depth":0, "hasChildren":false, "icon":-1, "color":[]}])");
  EXPECT_TRUE(writeField<TreeView>(e, "selected", "[12345678901]"));
  EXPECT_EQ(e.get<TreeView>().selected, 12345678901U);
  EXPECT_TRUE(writeField<TreeView>(e, "expanded", "[]"));
  EXPECT_TRUE(e.get<TreeView>().expanded.empty());
}

// A write counts as set(): observers see it, and the layout follows in the next update.
TEST_F(ReflectionTest, AWriteIsSeenByObserversAndLaidOutInTheNextUpdate) {
  const flecs::entity box = spawn(root, BoxVisual{.size = {10, 10}}, LayoutItem{.width = SizeRule::fixed(50)});
  frame();
  ASSERT_EQ(box.get<LayoutRect>().size.x, 50.0F);
  int seen = 0;
  world.observer<const LayoutItem>().event(flecs::OnSet).each([&](flecs::entity, const LayoutItem&) { ++seen; });

  EXPECT_TRUE(writeField<LayoutItem>(box, "width", R"({"kind":"Fixed", "value":120})"));
  EXPECT_EQ(seen, 1);
  frame();
  EXPECT_EQ(box.get<LayoutRect>().size.x, 120.0F);

  EXPECT_TRUE(writeField<LayoutItem>(box, "width.value", "80"));  // part of a member
  EXPECT_EQ(seen, 2);
  frame();
  EXPECT_EQ(box.get<LayoutRect>().size.x, 80.0F);
}

TEST_F(ReflectionTest, AnObjectMayNameSomeMembersOnly) {
  const flecs::entity box = spawn(root, BoxVisual{.size = {40, 20}, .color = {1, 0, 0, 1}});
  EXPECT_TRUE(writeField<BoxVisual>(box, "", R"({"size":{"y":30}})"));
  EXPECT_EQ(box.get<BoxVisual>().size, glm::vec2(40, 30));
  EXPECT_EQ(box.get<BoxVisual>().color, glm::vec4(1, 0, 0, 1));
}

TEST_F(ReflectionTest, JsonThatDoesNotFitChangesNothing) {
  const flecs::entity box = spawn(root, BoxVisual{.size = {40, 20}});
  EXPECT_FALSE(writeField<BoxVisual>(box, "size", R"({"x":1, "y":)"));
  EXPECT_FALSE(writeField<BoxVisual>(box, "size", R"({"x":1, "y":2} trailing)"));
  EXPECT_FALSE(writeField<BoxVisual>(box, "size", R"("text")"));
  EXPECT_FALSE(writeField<BoxVisual>(box, "nope", "1"));
  EXPECT_EQ(box.get<BoxVisual>().size, glm::vec2(40, 20));
}

// Members the type no longer has are skipped (a file written before a field was removed).
TEST_F(ReflectionTest, UnknownMembersInAnObjectAreSkipped) {
  const flecs::entity box = spawn(root, BoxVisual{.size = {40, 20}});
  EXPECT_TRUE(writeField<BoxVisual>(box, "size", R"({"x":1, "gone":2})"));
  EXPECT_EQ(box.get<BoxVisual>().size, glm::vec2(1, 20));
}

TEST_F(ReflectionTest, ComputedComponentsAreReadButNotWritten) {
  const flecs::entity box = spawn(root, BoxVisual{.size = {10, 10}}, LayoutItem{.width = SizeRule::fixed(50)});
  frame();
  EXPECT_EQ(componentRole(world.component<LayoutRect>()), ComponentRole::Computed);
  EXPECT_EQ(readField<LayoutRect>(box, "size.x"), "50");
  EXPECT_FALSE(writeField<LayoutRect>(box, "size.x", "70"));
  EXPECT_EQ(box.get<LayoutRect>().size.x, 50.0F);
  EXPECT_EQ(componentRole(world.component<Click>()), ComponentRole::Event);
  EXPECT_EQ(componentRole(world.component<SizeRule>()), ComponentRole::Value);
}

struct Health {
  float value{100.0F};
  std::string label{};
};
struct Unknown {
  int x{0};
};

TEST_F(ReflectionTest, ApplicationComponentsAreDescribedWithReflect) {
  reflect<Health>(world).member(&Health::value, "value").member(&Health::label, "label");
  const flecs::entity e = spawn(root, Health{.label = "hero"}, Unknown{});
  EXPECT_EQ(componentRole(world.component<Health>()), ComponentRole::Editable);
  EXPECT_EQ(componentGroup(world.component<Health>()), "");
  reflect<Unknown>(world, ComponentRole::Editable, "Gameplay");
  EXPECT_EQ(componentGroup(world.component<Unknown>()), "Gameplay");
  world.component<Unknown>().remove<Reflection>();
  EXPECT_EQ(readField<Health>(e, ""), R"({"value":100, "label":"hero"})");
  EXPECT_TRUE(writeField<Health>(e, "value", "42.5"));
  EXPECT_EQ(e.get<Health>().value, 42.5F);

  markColors(world.component<Health>(), {"label"});  // any member can be marked
  EXPECT_TRUE(isColorMember(world.component<Health>(), "label"));
  EXPECT_FALSE(isColorMember(world.component<Health>(), "value"));

  EXPECT_FALSE(componentRole(world.component<Unknown>())) << "not described: shown by name and size";
  EXPECT_FALSE(readField<Unknown>(e, ""));
  EXPECT_FALSE(writeField<Unknown>(e, "x", "1"));
}

struct Late {
  int value{0};
};
int lateDescriptions = 0;
std::vector<flecs::entity> written;

// What areas add (describe.hpp): in a world that is described already it counts at once.
TEST_F(ReflectionTest, AreasAddDescriptionsAndHearOfWrittenFields) {
  lateDescriptions = 0;
  written.clear();
  const auto describe = [](const flecs::world& w) {
    ++lateDescriptions;
    detail::as<Late>(w, ComponentRole::Editable).member(&Late::value, "value");
  };
  void (*const added)(const flecs::world&) = describe;
  detail::addDescriptions(world, added);
  detail::addDescriptions(world, added);
  EXPECT_EQ(lateDescriptions, 1);
  void (*const hear)(flecs::entity) = [](flecs::entity e) { written.push_back(e); };
  detail::addFieldWritten(world, hear);
  detail::addFieldWritten(world, hear);
  const flecs::entity e = spawn(root, Late{});
  EXPECT_TRUE(writeField<Late>(e, "value", "3"));
  EXPECT_FALSE(writeField<Late>(e, "value", "no number"));
  EXPECT_THAT(written, ::testing::ElementsAre(e));

  // Added before the world is described: with everything else, once.
  flecs::world fresh;
  detail::addDescriptions(fresh, added);
  EXPECT_EQ(lateDescriptions, 1);
  registerReflection(fresh);
  registerReflection(fresh);
  EXPECT_EQ(lateDescriptions, 2);
}

TEST_F(ReflectionTest, RegisteringTwiceChangesNothing) {
  const std::size_t before = fieldsOf(world.component<BoxVisual>()).size();
  registerReflection(world);
  EXPECT_EQ(fieldsOf(world.component<BoxVisual>()).size(), before);
}

}  // namespace
