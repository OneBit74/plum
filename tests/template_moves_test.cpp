// SPDX-License-Identifier: MPL-2.0
// What an instance or a variant has from its template and puts elsewhere: its place wins over
// the template's, template files keep it (move(), moveBefore()), and it can be put back or
// given to the template.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "plum/core/message.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/template_file.hpp"
#include "plum/ecs/templates.hpp"

namespace {

using namespace plum;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;

std::vector<flecs::entity> childrenOf(flecs::entity entity) {
  std::vector<flecs::entity> found;
  entity.children([&](flecs::entity child) { found.push_back(child); });
  return found;
}

// "a(b c) d": the names of what is below an entity.
std::string tree(flecs::entity entity) {
  std::string text;
  for (const flecs::entity child : childrenOf(entity)) {
    const Part* named = child.try_get<Part>();
    const std::string inside = tree(child);
    text += (text.empty() ? "" : " ") + (named != nullptr ? named->name : "?") + (inside.empty() ? "" : "(" + inside + ")");
  }
  return text;
}

class TemplateMovesTest : public ::testing::Test {
 protected:
  flecs::entity read(const std::string& text) { return read(world, text); }
  static flecs::entity read(flecs::world& in, const std::string& text) {
    const auto made = readTemplate(in, text);
    EXPECT_TRUE(made) << "line " << made.error().line << ": " << made.error().message << "\n"
                      << text;
    return made ? *made : flecs::entity{};
  }
  std::string errorOf(const std::string& text) {
    const auto made = readTemplate(world, text);
    return made ? "" : made.error().message;
  }
  void update(flecs::entity templ, const std::string& text) {
    const auto made = updateTemplate(templ, text);
    ASSERT_TRUE(made) << "line " << made.error().line << ": " << made.error().message << "\n"
                      << text;
    syncTemplates(world);
  }
  // Moves `name` into `parent` of the template or instance ("": the root), before `next`.
  static void put(flecs::entity in, const char* name, const char* parent, const char* next = "") {
    const flecs::entity moved = part(in, name);
    const flecs::entity into = *parent != '\0' ? part(in, parent) : in;
    ASSERT_TRUE(moved.is_valid() && into.is_valid()) << name << ", " << parent;
    into.add(flecs::OrderedChildren);
    moved.child_of(into);
    std::vector<flecs::entity_t> order;
    for (const flecs::entity child : childrenOf(into)) {
      if (child == moved) {
        continue;
      }
      if (*next != '\0' && child == part(in, next)) {
        order.push_back(moved.id());
      }
      order.push_back(child.id());
    }
    if (!std::ranges::contains(order, moved.id())) {
      order.push_back(moved.id());
    }
    ecs_set_child_order(in.world(), into, order.data(), static_cast<std::int32_t>(order.size()));
    templateChanged(in);
  }
  void sync() { syncTemplates(world); }

  static std::vector<std::string> moved(flecs::entity instance) {
    std::vector<std::string> found;
    for (const TemplateChange& change : changesOf(instance)) {
      if (change.kind == TemplateChange::Kind::EntityMoved) {
        found.push_back(change.entity.get<Part>().name);
      }
    }
    return found;
  }
  static bool apply(flecs::entity instance, const char* name) {
    for (const TemplateChange& change : changesOf(instance)) {
      if (change.kind == TemplateChange::Kind::EntityMoved && change.entity == part(instance, name)) {
        return applyChange(change);
      }
    }
    return false;
  }
  static std::string problem(flecs::entity instance, const char* name) {
    for (const TemplateChange& change : changesOf(instance)) {
      if (change.kind == TemplateChange::Kind::EntityMoved && change.entity == part(instance, name)) {
        return applyProblem(change);
      }
    }
    return "not moved";
  }

  // What the files of the templates make in a world of their own: the last one.
  static std::string readAgain(const std::vector<flecs::entity>& templates) {
    flecs::world other;
    flecs::entity last;
    for (const flecs::entity templ : templates) {
      const TemplateText text = writeTemplate(templ);
      EXPECT_THAT(text.lost, IsEmpty()) << text.text;
      last = read(other, text.text);
      if (last.is_valid()) {
        EXPECT_EQ(writeTemplate(last).text, text.text);
      }
    }
    return last.is_valid() ? tree(last) : "";
  }

  static constexpr const char* kCard = R"(node("Card", LayoutContainer{},
    node("title", TextVisual{.text = "Title"}),
    node("box", LayoutContainer{}, node("icon", BoxVisual{}), node("label", TextVisual{.text = "Label"})),
    node("note", TextVisual{.text = "Note"})))";

  flecs::world world;
};

// --- The words in files ---------------------------------------------------------------------

TEST_F(TemplateMovesTest, AFilePutsPartsElsewhere) {
  read(kCard);
  const flecs::entity variant = read(R"(variant("Red", "Card",
    move("title", "box"),
    moveBefore("icon", "note"),
    node("extra"),
    move("note", "")))");
  EXPECT_EQ(tree(variant), "box(label title) icon extra note");
  EXPECT_THAT(moved(variant), ElementsAre("title", "icon", "note"));

  using namespace plum::template_file;
  const auto compiled = defineTemplate(
      world, plum::template_file::variant("Compiled", "Card", move("title", "box"), moveBefore("icon", "note"),
                                          node("extra"), move("note", "")));
  ASSERT_TRUE(compiled);
  EXPECT_EQ(tree(*compiled), "box(label title) icon extra note");
}

TEST_F(TemplateMovesTest, WhatWasMovedIsWrittenAndReadAgain) {
  const flecs::entity card = read(kCard);
  const flecs::entity variant = makeVariant(world, "Red", card);
  EXPECT_THAT(writeTemplate(variant).text, Not(HasSubstr("move")));

  put(variant, "title", "box", "label");
  EXPECT_THAT(moved(variant), ElementsAre("title"));
  EXPECT_THAT(writeTemplate(variant).text, HasSubstr(R"(moveBefore("title", "label"))"));
  EXPECT_EQ(readAgain({card, variant}), "box(icon title label) note");

  put(variant, "title", "box");
  EXPECT_THAT(writeTemplate(variant).text, HasSubstr(R"(move("title", "box"))"));
  EXPECT_EQ(readAgain({card, variant}), "box(icon label title) note");

  put(variant, "title", "", "note");  // among its siblings only
  EXPECT_THAT(moved(variant), testing::SizeIs(1)) << "one of the two, not both";
  EXPECT_EQ(readAgain({card, variant}), "box(icon label) title note");

  put(variant, "title", "", "box");  // as in the base
  EXPECT_THAT(moved(variant), IsEmpty());
  EXPECT_THAT(writeTemplate(variant).text, Not(HasSubstr("move")));
}

TEST_F(TemplateMovesTest, AMovedPartKeepsItsOtherChanges) {
  const flecs::entity card = read(kCard);
  const flecs::entity variant = makeVariant(world, "Red", card);
  spawn(part(variant, "box"), Part{"added"});
  part(variant, "icon").destruct();
  part(variant, "label").ensure<TextVisual>().text = "Mine";
  put(variant, "title", "added");  // into something of the variant's own
  put(variant, "box", "", "");
  EXPECT_EQ(tree(variant), "note box(label added(title))");
  EXPECT_EQ(readAgain({card, variant}), "note box(label added(title))");
  flecs::world other;
  read(other, writeTemplate(card).text);
  EXPECT_EQ(part(read(other, writeTemplate(variant).text), "label").get<TextVisual>().text, "Mine");
}

TEST_F(TemplateMovesTest, APartIsTakenOutOfOneThatIsRemoved) {
  const flecs::entity card = read(kCard);
  const flecs::entity variant = makeVariant(world, "Red", card);
  put(variant, "label", "");
  part(variant, "box").destruct();
  templateChanged(variant);
  const std::string text = writeTemplate(variant).text;
  EXPECT_LT(text.find("move("), text.find("without(\"box\")")) << text;
  EXPECT_EQ(readAgain({card, variant}), "title note label");
}

TEST_F(TemplateMovesTest, PartsThatChangePlacesWithTheirParentAreWritten) {
  const flecs::entity card = read(R"(node("Card", node("a", node("b", node("c")))))");
  const flecs::entity variant = makeVariant(world, "Red", card);
  put(variant, "c", "");
  put(variant, "b", "c");
  put(variant, "a", "b");
  EXPECT_EQ(tree(variant), "c(b(a))");
  EXPECT_EQ(readAgain({card, variant}), "c(b(a))");
}

TEST_F(TemplateMovesTest, PartsMoveInsideOfNestedInstances) {
  const flecs::entity card = read(kCard);
  const flecs::entity panel = read(R"(node("Panel", use("Card", "one"), use("Card", "two")))");
  put(panel, "one.title", "one.box");
  EXPECT_THAT(writeTemplate(panel).text, HasSubstr(R"(use("Card", "one", move("title", "box")))"));
  EXPECT_EQ(readAgain({card, panel}), "one(box(icon label title) note) two(title box(icon label) note)");

  // A variant of that has it from there, and moves more.
  const flecs::entity variant = makeVariant(world, "Wide", panel);
  EXPECT_THAT(moved(variant), IsEmpty());
  put(variant, "two.note", "two.box", "two.icon");
  put(variant, "two", "", "one");
  EXPECT_EQ(readAgain({card, panel, variant}), "two(title box(note icon label)) one(box(icon label title) note)");

  // Not out of the instance where it is one; a variant can: there it is a part like others.
  EXPECT_THAT(errorOf(R"(node("Out", use("Card", "one"), use("Card", "two"), move("one.title", "two")))"), HasSubstr("cannot leave it"));
  const flecs::entity out = read(R"(variant("Out", "Panel", move("one.title", "two")))");
  EXPECT_EQ(tree(out), "one(box(icon label) note) two(title box(icon label) note title)");
}

// A variant that renames a part writes the new name last: what else it says goes by the old.
TEST_F(TemplateMovesTest, ARenamedPartIsWritten) {
  const flecs::entity card = read(kCard);
  const flecs::entity variant = makeVariant(world, "Red", card);
  part(variant, "title").set<Part>({"heading"}).ensure<TextVisual>().text = "Mine";
  part(variant, "box").set<Part>({"group"});
  spawn(part(variant, "group"), Part{"added"});
  templateChanged(variant);
  EXPECT_THAT(writeTemplate(variant).text, HasSubstr(R"(with<&Part::name>("title", "heading"))"));
  EXPECT_EQ(readAgain({card, variant}), "heading group(icon label added) note");
  put(variant, "heading", "group", "added");
  EXPECT_EQ(readAgain({card, variant}), "group(icon label heading added) note");
  part(variant, "note").remove<Part>();
  templateChanged(variant);
  EXPECT_EQ(readAgain({card, variant}), "group(icon label heading added) ?");
}

TEST_F(TemplateMovesTest, NamesThatTakeEachOthersPlaceAreWrittenInAnOrderThatWorks) {
  const flecs::entity card = read(R"(node("Card", node("a", node("x")), node("b"), node("c")))");
  const flecs::entity variant = makeVariant(world, "Red", card);
  const std::vector<flecs::entity> parts = childrenOf(variant);
  parts[0].set<Part>({"b"});
  parts[1].set<Part>({"c"});
  parts[2].set<Part>({"d"});
  templateChanged(variant);
  EXPECT_EQ(readAgain({card, variant}), "b(x) c d");
  parts[2].set<Part>({"b"});  // in a circle: said, not written wrong
  parts[0].set<Part>({"a"});
  templateChanged(variant);
  EXPECT_THAT(writeTemplate(variant).lost, ElementsAre(HasSubstr("(another part has the same name)")));
}

TEST_F(TemplateMovesTest, AnUnnamedPlaceGetsANameInTheFile) {
  const flecs::entity card = read(kCard);
  const flecs::entity variant = makeVariant(world, "Red", card);
  const flecs::entity group = spawn(variant, LayoutContainer{});
  part(variant, "title").child_of(group);
  templateChanged(variant);
  EXPECT_EQ(readAgain({card, variant}), "box(icon label) note group(title)");
}

TEST_F(TemplateMovesTest, ALinkFindsAMovedPart) {
  const flecs::entity card = read(kCard);
  const flecs::entity variant = makeVariant(world, "Red", card);
  spawn(variant, Part{"grip"}, Draggable{.target = part(variant, "title")});
  part(variant, "title").set<Part>({"heading"});
  put(variant, "heading", "box");
  flecs::world other;
  read(other, writeTemplate(card).text);
  const flecs::entity again = read(other, writeTemplate(variant).text);
  EXPECT_EQ(part(again, "grip").get<Draggable>().target, part(again, "heading"));
}

// --- When the template changes ----------------------------------------------------------------

TEST_F(TemplateMovesTest, TheVariantsPlaceWinsAndOtherMovesAreFollowed) {
  const flecs::entity card = read(kCard);
  const flecs::entity variant = read(R"(variant("Red", "Card", move("title", "box")))");
  const flecs::entity instance = instantiate(world.entity(), variant);
  EXPECT_EQ(tree(instance), "box(icon label title) note");

  put(card, "title", "", "");  // elsewhere in the base too
  put(card, "icon", "", "note");
  sync();
  EXPECT_EQ(tree(card), "box(label) icon note title");
  EXPECT_EQ(tree(variant), "box(label title) icon note");
  EXPECT_EQ(tree(instance), tree(variant));

  // The base comes to where the variant has it: still the variant's.
  put(card, "title", "box");
  sync();
  EXPECT_EQ(tree(variant), "box(label title) icon note");
  put(card, "title", "");
  sync();
  EXPECT_EQ(tree(variant), "box(label title) icon note");
  EXPECT_EQ(readAgain({card, variant}), tree(variant));

  // Put back, it follows again.
  EXPECT_TRUE(restorePlace(part(variant, "title")));
  EXPECT_THAT(changesOf(variant), IsEmpty());
  EXPECT_EQ(tree(variant), tree(card));
  put(card, "title", "", "box");
  sync();
  EXPECT_EQ(tree(variant), tree(card));
  EXPECT_EQ(tree(instance), tree(card));
}

TEST_F(TemplateMovesTest, AnOrderOfItsOwnStaysWhenTheBaseIsReordered) {
  const flecs::entity card = read(R"(node("Card", node("a"), node("b"), node("c"), node("d")))");
  const flecs::entity variant = makeVariant(world, "Red", card);
  put(variant, "d", "", "a");
  EXPECT_THAT(moved(variant), ElementsAre("d"));
  put(card, "b", "", "a");
  sync();
  EXPECT_EQ(tree(variant), "b d a c") << "it stands before a";
  EXPECT_THAT(moved(variant), ElementsAre("d"));
  EXPECT_EQ(readAgain({card, variant}), "b d a c");
}

TEST_F(TemplateMovesTest, AMovedPartGoesWithTheBases) {
  const flecs::entity card = read(kCard);
  const flecs::entity variant = makeVariant(world, "Red", card);
  put(variant, "title", "box");
  part(card, "title").destruct();
  templateChanged(card);
  sync();
  EXPECT_EQ(tree(variant), "box(icon label) note");
  EXPECT_THAT(changesOf(variant), IsEmpty());
}

TEST_F(TemplateMovesTest, WhenItsNewParentGoesAPartReturnsToTheBasesPlace) {
  const flecs::entity card = read(kCard);
  const flecs::entity variant = makeVariant(world, "Red", card);
  const std::string file = [&] {
    put(variant, "title", "box");
    return writeTemplate(variant).text;
  }();
  part(card, "box").destruct();
  templateChanged(card);
  sync();
  EXPECT_EQ(tree(variant), "title note");
  EXPECT_THAT(changesOf(variant), IsEmpty());
  // The file as it was names what is gone.
  variant.destruct();
  EXPECT_THAT(errorOf(file), HasSubstr("no part 'box'"));
}

TEST_F(TemplateMovesTest, ARenamedParentKeepsWhatWasMovedIntoIt) {
  const flecs::entity card = read(kCard);
  const flecs::entity variant = makeVariant(world, "Red", card);
  put(variant, "title", "box");
  part(card, "box").set<Part>({"group"});
  templateChanged(card);
  sync();
  EXPECT_EQ(tree(variant), "group(icon label title) note");
  EXPECT_THAT(writeTemplate(variant).text, HasSubstr(R"(move("title", "group"))"));
  EXPECT_EQ(readAgain({card, variant}), tree(variant));
}

TEST_F(TemplateMovesTest, AMoveOfTheBaseThatWouldMakeACycleIsNotFollowed) {
  const flecs::entity card = read(R"(node("Card", node("a"), node("b")))");
  const flecs::entity variant = makeVariant(world, "Red", card);
  const flecs::entity instance = instantiate(world.entity(), variant);
  put(variant, "a", "b");
  sync();
  const std::string file = writeTemplate(variant).text;
  std::vector<std::string> said;
  setMessageHandler([&said](const Message& message) { said.emplace_back(message.text); });
  put(card, "b", "a");
  sync();
  setMessageHandler({});
  EXPECT_THAT(said, ElementsAre(::testing::AllOf(HasSubstr("'b'"), HasSubstr("'a'"), HasSubstr("Red"), HasSubstr("Card"))));
  EXPECT_EQ(tree(card), "a(b)");
  EXPECT_EQ(tree(variant), "b(a)");
  EXPECT_EQ(tree(instance), "b(a)");
  EXPECT_EQ(readAgain({card, variant}), "b(a)");
  // The file as it was, read over the new base.
  instance.destruct();
  variant.destruct();
  EXPECT_THAT(errorOf(file), HasSubstr("cannot go into itself"));
}

TEST_F(TemplateMovesTest, ChainsOfVariantsKeepEachOnesPlaces) {
  const flecs::entity card = read(kCard);
  const flecs::entity red = makeVariant(world, "Red", card);
  const flecs::entity dark = makeVariant(world, "DarkRed", red);
  const flecs::entity instance = instantiate(world.entity(), dark);
  put(red, "title", "box");
  sync();
  EXPECT_EQ(tree(dark), "box(icon label title) note");
  EXPECT_THAT(moved(dark), IsEmpty());
  put(dark, "note", "box", "icon");
  put(red, "title", "box", "icon");
  sync();
  EXPECT_EQ(tree(instance), tree(dark));
  EXPECT_THAT(moved(dark), ElementsAre("note"));
  put(dark, "title", "");
  put(card, "title", "", "note");
  put(card, "note", "", "box");
  sync();
  EXPECT_EQ(tree(red), "note box(title icon label)");
  EXPECT_EQ(part(dark, "title").parent(), dark);
  EXPECT_EQ(part(dark, "note").parent(), part(dark, "box"));
  EXPECT_EQ(tree(instance), tree(dark));
  EXPECT_EQ(readAgain({card, red, dark}), tree(dark));
}

TEST_F(TemplateMovesTest, AnInstanceKeepsWhatTheApplicationMoved) {
  const flecs::entity card = read(kCard);
  const flecs::entity instance = instantiate(world.entity(), card);
  put(instance, "title", "box");
  put(card, "title", "");
  put(card, "label", "");
  sync();
  EXPECT_EQ(part(instance, "title").parent(), part(instance, "box"));
  EXPECT_EQ(part(instance, "label").parent(), instance);
  // Made a variant, it has the change.
  const flecs::entity variant = makeVariantFrom(instance, "Red");
  ASSERT_TRUE(variant.is_valid());
  EXPECT_EQ(tree(variant), tree(instance));
  EXPECT_THAT(moved(variant), ElementsAre("title"));
  EXPECT_EQ(readAgain({card, variant}), tree(variant));
}

TEST_F(TemplateMovesTest, WhatWasMovedIntoAnAdditionBecomesPartOfAVariantToo) {
  const flecs::entity card = read(kCard);
  const flecs::entity instance = instantiate(world.entity(), card);
  spawn(instance, Part{"extra"});
  put(instance, "title", "extra");
  const flecs::entity variant = makeVariantFrom(instance, "Red");
  ASSERT_TRUE(variant.is_valid());
  EXPECT_EQ(part(variant, "title").get<InstanceOf>().node, part(card, "title").id());
  EXPECT_EQ(readAgain({card, variant}), "box(icon label) note extra(title)");
}

// --- Files that change while the program runs --------------------------------------------------

TEST_F(TemplateMovesTest, AnUpdatedFileMovesTheRunningParts) {
  const flecs::entity card = read(kCard);
  const flecs::entity variant = read(R"(variant("Red", "Card"))");
  const flecs::entity instance = instantiate(world.entity(), variant);
  const flecs::entity title = part(instance, "title");
  const flecs::entity titleInVariant = part(variant, "title");
  update(variant, R"(variant("Red", "Card", move("title", "box")))");
  EXPECT_EQ(tree(variant), "box(icon label title) note");
  EXPECT_EQ(tree(instance), tree(variant));
  EXPECT_EQ(part(instance, "title"), title);
  EXPECT_EQ(part(variant, "title"), titleInVariant);
  update(variant, R"(variant("Red", "Card", moveBefore("title", "note")))");
  EXPECT_EQ(tree(instance), "box(icon label) title note");
  // The base's file changes: the variant's place stays, until its file has the move no more.
  update(card, R"(node("Card", node("box", node("icon"), node("label")), node("note"), node("title")))");
  EXPECT_EQ(tree(variant), "box(icon label) title note");
  update(variant, R"(variant("Red", "Card"))");
  EXPECT_EQ(tree(variant), tree(card));
  EXPECT_EQ(tree(instance), tree(card));
  EXPECT_EQ(part(instance, "title"), title);
  EXPECT_THAT(changesOf(variant), IsEmpty());
}

// --- Apply and restore --------------------------------------------------------------------------

TEST_F(TemplateMovesTest, AMoveIsAppliedToTheTemplate) {
  const flecs::entity card = read(kCard);
  const flecs::entity one = instantiate(world.entity(), card);
  const flecs::entity two = instantiate(world.entity(), card);
  put(one, "title", "box", "label");
  EXPECT_TRUE(apply(one, "title"));
  sync();
  EXPECT_EQ(tree(card), "box(icon title label) note");
  EXPECT_EQ(tree(two), tree(card));
  EXPECT_EQ(tree(one), tree(card));
  EXPECT_THAT(changesOf(one), IsEmpty());
}

TEST_F(TemplateMovesTest, WhatCannotBeAppliedSaysWhy) {
  const flecs::entity card = read(kCard);
  const flecs::entity one = instantiate(world.entity(), card);
  spawn(one, Part{"extra"});
  put(one, "title", "extra");
  EXPECT_THAT(problem(one, "title"), HasSubstr("which Card does not have"));
  EXPECT_FALSE(apply(one, "title"));
  // All together, what was added comes first.
  EXPECT_THAT(applyChanges(one), IsEmpty());
  sync();
  EXPECT_EQ(tree(card), "box(icon label) note extra(title)");
  EXPECT_THAT(changesOf(one), IsEmpty());

  // What went away held what was moved.
  put(one, "label", "");
  part(one, "box").destruct();
  for (const TemplateChange& change : changesOf(one)) {
    if (change.kind == TemplateChange::Kind::EntityRemoved && change.node == part(card, "box")) {
      EXPECT_THAT(applyProblem(change), HasSubstr("apply that first"));
    }
  }

  // Into itself, there.
  const flecs::entity pair = read(R"(node("Pair", node("a", node("b"))))");
  const flecs::entity turned = instantiate(world.entity(), pair);
  put(turned, "b", "");
  put(turned, "a", "b");
  EXPECT_THAT(problem(turned, "a"), HasSubstr("it would go into itself"));
}

TEST_F(TemplateMovesTest, APlaceIsRestored) {
  const flecs::entity card = read(kCard);
  const flecs::entity one = instantiate(world.entity(), card);
  EXPECT_FALSE(restorePlace(one));
  EXPECT_FALSE(restorePlace(world.entity()));
  put(one, "label", "", "box");
  EXPECT_TRUE(restorePlace(part(one, "label")));
  EXPECT_EQ(tree(one), tree(card));
  put(one, "note", "", "title");
  put(one, "note", "icon");
  EXPECT_TRUE(restorePlace(part(one, "note")));
  EXPECT_EQ(tree(one), tree(card));
  // Not into itself.
  put(one, "label", "");
  put(one, "box", "label");
  EXPECT_FALSE(restorePlace(part(one, "label")));
  EXPECT_TRUE(restorePlace(part(one, "box")));
  EXPECT_TRUE(restorePlace(part(one, "label")));
  EXPECT_EQ(tree(one), tree(card));
}

// --- All of it at random -------------------------------------------------------------------------

class RandomMovesTest : public TemplateMovesTest {
 protected:
  int below(std::size_t count) { return static_cast<int>(random() % count); }
  std::vector<flecs::entity> allIn(flecs::entity entity) const {
    std::vector<flecs::entity> all;
    const auto look = [&all](this const auto& self, flecs::entity e) -> void {
      all.push_back(e);
      for (const flecs::entity child : childrenOf(e)) {
        self(child);
      }
    };
    look(entity);
    return all;
  }
  static bool isInside(flecs::entity entity, flecs::entity of) {
    for (flecs::entity e = entity; e.is_valid() && e.id() != 0; e = e.parent()) {
      if (e == of) {
        return true;
      }
    }
    return false;
  }
  // The templates `entity` comes from, with its entity in each.
  static std::vector<flecs::entity> origins(flecs::entity entity) {
    std::vector<flecs::entity> found;
    const flecs::world world = entity.world();
    const auto node = [&world](flecs::entity e) {
      const InstanceOf* of = e.try_get<InstanceOf>();
      return of != nullptr && world.is_alive(of->node) ? world.entity(of->node) : flecs::entity{};
    };
    for (flecs::entity e = node(entity); e.is_valid(); e = node(e)) {
      found.push_back(e);
    }
    return found;
  }
  // The nested instance whose part `entity` is.
  static flecs::entity nestedAround(flecs::entity entity, flecs::entity templ) {
    const std::vector<flecs::entity> own = origins(entity);
    for (flecs::entity a = entity.parent(); a != templ && a.id() != 0; a = a.parent()) {
      for (const flecs::entity origin : origins(a)) {
        if (origin.has<Template>() && std::ranges::any_of(own, [&](flecs::entity o) { return o != origin && isInside(o, origin); })) {
          return a;
        }
      }
    }
    return templ;
  }
  // Not in another instance of the same template inside of it.
  static bool canHold(flecs::entity parent, flecs::entity nested) {
    const std::vector<flecs::entity> own = origins(nested);
    for (flecs::entity e = parent; e.is_valid() && e.id() != 0 && e != nested; e = e.parent()) {
      const std::vector<flecs::entity> other = origins(e);
      if (!own.empty() && !other.empty() && own.back() == other.back()) {
        return false;
      }
    }
    return isInside(parent, nested);
  }
  // One edit of a template somebody could make.
  void edit(flecs::entity templ, bool renames) {
    const std::vector<flecs::entity> all = allIn(templ);
    const flecs::entity one = all[static_cast<std::size_t>(below(all.size()))];
    const flecs::entity other = all[static_cast<std::size_t>(below(all.size()))];
    switch (below(renames ? 10 : 9)) {
      case 0:
      case 1:
        spawn(one, Part{"n" + std::to_string(++names_)}).add(flecs::OrderedChildren);
        break;
      case 2:
        if (one != templ && all.size() > 4) {
          one.destruct();
        }
        break;
      case 9:
        if (one != templ) {
          one.set<Part>({"n" + std::to_string(++names_)});
        }
        break;
      default: {
        if (one == templ || isInside(other, one) || !canHold(other, nestedAround(one, templ))) {
          break;
        }
        one.child_of(other);
        std::vector<flecs::entity_t> order;
        for (const flecs::entity child : childrenOf(other)) {
          if (child != one) {
            order.push_back(child.id());
          }
        }
        order.insert(order.begin() + below(order.size() + 1), one.id());
        ecs_set_child_order(templ.world(), other, order.data(), static_cast<std::int32_t>(order.size()));
      }
    }
    templateChanged(templ);
  }
  std::mt19937 random{};

 private:
  int names_{0};
};

TEST_F(RandomMovesTest, FilesAndInstancesFollowWhateverIsMoved) {
  constexpr unsigned kSeeds = 40;  // thousands were tried when this was written
  setMessageHandler([](const Message&) {});  // cycles are said
  int files = 0;
  int unclear = 0;
  for (unsigned seed = 0; seed < kSeeds && !HasFailure(); ++seed) {
    SCOPED_TRACE("seed " + std::to_string(seed));
    random.seed(seed);
    flecs::world own;
    // With every second seed the base has two instances of another template.
    const bool nested = seed % 2 == 1;
    const flecs::entity inner = makeTemplate(own, "Inner");
    const flecs::entity base = makeTemplate(own, "Base");
    if (nested) {
      const flecs::entity a = spawn(inner, Part{"i0"}).add(flecs::OrderedChildren);
      spawn(a, Part{"i1"}).add(flecs::OrderedChildren);
      spawn(inner, Part{"i2"}).add(flecs::OrderedChildren);
      instantiate(base, inner, Part{"one"});
      instantiate(base, inner, Part{"two"});
    }
    for (int i = 0; i < 8; ++i) {
      const std::vector<flecs::entity> all = allIn(base);
      spawn(all[static_cast<std::size_t>(below(all.size()))], Part{"b" + std::to_string(i)}).add(flecs::OrderedChildren);
    }
    const flecs::entity red = makeVariant(own, "Red", base);
    const flecs::entity dark = makeVariant(own, "Dark", red);
    const flecs::entity instance = instantiate(own.entity(), dark);
    for (int round = 0; round < 5 && !HasFailure(); ++round) {
      for (const flecs::entity templ : {inner, base, red, dark}) {
        if (templ == inner && !nested) {
          continue;
        }
        for (int i = below(3); i > 0; --i) {
          edit(templ, true);
        }
        syncTemplates(own);
      }
      EXPECT_EQ(tree(instance), tree(dark));
      // With two instances, parts of the same name can come together: files say so.
      const auto ambiguous = [](flecs::entity templ) {
        const std::vector<std::string> lost = writeTemplate(templ).lost;
        return !lost.empty() &&
               std::ranges::all_of(lost, [](const std::string& l) { return l.contains("another part has the same name"); });
      };
      ++files;
      if (nested && std::ranges::any_of(std::vector{base, red, dark}, ambiguous)) {
        ++unclear;
        continue;
      }
      EXPECT_EQ(readAgain({inner, base, red}), tree(red));
      EXPECT_EQ(readAgain({inner, base, red, dark}), tree(dark));

      // Its file, taken again after edits.
      const std::string file = writeTemplate(red).text;
      const std::string wanted = tree(red);
      edit(red, true);
      edit(red, false);
      syncTemplates(own);
      const auto updated = updateTemplate(red, file);
      EXPECT_TRUE(updated) << updated.error().message << "\n"
                           << file;
      syncTemplates(own);
      EXPECT_EQ(tree(red), wanted) << file;
      EXPECT_EQ(writeTemplate(red).text, file);
      EXPECT_EQ(tree(instance), tree(dark));

      // A change given to the base: red stays as it is, and has one less.
      const std::vector<TemplateChange> changes = changesOf(red);
      const auto possible = std::ranges::find_if(changes, [](const TemplateChange& c) { return applyProblem(c).empty(); });
      if (possible != changes.end()) {
        EXPECT_TRUE(applyChange(*possible));
        syncTemplates(own);
        EXPECT_EQ(tree(red), wanted) << static_cast<int>(possible->kind);
        EXPECT_LT(changesOf(red).size(), changes.size()) << static_cast<int>(possible->kind);
        EXPECT_EQ(tree(instance), tree(dark));
      }
    }
    // Everything back: as the template has it.
    for (bool more = true; more;) {
      more = false;
      for (const TemplateChange& change : changesOf(red)) {
        more = (change.kind == TemplateChange::Kind::EntityRemoved && restorePart(red, change.node).is_valid()) || more;
      }
    }
    for (bool more = true; more;) {
      more = false;
      for (const TemplateChange& change : changesOf(red)) {
        more = (change.kind == TemplateChange::Kind::EntityMoved && restorePlace(change.entity)) || more;
      }
    }
    EXPECT_THAT(moved(red), IsEmpty());
  }
  EXPECT_LE(unclear, files / 50);
  setMessageHandler({});
}

}  // namespace
