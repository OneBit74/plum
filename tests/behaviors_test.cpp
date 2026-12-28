// SPDX-License-Identifier: MPL-2.0
// Behaviors (plum/ecs/behaviors.hpp): code named by templates runs once per instance with
// its parts, is reported when parts are missing, and is taken off and run again when a
// template change gives the instance other parts.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "plum/ecs/after_events.hpp"
#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/clone.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/template_file.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "ui_fixture.hpp"
#include "test_paths.hpp"

namespace {

using namespace plum;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Return;

struct CounterParts {
  PartRef add{"add"};
  PartRef value{"value"};
  PartRef reset{"reset", PartRef::Optional};
};
struct NoParts {};

class BehaviorsTest : public plum::testing_support::UiFixture {
 protected:
  BehaviorsTest() { root.set<LayoutContainer>({.direction = LayoutDirection::Column}); }
  void SetUp() override {
    ON_CALL(renderer, contentScale()).WillByDefault(Return(1.0F));
  }
  void frame() { ui.update(root, {}, renderer); }
  // A press and release at a local point of `e`, with real pointer input.
  void click(flecs::entity e) {
    const glm::vec2 at = e.get<WorldTransform2D>().matrix * glm::vec3{4, 4, 1};
    ui.update(root, {.pointer = {.position = at, .inside = true}}, renderer);
    ui.update(root, {.pointer = {.position = at, .primaryDown = true, .inside = true}}, renderer);
    ui.update(root, {.pointer = {.position = at, .inside = true}}, renderer);
  }
  static std::string text(flecs::entity e) { return e.get<TextVisual>().text; }

  void registerCounter() {
    behavior<CounterParts>(world, "counter", [this](flecs::entity, const CounterParts& parts) {
      ++runs;
      const State<int> count{0};
      bindText(parts.value, [count] { return std::to_string(count.get()); });
      parts.add->observe<Click>([count](Click&) { count.set(count.peek() + 1); });
      if (parts.reset) {
        parts.reset->observe<Click>([count](Click&) { count.set(0); });
      }
    });
  }
  flecs::entity makeCounter() {
    const flecs::entity counter = makeTemplate(world, "Counter", LayoutContainer{}, Behaviors{{"counter"}});
    makeButton(counter, "+").set<Part>({"add"});
    spawn(counter, TextVisual{.text = "-"}, Part{"value"});
    return counter;
  }

  int runs = 0;
};

TEST_F(BehaviorsTest, RunsOncePerInstanceWithItsParts) {
  registerCounter();
  const flecs::entity counter = makeCounter();
  EXPECT_EQ(runs, 0) << "not on the template";
  const flecs::entity a = instantiate(root, counter);
  EXPECT_EQ(runs, 1) << "in instantiate()";
  const flecs::entity b = instantiate(root, counter);
  frame();
  frame();
  EXPECT_EQ(runs, 2);
  click(part(a, "add"));
  click(part(a, "add"));
  click(part(b, "add"));
  EXPECT_EQ(text(part(a, "value")), "2");
  EXPECT_EQ(text(part(b, "value")), "1");
  EXPECT_FALSE(a.has<BehaviorErrors>());
}

TEST_F(BehaviorsTest, SeesTheComponentsGivenToInstantiate) {
  std::string seen;
  behavior<NoParts>(world, "look", [&](flecs::entity e, const NoParts&) { seen = text(e); });
  const flecs::entity templ = makeTemplate(world, "T", TextVisual{.text = "template"}, Behaviors{{"look"}});
  instantiate(root, templ, TextVisual{.text = "own"});
  EXPECT_EQ(seen, "own");
}

TEST_F(BehaviorsTest, AnInstanceMadeInAnEventHandlerGetsItsBehaviorInTheSameFrame) {
  registerCounter();
  const flecs::entity counter = makeCounter();
  const flecs::entity more = makeButton(root, "More");
  flecs::entity made;
  more.observe([&](Click&) { made = instantiate(root, counter); });
  frame();
  click(more);
  ASSERT_TRUE(made.is_valid());
  made = world.entity(made.id());
  EXPECT_EQ(runs, 1);
  EXPECT_EQ(text(part(made, "value")), "0");
  click(part(made, "add"));
  EXPECT_EQ(text(part(made, "value")), "1");
}

TEST_F(BehaviorsTest, MissingPartsAreReportedAndTheBehaviorRunsOnceTheyAreThere) {
  registerCounter();
  const flecs::entity counter = makeTemplate(world, "Counter", LayoutContainer{}, Behaviors{{"counter", "nobody"}});
  makeButton(counter, "+").set<Part>({"add"});

  const std::vector<BehaviorProblem> problems = behaviorProblems(counter);  // the template itself
  ASSERT_EQ(problems.size(), 2U) << "the optional part is no problem";
  EXPECT_EQ(problems[0].entity, counter);
  EXPECT_EQ(problems[0].behavior, "counter");
  EXPECT_EQ(problems[0].part, "value");
  EXPECT_EQ(problems[1].behavior, "nobody");
  EXPECT_EQ(problems[1].part, "");

  ::testing::internal::CaptureStderr();
  const flecs::entity a = instantiate(root, counter);
  instantiate(root, counter);
  frame();
  const std::string printed = ::testing::internal::GetCapturedStderr();
  EXPECT_EQ(printed,
            "plum: template \"Counter\": behavior \"counter\" needs the part \"value\", which is missing\n"
            "plum: template \"Counter\": behavior \"nobody\" is not registered\n")
      << "once, not per instance";
  EXPECT_EQ(runs, 0);
  ASSERT_TRUE(a.has<BehaviorErrors>());
  EXPECT_THAT(a.get<BehaviorErrors>().messages, ElementsAre(HasSubstr("\"value\""), HasSubstr("\"nobody\"")));

  spawn(counter, TextVisual{}, Part{"value"});
  templateChanged(counter);
  behavior<NoParts>(world, "nobody", [](flecs::entity, const NoParts&) {});
  frame();
  EXPECT_EQ(runs, 2);
  EXPECT_FALSE(a.has<BehaviorErrors>());
  EXPECT_THAT(behaviorProblems(root), IsEmpty());
  EXPECT_EQ(text(part(a, "value")), "0");
}

TEST_F(BehaviorsTest, OtherPartsDetachItAndRunItAgainWithoutDoubledHandlers) {
  registerCounter();
  const flecs::entity counter = makeCounter();
  const flecs::entity a = instantiate(root, counter);
  int own = 0;
  part(a, "add").observe([&](Click&) { ++own; });  // the application's handler stays
  frame();
  click(part(a, "add"));

  // A change that leaves the parts alone does not touch it.
  writeField<TextVisual>(part(counter, "value"), "size", "20");
  frame();
  EXPECT_EQ(runs, 1);
  EXPECT_EQ(text(part(a, "value")), "1");

  makeButton(counter, "0").set<Part>({"reset"});
  templateChanged(counter);
  frame();
  EXPECT_EQ(runs, 2);
  frame();
  click(part(a, "add"));
  EXPECT_EQ(text(part(a, "value")), "1") << "one handler, a new count";
  EXPECT_EQ(own, 2);
  EXPECT_EQ(part(a, "value").get<Bindings>().list.size(), 1U);
  click(part(a, "reset"));
  EXPECT_EQ(text(part(a, "value")), "0");
}

TEST_F(BehaviorsTest, WithoutItsNameOrAPartItIsDetached) {
  registerCounter();
  const flecs::entity counter = makeCounter();
  const flecs::entity a = instantiate(root, counter);
  const flecs::entity b = instantiate(root, counter);
  frame();
  click(part(a, "add"));

  b.remove<Behaviors>();  // this instance only
  frame();
  click(part(b, "add"));
  EXPECT_EQ(text(part(b, "value")), "0");
  click(part(a, "add"));
  EXPECT_EQ(text(part(a, "value")), "2");

  part(counter, "add").destruct();
  templateChanged(counter);
  frame();
  EXPECT_TRUE(a.has<BehaviorErrors>());
  EXPECT_FALSE(b.has<BehaviorErrors>());
  EXPECT_THAT(part(a, "value").get<Bindings>().list, IsEmpty());

  writeField<Behaviors>(counter, "names", "[]");
  frame();
  EXPECT_FALSE(a.has<BehaviorErrors>()) << "nothing asked for, nothing missing";
}

TEST_F(BehaviorsTest, WhatItMadeGoesWithIt) {
  const State<std::vector<int>> items{{1, 2, 3}};
  behavior<NoParts>(world, "list", [&](flecs::entity e, const NoParts&) {
    spawn(e, TextVisual{.text = "header"});
    bindEach(e, items, [](int i) { return i; },
             [](flecs::entity list, const State<int>&) { return spawn(list, TextVisual{.text = "row"}); });
  });
  const flecs::entity e = spawn(root, LayoutContainer{});
  spawn(e, TextVisual{.text = "own"});
  const auto count = [&] {
    int children = 0;
    e.children([&](flecs::entity) { ++children; });
    return children;
  };
  e.set<Behaviors>({{"list"}});  // on an entity of no template
  frame();
  EXPECT_EQ(count(), 5);
  e.set<Behaviors>({});
  frame();
  EXPECT_EQ(count(), 1);
  items.set({1, 2, 3, 4});
  frame();
  EXPECT_EQ(count(), 1);
}

TEST_F(BehaviorsTest, TheRowsOfALongListGoWithTheBehaviorThatBoundThem) {
  const State<std::vector<int>> items{{1, 2, 3}};
  behavior<NoParts>(world, "long list", [&](flecs::entity e, const NoParts&) {
    bindList(e, items, [](int i) { return i; }, [](flecs::entity list, const State<int>&) { return spawn(list, TextVisual{.text = "row"}); });
  });
  const flecs::entity e = spawn(root, LayoutContainer{});
  const auto rows = [&] {
    int found = 0;
    e.children([&](flecs::entity child) { found += child.has<ListRow>() ? 1 : 0; });
    return found;
  };
  e.set<Behaviors>({{"long list"}});
  frame();
  EXPECT_EQ(rows(), 3);
  e.set<Behaviors>({});
  frame();
  items.set({1, 2, 3, 4});
  frame();
  EXPECT_EQ(rows(), 0);
  e.set<Behaviors>({{"long list"}});
  frame();
  EXPECT_EQ(rows(), 4);
}

TEST_F(BehaviorsTest, InnerInstancesComeFirstAndPartsReachIntoThem) {
  std::vector<std::string> order;
  struct Bar {
    PartRef value{"counter.value"};
  };
  behavior<NoParts>(world, "inner", [&](flecs::entity, const NoParts&) { order.emplace_back("inner"); });
  behavior<Bar>(world, "outer", [&](flecs::entity bar, const Bar& parts) {
    order.push_back("outer " + text(parts.value));
    EXPECT_EQ(parts.value.entity, part(bar, "counter.value"));
  });
  const flecs::entity inner = makeTemplate(world, "Inner", Behaviors{{"inner"}});
  spawn(inner, TextVisual{.text = "v"}, Part{"value"});
  const flecs::entity outer = makeTemplate(world, "Outer", Behaviors{{"outer"}});
  instantiate(outer, inner, Part{"counter"});
  EXPECT_THAT(order, IsEmpty());
  instantiate(root, outer);
  EXPECT_THAT(order, ElementsAre("inner", "outer v"));

  // The same through UiSystem::update (made in a handler).
  const flecs::entity more = makeButton(root, "More");
  more.observe([&](Click&) { instantiate(root, outer); });
  frame();
  order.clear();
  click(more);
  EXPECT_THAT(order, ElementsAre("inner", "outer v"));
}

TEST_F(BehaviorsTest, AnEntityAroundAnInstanceIsCheckedAgainWhenTheInstanceGetsOtherParts) {
  struct SaverParts {
    PartRef label{"save.label"};
  };
  behavior<SaverParts>(world, "saver", [this](flecs::entity, const SaverParts& parts) {
    ++runs;
    parts.label->ensure<TextVisual>().text = "Save";
  });
  const flecs::entity button = makeTemplate(world, "SaveButton", LayoutContainer{});
  const flecs::entity icon = spawn(button, BoxVisual{}, Part{"icon"});
  const flecs::entity form = spawn(root, LayoutContainer{}, Behaviors{{"saver"}});  // no instance itself
  const flecs::entity save = instantiate(form, button, Part{"save"});
  ::testing::internal::CaptureStderr();
  frame();
  EXPECT_THAT(::testing::internal::GetCapturedStderr(), HasSubstr("save.label"));
  EXPECT_EQ(runs, 0);

  // Renamed, added, named otherwise and taken away again: each reaches the behavior.
  icon.set<Part>({"label"});
  icon.set<TextVisual>({.text = "icon"});
  templateChanged(button);
  frame();
  EXPECT_EQ(runs, 1);
  EXPECT_EQ(text(part(save, "label")), "Save");
  icon.set<Part>({"icon"});
  const flecs::entity label = spawn(button, TextVisual{}, Part{"label"});
  templateChanged(button);
  frame();
  EXPECT_EQ(runs, 2);
  EXPECT_EQ(text(part(save, "label")), "Save");
  label.ensure<TextVisual>().size = 20;  // a value alone changes no parts
  templateChanged(button);
  frame();
  EXPECT_EQ(runs, 2);
  label.destruct();
  templateChanged(button);
  ::testing::internal::CaptureStderr();
  frame();
  (void)::testing::internal::GetCapturedStderr();
  EXPECT_TRUE(form.has<BehaviorErrors>());
}

TEST_F(BehaviorsTest, ACopyOfAnInstanceRunsItsOwn) {
  registerCounter();
  const flecs::entity a = instantiate(root, makeCounter());
  frame();
  click(part(a, "add"));
  const flecs::entity copy = cloneSubtree(a, root);
  frame();
  frame();
  EXPECT_EQ(runs, 2);
  click(part(copy, "add"));
  click(part(copy, "add"));
  EXPECT_EQ(text(part(copy, "value")), "2");
  EXPECT_EQ(text(part(a, "value")), "1");
}

TEST_F(BehaviorsTest, NamesAreUniqueAndContractsCanBeRead) {
  registerCounter();
  ::testing::internal::CaptureStderr();
  EXPECT_FALSE(behavior<NoParts>(world, "counter", [](flecs::entity, const NoParts&) {}));
  EXPECT_FALSE(behavior<NoParts>(world, "", [](flecs::entity, const NoParts&) {}));
  EXPECT_THAT(::testing::internal::GetCapturedStderr(), HasSubstr("taken"));
  EXPECT_THAT(behaviorNames(world), ElementsAre("counter"));
  const std::vector<BehaviorPart> parts = behaviorParts(world, "counter");
  ASSERT_EQ(parts.size(), 3U);
  EXPECT_EQ(parts[0].name, "add");
  EXPECT_FALSE(parts[0].optional);
  EXPECT_EQ(parts[2].name, "reset");
  EXPECT_TRUE(parts[2].optional);
  EXPECT_THAT(behaviorParts(world, "other"), IsEmpty());
}

TEST_F(BehaviorsTest, TemplateFilesNameThemBothWays) {
  registerCounter();
  constexpr const char* kText = R"(// PLUM template 1
node("Counter", Behaviors{.names = {"counter"}},
  node("add", Interactive{}),
  node("value", TextVisual{}))
)";
  const auto read = readTemplate(world, kText);
  ASSERT_TRUE(read) << read.error().message;
  EXPECT_THAT(read->get<Behaviors>().names, ElementsAre("counter"));
  const TemplateText written = writeTemplate(*read);
  EXPECT_THAT(written.lost, IsEmpty());
  EXPECT_THAT(written.text, HasSubstr("Behaviors{.names = {\"counter\"}}"));
  const flecs::entity a = instantiate(root, *read);
  EXPECT_EQ(runs, 1);
  // The file changes: the parts are other entities or gone.
  ASSERT_TRUE(updateTemplate(*read, "// PLUM template 1\nnode(\"Counter\", Behaviors{.names = {\"counter\"}})"));
  frame();
  EXPECT_EQ(a.get<BehaviorErrors>().messages.size(), 2U);
  ASSERT_TRUE(updateTemplate(*read, kText));
  frame();
  EXPECT_EQ(runs, 2);
  EXPECT_FALSE(a.has<BehaviorErrors>());

  using namespace plum::template_file;
  flecs::world other;
  UiSystem otherUi{other};
  const auto compiled = defineTemplate(other, node("Counter", Behaviors{.names = {"counter"}}));
  ASSERT_TRUE(compiled);
  EXPECT_THAT(compiled->get<Behaviors>().names, ElementsAre("counter"));
}

TEST_F(BehaviorsTest, AnAliasNamesThePartThatIsMeant) {
  registerCounter();
  const flecs::entity counter = makeCounter();
  part(counter, "value").set<Part>({"total"});
  const flecs::entity a = instantiate(root, counter);
  EXPECT_EQ(runs, 0);
  EXPECT_TRUE(a.has<BehaviorErrors>());

  ASSERT_TRUE(writeField<Behaviors>(counter, "aliases", R"([{"name": "value", "part": "total"}])"));
  EXPECT_EQ(behaviorPart(counter, "value"), part(counter, "total")) << "on the template too";
  EXPECT_THAT(behaviorProblems(counter), IsEmpty());
  frame();
  EXPECT_EQ(runs, 1) << "the instances made before";
  EXPECT_FALSE(a.has<BehaviorErrors>());
  click(part(a, "add"));
  EXPECT_EQ(text(part(a, "total")), "1");
  EXPECT_FALSE(part(a, "value").is_valid()) << "an alias is the behaviors' only";
  frame();
  EXPECT_EQ(runs, 1) << "nothing changed";

  ASSERT_TRUE(writeField<Behaviors>(counter, "aliases", "[]"));
  frame();
  EXPECT_TRUE(a.has<BehaviorErrors>());
  EXPECT_THAT(part(a, "total").get<Bindings>().list, IsEmpty()) << "detached";
}

TEST_F(BehaviorsTest, AnAliasWinsOverThePartOfThatNameAlsoWhenItNamesNone) {
  registerCounter();
  const flecs::entity counter = makeCounter();
  spawn(counter, TextVisual{.text = "-"}, Part{"total"});
  counter.set<Behaviors>({.names = {"counter"}, .aliases = {{.name = "value", .part = ""}, {.name = "value", .part = "total"}}});
  const flecs::entity a = instantiate(root, counter);
  frame();
  EXPECT_EQ(text(part(a, "total")), "0") << "the first alias says nothing";
  EXPECT_EQ(text(part(a, "value")), "-");

  a.set<Behaviors>({.names = {"counter"}, .aliases = {{.name = "value", .part = "gone"}, {.name = "reset", .part = "gone"}}});
  frame();
  EXPECT_FALSE(behaviorPart(a, "value").is_valid());
  ASSERT_TRUE(a.has<BehaviorErrors>());
  EXPECT_THAT(a.get<BehaviorErrors>().messages,
              ElementsAre("behavior \"counter\" needs the part \"value\", which is missing (its alias \"gone\" names no part)"));
}

TEST_F(BehaviorsTest, AliasesReachIntoNestedInstancesAndCanStandForThem) {
  struct Form {
    PartRef save{"save.label"};
    PartRef title{"title"};
  };
  std::vector<std::string> seen;
  behavior<Form>(world, "form", [&](flecs::entity, const Form& parts) { seen = {text(parts.save), text(parts.title)}; });
  const flecs::entity button = makeTemplate(world, "Button");
  spawn(button, TextVisual{.text = "Go"}, Part{"text"});
  const flecs::entity form = makeTemplate(
      world, "Form", Behaviors{.names = {"form"}, .aliases = {{.name = "save.label", .part = "ok.text"}, {.name = "title", .part = "ok.text"}}});
  instantiate(form, button, Part{"ok"});
  instantiate(root, form);
  EXPECT_THAT(seen, ElementsAre("Go", "Go"));
}

TEST_F(BehaviorsTest, AVariantIsFittedWithAliasesAndFollowsTheNamesOfItsBase) {
  registerCounter();
  int looks = 0;
  behavior<NoParts>(world, "look", [&](flecs::entity, const NoParts&) { ++looks; });
  const flecs::entity counter = makeCounter();
  constexpr const char* kText = R"(// PLUM template 1
variant("Total", "Counter",
  without("value"),
  with<&Behaviors::aliases>("", {{.name = "value", .part = "total"}}),
  node("total", TextVisual{}))
)";
  const auto read = readTemplate(world, kText);
  ASSERT_TRUE(read) << read.error().message;
  EXPECT_THAT(read->get<Behaviors>().aliases, ElementsAre(PartAlias{.name = "value", .part = "total"}));
  EXPECT_THAT(behaviorProblems(*read), IsEmpty());
  const TemplateText written = writeTemplate(*read);
  EXPECT_THAT(written.lost, IsEmpty());
  EXPECT_THAT(written.text, HasSubstr("with<&Behaviors::aliases>(\"\", {{.name = \"value\", .part = \"total\"}})"));
  const flecs::entity a = instantiate(root, *read);
  frame();
  click(part(a, "add"));
  EXPECT_EQ(text(part(a, "total")), "1");

  ASSERT_TRUE(writeField<Behaviors>(counter, "names", R"(["counter", "look"])"));
  frame();
  frame();
  EXPECT_EQ(looks, 1) << "the base's names, with the variant's aliases";
  EXPECT_THAT(a.get<Behaviors>().aliases, ElementsAre(PartAlias{.name = "value", .part = "total"}));
  EXPECT_FALSE(a.has<BehaviorErrors>());

  using namespace plum::template_file;
  const auto compiled = defineTemplate(world, variant("Compiled", "Counter", without("value"),
                                                      with<&Behaviors::aliases>("", {{.name = "value", .part = "total"}}),
                                                      node("total", TextVisual{})));
  ASSERT_TRUE(compiled);
  EXPECT_THAT(behaviorProblems(*compiled), IsEmpty());
}

TEST_F(BehaviorsTest, ABehaviorMayDeleteItsInstanceLater) {
  behavior<NoParts>(world, "once", [](flecs::entity e, const NoParts&) {
    e.observe<Click>([e](Click&) { afterEvents(e.world(), [e] { e.destruct(); }); });
  });
  const flecs::entity templ = makeTemplate(world, "Once", BoxVisual{.size = {20, 20}}, Interactive{}, LayoutItem{SizeRule::fixed(20), SizeRule::fixed(20)}, Behaviors{{"once"}});
  const flecs::entity a = instantiate(root, templ);
  frame();
  click(a);
  EXPECT_FALSE(a.is_alive());
  frame();
}

// What a handler does later through its own `self` is done then, not queued by flecs.
TEST_F(BehaviorsTest, AfterEventsAppliesChangesThroughAHandlersOwnEntity) {
  const flecs::entity a = spawn(root, BoxVisual{.size = {20, 20}}, Interactive{}, LayoutItem{SizeRule::fixed(20), SizeRule::fixed(20)});
  const flecs::entity b = spawn(root, LayoutItem{SizeRule::fixed(20), SizeRule::fixed(20)});
  bool goneForTheNext = false;
  a.observe<Click>([&](flecs::entity self, Click&) {
    afterEvents(self.world(), [self, b] {
      b.child_of(self);
      self.destruct();
    });
    afterEvents(self.world(), [&, a] { goneForTheNext = !a.is_alive(); });
  });
  frame();
  click(a);
  EXPECT_TRUE(goneForTheNext);
  EXPECT_FALSE(a.is_alive());
  EXPECT_FALSE(b.is_alive());  // moved into it first
}

TEST_F(BehaviorsTest, SwitchedOffTheyNeitherRunNorComplain) {
  registerCounter();
  const flecs::entity counter = makeTemplate(world, "Counter", Behaviors{{"counter", "nobody"}});
  const flecs::entity off = spawn(root, BehaviorsOff{});
  const flecs::entity a = instantiate(off, counter);
  frame();
  EXPECT_EQ(runs, 0);
  EXPECT_FALSE(a.has<BehaviorErrors>());
}

// The project template's file (template/): compiled in there; read here, as its live reload does.
TEST_F(BehaviorsTest, TheProjectTemplatesCounterFitsItsBehavior) {
  struct Parts {  // as in template/main.cpp
    PartRef label{"label"};
    PartRef button{"button"};
  };
  behavior<Parts>(world, "counter", [this](flecs::entity, const Parts&) { ++runs; });
  std::ifstream file{plum::testing_support::starterProject() / "templates/counter.plum"};
  std::stringstream text;
  text << file.rdbuf();
  const auto counter = readTemplate(world, text.str());
  ASSERT_TRUE(counter) << counter.error().line << ": " << counter.error().message;
  EXPECT_THAT(behaviorProblems(*counter), IsEmpty());
  const flecs::entity made = instantiate(root, *counter);
  EXPECT_EQ(runs, 1);
  int clicks = 0;
  part(made, "button").observe([&](Click&) { ++clicks; });
  frame();
  click(part(made, "button"));
  EXPECT_EQ(clicks, 1);
}

}  // namespace
