// SPDX-License-Identifier: MPL-2.0
// Template files (plum/ecs/template_file.hpp): the same files (template_files/*.plum) are
// compiled here with #include and read by the parser; both must make the same templates.
// The writer's text must make them again; what it cannot hold it lists.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/links.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/table_view.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/template_file.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/ecs/ui_texture.hpp"
#include "template_file_types.hpp"
#include "test_paths.hpp"

namespace {

using namespace plum;
using template_file_test::Health;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

struct Undescribed {
  int value{0};
};

void defineCompiled(flecs::world& world) {
  using namespace plum::template_file;
  const auto button = defineTemplate(world,
#include "template_files/button.plum"
  );
  ASSERT_TRUE(button) << button.error().message;
  const auto card = defineTemplate(world,
#include "template_files/card.plum"
  );
  ASSERT_TRUE(card) << card.error().message;
  const auto danger = defineTemplate(world,
#include "template_files/danger_button.plum"
  );
  ASSERT_TRUE(danger) << danger.error().message;
  const auto panel = defineTemplate(world,
#include "template_files/panel.plum"
  );
  ASSERT_TRUE(panel) << panel.error().message;
}

std::string fileText(const std::string& name) {
  std::ifstream file{plum::testing_support::testTemplates() / name};
  return {std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

// Everything described on the entity and below it, as text.
void dump(flecs::entity entity, const std::string& indent, std::string& out) {
  std::vector<std::string> lines;
  entity.each([&](flecs::id id) {
    if (id.is_pair() || std::string_view{id.entity().path(".", "").c_str()}.starts_with("flecs.")) {
      return;
    }
    lines.push_back(indent + "  " + id.entity().path().c_str() + " " +
                    readField(entity, id.entity(), "").value_or("(tag)") + "\n");
  });
  std::ranges::sort(lines);
  out += indent + "[" + (entity.name().length() > 0 ? entity.name().c_str() : "") + "]\n";
  for (const std::string& line : lines) {
    out += line;
  }
  entity.children([&](flecs::entity child) { dump(child, indent + "  ", out); });
}
// Entity ids depend on the order things were made in: replaced by the entities' places.
std::string dumpTemplates(flecs::world& world) {
  std::string out;
  std::vector<std::pair<std::string, std::string>> ids;
  const auto number = [&](this const auto& self, flecs::entity entity) -> void {
    const std::string place = "@" + std::to_string(ids.size() / 2);
    const std::string id = std::to_string(entity.id());
    ids.emplace_back("\"#" + id + "\"", place);
    ids.emplace_back("{\"node\":" + id + "}", place);
    entity.children([&](flecs::entity child) { self(child); });
  };
  for (const flecs::entity templ : templatesOf(world)) {
    dump(templ, "", out);
    number(templ);
  }
  for (const auto& [id, place] : ids) {
    for (std::size_t at = out.find(id); at != std::string::npos; at = out.find(id, at)) {
      out.replace(at, id.size(), place);
    }
  }
  return out;
}

struct TemplateWorld {
  TemplateWorld() {
    reflect<Health>(world).member(&Health::points, "points").member(&Health::name, "name");
  }
  void read(const std::string& text) {
    const auto made = readTemplate(world, text);
    ASSERT_TRUE(made) << "line " << made.error().line << ": " << made.error().message << "\n" << text;
  }
  void readFiles() {
    read(fileText("button.plum"));
    read(fileText("card.plum"));
    read(fileText("danger_button.plum"));
    read(fileText("panel.plum"));
  }
  // "line: message", and that nothing was made.
  std::string errorOf(const std::string& text) {
    const std::size_t before = templatesOf(world).size();
    const auto made = readTemplate(world, text);
    EXPECT_EQ(templatesOf(world).size(), before);
    return made ? "" : std::to_string(made.error().line) + ": " + made.error().message;
  }
  flecs::entity get(const char* name) { return findTemplate(world, name); }
  flecs::world world;
};

TEST(TemplateFileTest, CompiledAndReadFilesMakeTheSameTemplates) {
  TemplateWorld compiled;
  defineCompiled(compiled.world);
  TemplateWorld read;
  read.readFiles();
  EXPECT_EQ(dumpTemplates(read.world), dumpTemplates(compiled.world));

  // Not merely the same, but right.
  for (TemplateWorld* made : {&compiled, &read}) {
    const flecs::entity card = made->get("Card");
    ASSERT_TRUE(card.is_valid());
    EXPECT_EQ(card.get<LayoutItem>().width, SizeRule::grow(2));
    EXPECT_EQ(card.get<LayoutItem>().maxSize, glm::vec2(480, LayoutItem{}.maxSize.y));
    EXPECT_EQ(card.get<LayoutContainer>().columns.size(), 3U);
    EXPECT_EQ(card.get<Health>().points, 7);
    const flecs::entity title = part(card, "title");
    EXPECT_EQ(title.get<TextVisual>().text, "Quotes \" and\ttabs, \\, \x01" "2 and \xC3\xBC, in pieces");
    EXPECT_EQ(part(card, "grip").get<Draggable>().target, card);
    const flecs::entity save = part(card, "save");
    ASSERT_TRUE(save.is_valid());
    EXPECT_EQ(templateOf(save), made->get("Button"));
    EXPECT_EQ(save.get<BoxVisual>().color, glm::vec4(0, 1, 0, 1));
    EXPECT_EQ(save.get<BoxVisual>().cornerRadii, glm::vec4(0)) << "a component replaces the whole value";
    EXPECT_EQ(save.get<LayoutContainer>().padding, glm::vec4(16, 8, 16, 8));
    const flecs::entity label = part(save, "label");
    EXPECT_EQ(label.get<TextVisual>().text, "Save");
    EXPECT_TRUE(label.has<Hidden>());
    EXPECT_EQ(save.get<Button>().label, label) << "the nested instance's own label";
    EXPECT_EQ(part(save, "badge").parent(), label);
    card.children([&](flecs::entity child) {
      if (const PathThrough* through = child.try_get<PathThrough>()) {
        EXPECT_THAT(through->points, ElementsAre(title, label));
      }
    });

    const auto parts = [](flecs::entity entity) {
      std::vector<std::string> names;
      entity.children([&](flecs::entity child) { names.push_back(child.has<Part>() ? child.get<Part>().name : "-"); });
      return names;
    };
    const flecs::entity danger = made->get("DangerButton");
    ASSERT_TRUE(danger.is_valid());
    EXPECT_EQ(baseOf(danger), made->get("Button"));
    EXPECT_FALSE(danger.has<Interactive>());
    EXPECT_EQ(danger.get<BoxVisual>().cornerRadii, glm::vec4(6)) << "one field changed, the rest is the base's";
    EXPECT_THAT(parts(danger), ElementsAre("mark", "-", "label", "badge"));
    EXPECT_EQ(danger.get<Button>().label, part(danger, "label"));
    EXPECT_EQ(part(danger, "label").get<TextVisual>().text, "Delete");
    const flecs::entity panel = made->get("Panel");
    EXPECT_THAT(parts(part(panel, "delete")), ElementsAre("-", "label", "dot", "badge"));
    EXPECT_FALSE(part(panel, "delete.label").has<WidgetPart>());
    EXPECT_FALSE(part(panel, "card.title").is_valid());
    EXPECT_FALSE(part(panel, "card.save.badge").is_valid());
    EXPECT_THAT(parts(part(panel, "card.save")), ElementsAre("icon", "label"));
  }
}

TEST(TemplateFileTest, WrittenTemplatesReadBackAsTheSameTemplates) {
  TemplateWorld first;
  first.readFiles();
  TemplateWorld second;
  std::vector<std::string> texts;
  for (const flecs::entity templ : templatesOf(first.world)) {
    const TemplateText written = writeTemplate(templ);
    EXPECT_THAT(written.lost, IsEmpty());
    second.read(written.text);
    texts.push_back(written.text);
  }
  // A component put on an instance over the template's comes back as overrides of the fields
  // that differ: the same values, but recorded.
  const auto withoutOverrides = [](const std::string& dumped) {
    std::string kept;
    std::istringstream lines{dumped};
    for (std::string line; std::getline(lines, line);) {
      kept += line.find("TemplateOverrides") == std::string::npos ? line + "\n" : "";
    }
    return kept;
  };
  EXPECT_EQ(withoutOverrides(dumpTemplates(second.world)), withoutOverrides(dumpTemplates(first.world)));
  // The text is stable: writing what was read gives it again.
  std::vector<std::string> again;
  for (const flecs::entity templ : templatesOf(second.world)) {
    again.push_back(writeTemplate(templ).text);
  }
  EXPECT_EQ(again, texts);
}

TEST(TemplateFileTest, TheWriterLeavesOutDefaultsAndBreaksLongLines) {
  TemplateWorld made;
  made.readFiles();
  EXPECT_EQ(writeTemplate(made.get("Button")).text, R"x(// PLUM template 1
node("Button",
  LayoutContainer{.padding = {12, 6, 12, 6}, .align = LayoutAlign::Center},
  BoxVisual{.color = {0.36F, 0.42F, 0.95F, 1}, .cornerRadii = {6, 6, 6, 6}},
  Interactive{},
  Button{},
  link<&Button::label>("label"),
  node("label", TextVisual{.text = "Button", .size = 14}, WidgetPart{}))
)x");
  const std::string card = writeTemplate(made.get("Card")).text;
  EXPECT_THAT(card, HasSubstr(".maxSize = {480, infinity}"));
  EXPECT_THAT(card, HasSubstr("with<&TextVisual::size>(\"label\", 14)"));
}

// Every engine component with every field away from its default: written, read, the same.
TEST(TemplateFileTest, EveryFieldOfEveryEngineComponentIsKept) {
  TemplateWorld first;
  flecs::world& world = first.world;
  const flecs::entity all = makeTemplate(world, "All");
  std::vector<std::string> missed;
  flecs::log::set_level(-4);  // most of the values below do not fit a field
  std::vector<flecs::entity> types;
  world.query_builder<const Reflection>().build().each([&](flecs::entity type, const Reflection& reflection) {
    if (reflection.role == ComponentRole::Editable) {
      types.push_back(type);
    }
  });
  for (const flecs::entity type : types) {
    const flecs::entity node = spawn(all);
    node.add(type);
    for (const FieldInfo& field : fieldsOf(type)) {
      const std::string kind = field.type.path().c_str();
      if (kind.find("entity") != std::string::npos) {
        const std::string self = "\"" + std::string{node.path(".", "").c_str()} + "\"";
        EXPECT_TRUE(writeField(node, type, field.name, kind.find("vector") == std::string::npos ? self : "[" + self + "]"));
        continue;
      }
      bool changed = false;
      const std::string before = readField(node, type, field.name).value_or("");
      for (const char* json : {"true", "false", "0.1", "3", "\"text\"", R"({"x":0.1,"y":2,"z":3,"w":4})", R"({"x":0.1,"y":2})", R"([0.1])",
                               R"([{"x":0.1,"y":2,"z":3,"w":4}])", R"(["Accent"])", R"(["Round"])", R"(["Center"])",
                               R"(["a","b"])", R"("Row")", R"("Column")", R"("Center")", R"([{"label":"L"}])",
                               R"([{"width":3}])", R"({"spacing":3})", R"({"kind":"Grow","value":2})", R"("Mac")",
                               R"([{"kind":"Percent","value":2}])", R"({"mode":"Single","keys":[1],"current":[1]})", R"([{"title":"T"}])",
                               R"({"column":2,"descending":true})"}) {
        if (writeField(node, type, field.name, json) && readField(node, type, field.name) != before) {
          changed = true;
          break;
        }
      }
      if (!changed) {
        missed.push_back(std::string{type.name().c_str()} + "." + field.name + " " + before);
      }
    }
  }
  flecs::log::set_level(-1);
  EXPECT_THAT(missed, IsEmpty()) << "none of the values above fits or changes these";
  const TemplateText text = writeTemplate(all);
  EXPECT_THAT(text.lost, IsEmpty());
  // Entities that are referred to get a part name in the file; here too, to compare.
  TemplateWorld second;
  second.read(text.text);
  TemplateWorld third;
  third.read(writeTemplate(second.get("All")).text);
  EXPECT_EQ(dumpTemplates(third.world), dumpTemplates(second.world));
  EXPECT_EQ(writeTemplate(second.get("All")).text, text.text);
}

TEST(TemplateFileTest, NumbersAreKeptExactly) {
  for (const float value : {0.1F, 1.0F / 3.0F, 1e-20F, 1e20F, 16777216.0F, -0.0F, 3.4028235e38F}) {
    TemplateWorld made;
    makeTemplate(made.world, "N", LayoutContainer{.gap = value});
    TemplateWorld second;
    second.read(writeTemplate(made.get("N")).text);
    EXPECT_EQ(second.get("N").get<LayoutContainer>().gap, value);
  }
}

TEST(TemplateFileTest, TemplatesMadeInCodeWithButtonsAreKept) {
  TemplateWorld made;
  registerWidgetComponents(made.world);
  const flecs::entity bar = makeTemplate(made.world, "Bar", LayoutContainer{});
  makeButton(bar, "Yes");
  makeButton(bar, "No");
  const TemplateText text = writeTemplate(bar);
  EXPECT_THAT(text.lost, IsEmpty());
  TemplateWorld second;
  second.read(text.text);
  std::vector<std::string> labels;
  second.get("Bar").children([&](flecs::entity button) {
    const flecs::entity label = button.get<Button>().label;
    EXPECT_EQ(label.parent(), button);
    labels.push_back(label.get<TextVisual>().text);
  });
  EXPECT_THAT(labels, ElementsAre("Yes", "No"));
}

// What a file cannot say of an entity without a part name, it can once the template that
// entity comes from names it.
TEST(TemplateFileTest, WhatHasNoPartNameIsToBeNamedWhereItComesFrom) {
  TemplateWorld made;
  const flecs::entity base = makeTemplate(made.world, "Base", LayoutContainer{});
  const flecs::entity text = spawn(base, TextVisual{.text = "A"});
  const flecs::entity box = spawn(base, BoxVisual{});
  const flecs::entity middle = makeVariant(made.world, "Middle", base);
  const flecs::entity variant = makeVariant(made.world, "Variant", middle);
  const auto child = [](flecs::entity of, int index) {
    return of.world().entity(ecs_get_ordered_children(of.world(), of).ids[index]);
  };
  // Changed, without a component, and something before it.
  child(variant, 0).set<TextVisual>({.text = "B"});
  child(variant, 1).remove<BoxVisual>();
  const flecs::entity added = spawn(variant, Hidden{});
  std::vector<flecs::entity_t> order{added.id(), child(variant, 0).id(), child(variant, 1).id()};
  ecs_set_child_order(made.world, variant, order.data(), 3);
  const TemplateText lossy = writeTemplate(variant);
  EXPECT_EQ(lossy.lost.size(), 3U) << ::testing::PrintToString(lossy.lost);
  EXPECT_THAT(lossy.lost, ::testing::Each(HasSubstr("(the template 'Base' has no part name for it: give it a Part there, and save that too)")));
  ASSERT_EQ(lossy.unnamed.size(), 2U);
  EXPECT_EQ(lossy.unnamed[0].entity, text);
  EXPECT_EQ(lossy.unnamed[1].entity, box);

  // A name only the variant gave does not help: its base's file has none.
  child(variant, 2).set<Part>({"box"});
  const TemplateText still = writeTemplate(variant);
  EXPECT_THAT(still.lost, ::testing::Contains(HasSubstr("that 'box' of an instance has no BoxVisual (the template 'Base'")));
  EXPECT_EQ(still.unnamed.back().name, "box");

  text.set<Part>({"text"});
  box.set<Part>({"box"});
  templateChanged(base);
  const TemplateText whole = writeTemplate(variant);
  EXPECT_THAT(whole.lost, IsEmpty());
  EXPECT_THAT(whole.unnamed, IsEmpty());
  TemplateWorld second;
  for (const flecs::entity templ : {base, middle, variant}) {
    second.read(writeTemplate(templ).text);
  }
  EXPECT_EQ(writeTemplate(second.get("Variant")).text, whole.text);
  EXPECT_THAT(whole.text, HasSubstr(R"(before("text", node(Hidden{})))"));
}

TEST(TemplateFileTest, TheWriterListsWhatAFileCannotHold) {
  TemplateWorld made;
  made.readFiles();
  const flecs::entity outside = made.world.entity();
  const flecs::entity lossy = makeTemplate(made.world, "Lossy", Undescribed{3}, Draggable{.target = outside});
  spawn(lossy, Part{"a"}).set_name("other");
  lossy.observe<Click>([](Click&) {});
  const flecs::entity nested = instantiate(lossy, made.get("Button"), Part{"b"});
  nested.remove<Interactive>();
  part(nested, "label").destruct();
  const TemplateText text = writeTemplate(lossy);
  EXPECT_THAT(text.lost, ::testing::UnorderedElementsAre(
                             HasSubstr("Undescribed"), HasSubstr("Draggable::target of the root"),
                             HasSubstr("Draggable::target of the root (cleared)"),
                             HasSubstr("event handlers of the root"), HasSubstr("entity name 'other'")));
  EXPECT_THAT(text.text, HasSubstr(R"(use("Button", "b", without("label"), without<Interactive>("")))"));

  // Of an instance: what has no Part to name it by.
  const flecs::entity base = makeTemplate(made.world, "Base", LayoutContainer{});
  spawn(base, Hidden{});
  const flecs::entity box = spawn(base, LayoutContainer{}, Part{"box"});
  spawn(base, Hidden{});
  spawn(box, Hidden{}, Part{"inner"});
  const flecs::entity variant = makeVariant(made.world, "Variant", base);
  std::vector<flecs::entity> children;
  variant.children([&](flecs::entity child) { children.push_back(child); });
  children.at(0).destruct();
  children.at(2).child_of(box.world().entity(part(variant, "box")));
  constexpr const char* kUnnamed = "(the template 'Base' has no part name for it: give it a Part there, and save that too)";
  EXPECT_THAT(writeTemplate(variant).lost,
              ElementsAre(::testing::AllOf(HasSubstr("a child of the root of an instance was removed"), HasSubstr(kUnnamed)),
                          ::testing::AllOf(HasSubstr("of an instance was moved"), HasSubstr(kUnnamed))));
  const auto baseChild = [&base](int index) { return base.world().entity(ecs_get_ordered_children(base.world(), base).ids[index]); };
  EXPECT_THAT(writeTemplate(variant).unnamed,
              ElementsAre(::testing::Field(&UnnamedPart::entity, baseChild(0)), ::testing::Field(&UnnamedPart::entity, baseChild(2))));
  EXPECT_THAT(writeTemplate(outside).lost, ElementsAre("not a template"));
  // What is left is still a file.
  TemplateWorld second;
  second.read(fileText("button.plum"));
  second.read(text.text);
}

TEST(TemplateFileTest, OverridesInAFileKeepTheirValueWhenTheNestedTemplateChanges) {
  TemplateWorld made;
  made.readFiles();
  const flecs::entity instance = instantiate(made.world.entity(), made.get("Card"));
  const flecs::entity label = part(made.get("Button"), "label");
  ASSERT_TRUE(writeField<TextVisual>(label, "size", "20"));
  ASSERT_TRUE(writeField<TextVisual>(label, "features", "\"tnum\""));
  syncTemplates(made.world);
  for (const flecs::entity card : {made.get("Card"), instance}) {
    const flecs::entity inCard = part(card, "save.label");
    EXPECT_EQ(inCard.get<TextVisual>().size, 14.0F) << "an override, though equal to the old value";
    EXPECT_EQ(inCard.get<TextVisual>().features, "tnum");
  }
}

TEST(TemplateFileTest, ErrorsNameTheLineAndMakeNothing) {
  TemplateWorld made;
  made.read(fileText("button.plum"));
  const std::vector<std::pair<std::string, std::string>> cases{
      {"node(\"A\",\n  BoxVisual{.colour = {1}})", "2: BoxVisual has no field 'colour'"},
      {"node(\"A\", LayoutContainer{.align = LayoutJustify::Center})", "is no LayoutAlign"},
      {"node(\"A\", LayoutContainer{.align = LayoutAlign::Middle})", "is no LayoutAlign"},
      {"node(\"A\", TextVisual{.size = \"big\"})", "expected a number"},
      {"node(\"A\", TextVisual{.size = 2 * 8})", "expected ',' or '}'"},
      {"node(\"A\", TextVisual{.size = 8F})", "bad number"},
      {"node(\"A\", TextVisual{.size = 010})", "octal"},
      {"node(\"A\", TextVisual{.wrap = 1})", "expected true or false"},
      {"node(\"A\", DrawOrder{.layer = 256})", "out of range"},
      {"node(\"A\", DrawOrder{.layer = 1.5F})", "bad number"},
      {"node(\"A\", BoxVisual{.color = {1}, .size = {1, 2}})", "size is out of order"},
      {"node(\"A\", BoxVisual{.size = {1, 2, 3}})", "glm::vec2 takes 2 values"},
      {"node(\"A\", BoxVisual{.size = glm::vec4{1}})", "expected glm::vec2{...}"},
      {"node(\"A\", ShadowVisual{.color = {0, 0, 0, 1}})", "expected glm::vec4{...}"},
      {"node(\"A\", LayoutItem{SizeRule::grow()})", "by name"},
      {"node(\"A\", Hidden{}, Hidden{})", "Hidden twice"},
      {"node(\"A\", surface(ThemeColor::Raised))", "no component 'surface'"},
      {"node(\"A\", LayoutRect{})", "no component 'LayoutRect'"},
      {"node(\"A\", Draggable{.target = 0})", "link<&Component::field>"},
      {"node(\"A\",\n Draggable{},\n link<&Draggable::target>(\"b\"))", "3: no part 'b'"},
      {"node(\"A\", link<&Draggable::target>(\"\"))", "has no Draggable"},
      {"node(\"A\", use(\"Missing\", \"x\"))", "no template 'Missing'"},
      {"node(\"A\", use(\"Button\", \"x\", with<&TextVisual::size>(\"icon\", 1)))", "no part 'icon'"},
      {"node(\"A\", use(\"Button\", \"x\", with<&Slider::value>(\"label\", 1)))", "has no Slider"},
      {"node(\"A\", use(\"A\", \"\"))", "would contain itself"},
      {"variant(\"A\",\n \"Missing\")", "no template 'Missing'"},
      {"variant(\"A\")", "expected ','"},
      {"variant(\"Button\", \"Button\")", "'Button' exists"},
      {"variant(\"A\", \"Button\",\n without(\"icon\"))", "2: no part 'icon'"},
      {"variant(\"A\", \"Button\", without(\"\"))", "names no part"},
      {"variant(\"A\", \"Button\", without<Slider>(\"label\"))", "has no Slider"},
      {"variant(\"A\", \"Button\", node(\"b\"), without(\"b\"))", "not from the template"},
      {"variant(\"A\", \"Button\", before(\"icon\", node()))", "no part 'icon'"},
      {"variant(\"A\", \"Button\", before(\"label\", Hidden{}))", "before() takes node() and use()"},
      {"variant(\"A\", \"Button\", before(\"label\"))", "before() takes node() and use()"},
      {"variant(\"A\", \"Button\",\n move(\"icon\", \"\"))", "2: no part 'icon'"},
      {"variant(\"A\", \"Button\",\n move(\"label\", \"icon\"))", "2: no part 'icon'"},
      {"variant(\"A\", \"Button\",\n moveBefore(\"label\", \"icon\"))", "2: no part 'icon'"},
      {"variant(\"A\", \"Button\", move(\"\", \"label\"))", "names no part"},
      {"variant(\"A\", \"Button\", moveBefore(\"label\", \"\"))", "names no part to stand before"},
      {"variant(\"A\", \"Button\", moveBefore(\"label\", \"label\"))", "cannot stand before itself"},
      {"variant(\"A\", \"Button\", move(\"label\", \"label\"))", "cannot go into itself"},
      {"variant(\"A\", \"Button\", node(\"b\"), move(\"b\", \"label\"))", "not from the template"},
      {"variant(\"A\", \"Button\", move(\"label\"))", "expected ','"},
      {"node(\"A\", node(\"box\"), use(\"Button\", \"x\"),\n move(\"x.label\", \"box\"))",
       "2: the part 'x.label' belongs to an instance of 'Button' and cannot leave it"},
      {"node(\"Button\")", "'Button' exists"},
      {"node(\"A\"", "expected ','"},
      {"node(\"A\") node(\"B\")", "text after the template"},
      {"node(\"A)", "a string without end"},
      {"node(\"A\") /* ", "a comment without end"},
      {"", "starts with node( or variant("},
      {"// PLUM template 2\nnode(\"A\")", "version 2 is not known"},
  };
  for (const auto& [text, message] : cases) {
    EXPECT_THAT(made.errorOf(text), HasSubstr(message)) << text;
  }
  EXPECT_FALSE(made.get("A").is_valid());
  made.read("node(\"A\")");  // the name is free after all of them
}

TEST(TemplateFileTest, AnErrorInACompiledFileMakesNothing) {
  using namespace plum::template_file;
  TemplateWorld made;
  const auto missing = defineTemplate(made.world, node("A", use("Missing", "x", Hidden{}), Hidden{}));
  ASSERT_FALSE(missing);
  EXPECT_EQ(missing.error().message, "no template 'Missing'");
  EXPECT_THAT(templatesOf(made.world), IsEmpty());
}

// ---- Do the engine's components fit the format? --------------------------------------------

template <class... C>
void expectFits(flecs::world& world, std::vector<flecs::entity_t>& seen) {
  static_assert((std::is_aggregate_v<C> && ...), "designated initializers need aggregates");
  (seen.push_back(world.component<C>().id()), ...);
}

TEST(TemplateFileTest, EveryEditableEngineComponentCanBeWrittenWithDesignatedInitializers) {
  TemplateWorld made;
  flecs::world& world = made.world;
  std::vector<flecs::entity_t> seen;
  expectFits<Transform2D, DrawOrder, StackingContext, ClipsChildren, Hidden, LayoutItem, LayoutContainer, Floating,
             ScrollContainer, BoxVisual, MaterialVisual, BorderVisual, GradientVisual, ShadowVisual, ImageVisual, TextVisual,
             PathVisual, PathThrough, PathImageVisual, ChainVisual, AtlasPageVisual, Theme, Themed,
             InteractiveColors, Interactive, TracksPointer, TakesWheel, PointerCursor, Link, StateFrom, Draggable, DropTarget,
             FileDropTarget, SnapPoint, SnapAnchor, Focusable, Adjustable, FocusesParent, OutOfTabOrder, AcceptsText, KeepsFocus, FocusMovesToNextRow, NoFocusRing, FocusRingStyle,
             KeyboardShortcuts, FocusNavigation, TextField, NumberField, Checkbox, ToggleSwitch, RadioGroup, Slider, Dropdown,
             ColorPicker, ProgressBar, TreeView, ListView, TableView, Tabs, SplitPane, DockSpace, ResizeHandle, ReorderableChildren,
             ContextMenu, MenuBar, Tooltip, Modal, NativeWindow, UiTexture, ShowsUiTexture, Button, Accessible, Persist, Animated, LayoutTransition, Part, Behaviors>(world, seen);

  world.query_builder<const Reflection>().build().each([&](flecs::entity type, const Reflection& reflection) {
    if (reflection.role != ComponentRole::Editable && reflection.role != ComponentRole::Value) {
      return;
    }
    if (reflection.role == ComponentRole::Editable && type != world.component<Health>()) {
      EXPECT_TRUE(std::ranges::contains(seen, type.id())) << type.path() << " is not in this test's list";
    }
    // Designators must follow the declaration order: the described order is that order.
    if (const EcsStruct* description = type.try_get<EcsStruct>()) {
      const auto* members = static_cast<const ecs_member_t*>(description->members.array);
      for (std::int32_t i = 1; i < description->members.count; ++i) {
        EXPECT_LT(members[i - 1].offset, members[i].offset) << type.path() << "." << members[i].name;
      }
    }
  });
}

}  // namespace
