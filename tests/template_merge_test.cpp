// SPDX-License-Identifier: MPL-2.0
// Changes of a template written into the text of its file: what did not change stays as it
// is written, comments and formatting included (template_merge.hpp).
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <functional>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/template_file.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/widgets.hpp"
#include "template_file_types.hpp"
#include "template_merge.hpp"
#include "template_source.hpp"

namespace {

using namespace plum;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

struct TemplateMergeTest : ::testing::Test {
  TemplateMergeTest() {
    reflect<template_file_test::Health>(world)
        .member(&template_file_test::Health::points, "points")
        .member(&template_file_test::Health::name, "name");
  }

  // The text of the file `text` after `change` was made to its template.
  std::string after(const std::string& text, const std::function<void(flecs::entity)>& change) {
    const auto made = readTemplate(world, text);
    if (!made) {
      ADD_FAILURE() << "line " << made.error().line << ": " << made.error().message;
      return {};
    }
    const std::string before = writeTemplate(*made).text;
    change(*made);
    templateChanged(*made);
    const std::string now = writeTemplate(*made).text;
    const auto merged = detail::mergeTemplateText(*made, text, before, now);
    if (!merged) {
      ADD_FAILURE() << "no text found for\n"
                    << now;
      return {};
    }
    lost = merged->lost;
    left = merged->left;
    // The file makes what the template is now, in a world of its own too.
    EXPECT_EQ(detail::textOfFile(*made, merged->text), detail::textOfFile(*made, now)) << merged->text;
    // Once more without a change: nothing moves.
    const auto again = detail::mergeTemplateText(*made, merged->text, now, now);
    EXPECT_TRUE(again && again->text == merged->text);
    return merged->text;
  }

  template <class C>
  static void write(flecs::entity entity, const char* field, const char* json) {
    ASSERT_TRUE(writeField<C>(entity, field, json));
  }
  static void order(flecs::entity parent, const std::vector<flecs::entity>& children) {
    std::vector<flecs::entity_t> ids;
    for (const flecs::entity child : children) {
      ids.push_back(child.id());
    }
    ecs_set_child_order(parent.world(), parent, ids.data(), static_cast<std::int32_t>(ids.size()));
  }

  flecs::world world;
  std::vector<std::string> lost;
  std::vector<std::string> left;
};

constexpr const char* kCard = R"(// PLUM template 1
// The card.
node( "Card",   // its name
    LayoutContainer{ .gap = 4.50F,  /* between the lines */ .align = LayoutAlign::Center }, // rows

    // What it says.
    node("title", TextVisual{
        .text = "Title",   // short
        .size = 14 }),  // on top
    /* below */ node("body",
        TextVisual{.text = "Body"}, Hidden{})  // the rest
    // more to come
)
// the end
)";

TEST_F(TemplateMergeTest, WithoutAChangeTheTextStays) {
  EXPECT_EQ(after(kCard, [](flecs::entity) {}), kCard);
}

std::string replaced(std::string text, const std::string& what, const std::string& with) {
  const std::size_t at = text.find(what);
  EXPECT_NE(at, std::string::npos) << what;
  return at == std::string::npos ? text : text.replace(at, what.size(), with);
}

TEST_F(TemplateMergeTest, AChangedFieldIsReplacedWhereItStands) {
  EXPECT_EQ(after(kCard, [](flecs::entity card) { write<TextVisual>(part(card, "title"), "text", "\"New, // title\""); }),
            replaced(kCard, R"("Title")", R"("New, // title")"));
  EXPECT_THAT(lost, IsEmpty());
}

TEST_F(TemplateMergeTest, FieldsAreAddedInTheirOrderAndRemoved) {
  EXPECT_EQ(after(kCard, [](flecs::entity card) {
              write<LayoutContainer>(card, "direction", "\"Row\"");
              write<LayoutContainer>(card, "align", "\"Stretch\"");
              write<TextVisual>(part(card, "title"), "wrap", "true");
            }),
            replaced(replaced(replaced(kCard, "{ .gap", "{ .direction = LayoutDirection::Row, .gap"), "LayoutAlign::Center", "LayoutAlign::Stretch"), ".size = 14 }", ".size = 14,\n        .wrap = true }"));
  EXPECT_THAT(lost, IsEmpty());
}

TEST_F(TemplateMergeTest, AFieldBackAtItsDefaultGoesAndItsCommentStays) {
  EXPECT_EQ(after(kCard, [](flecs::entity card) {
              card.ensure<LayoutContainer>().gap = LayoutContainer{}.gap;
              card.modified<LayoutContainer>();
            }),
            replaced(kCard, ".gap = 4.50F,  /* between the lines */ .align", "/* between the lines */ .align"));
  EXPECT_THAT(lost, IsEmpty());
}

TEST_F(TemplateMergeTest, ComponentsAreAddedAndRemoved) {
  EXPECT_EQ(after(kCard, [](flecs::entity card) {
              part(card, "body").remove<Hidden>();
              part(card, "title").add<Interactive>();
            }),
            replaced(replaced(kCard, R"("Body"}, Hidden{})", R"("Body"})"), ".size = 14 })", ".size = 14 }, Interactive{})"));
  EXPECT_THAT(lost, IsEmpty());
}

TEST_F(TemplateMergeTest, EntitiesAreAddedBetweenOthersAndAtTheEnd) {
  EXPECT_EQ(after(kCard, [](flecs::entity card) {
              const flecs::entity title = part(card, "title");
              const flecs::entity body = part(card, "body");
              const flecs::entity mark = spawn(card, Part{"mark"});
              order(card, {title, mark, body});
            }),
            replaced(kCard, "// on top\n", "// on top\n    node(\"mark\"),\n"));
  EXPECT_EQ(after(replaced(kCard, "Card", "Card2"), [](flecs::entity card) { spawn(card, Part{"foot"}, Hidden{}); }),
            replaced(replaced(kCard, "Card", "Card2"), "Hidden{})  // the rest\n",
                     "Hidden{}),  // the rest\n    node(\"foot\", Hidden{})\n"));
}

TEST_F(TemplateMergeTest, WhatIsRemovedLeavesTheCommentsBesideIt) {
  EXPECT_EQ(after(kCard, [](flecs::entity card) { part(card, "body").destruct(); }),
            replaced(kCard, R"( }),  // on top
    /* below */ node("body",
        TextVisual{.text = "Body"}, Hidden{})  // the rest
)",
                     R"( })  // on top
    /* below */ // the rest
)"));
  EXPECT_THAT(lost, IsEmpty());
  EXPECT_THAT(left, ElementsAre("/* below */", "// the rest"));
}

TEST_F(TemplateMergeTest, CommentsInsideWhatIsRemovedAreNamed) {
  const std::string text = after(kCard, [](flecs::entity card) { part(card, "title").destruct(); });
  EXPECT_THAT(lost, ElementsAre("// short"));
  EXPECT_THAT(left, ElementsAre("// What it says.", "// on top"));
  EXPECT_EQ(text.find("Title"), std::string::npos);
  EXPECT_NE(text.find("// What it says.\n"), std::string::npos);
}

TEST_F(TemplateMergeTest, ReorderedChildrenTakeTheirCommentsAlong) {
  EXPECT_EQ(after(R"(node("Card",
  // First.
  node("a", TextVisual{
    .text = "A"}),  // behind a

  // Second.
  node("b"), // behind b
  node("c") // behind c
))",
                  [](flecs::entity card) { order(card, {part(card, "c"), part(card, "a"), part(card, "b")}); }),
            R"(node("Card",
  node("c"), // behind c
  // First.
  node("a", TextVisual{
    .text = "A"}),  // behind a

  // Second.
  node("b") // behind b
))");
  EXPECT_THAT(lost, IsEmpty());
  EXPECT_THAT(left, IsEmpty());
}

TEST_F(TemplateMergeTest, ARenamedPartKeepsItsText) {
  EXPECT_EQ(after(kCard, [](flecs::entity card) { part(card, "title").set<Part>({"heading"}); }),
            replaced(kCard, R"("title")", R"("heading")"));
  // Renamed and changed at once.
  EXPECT_EQ(after(replaced(kCard, "Card", "Card2"), [](flecs::entity card) {
              const flecs::entity title = part(card, "title");
              title.set<Part>({"heading"});
              write<TextVisual>(title, "size", "20");
            }),
            replaced(replaced(replaced(kCard, "Card", "Card2"), R"("title")", R"("heading")"), "14", "20"));
  // A name for one that had none, and the other way round.
  EXPECT_EQ(after(R"(node("Plain", node(Hidden{} /* so */), node("x" /* x */, Interactive{})))", [](flecs::entity plain) {
              part(plain, "x").remove<Part>();
              plain.world().entity(ecs_get_ordered_children(plain.world(), plain).ids[0]).set<Part>({"y"});
            }),
            R"(node("Plain", node("y", Hidden{} /* so */), node(/* x */ Interactive{})))");
}

TEST_F(TemplateMergeTest, CrLfFilesStayCrLf) {
  std::string text;
  for (const char c : std::string{kCard}) {
    text += c == '\n' ? "\r\n" : std::string{c};
  }
  const std::string merged = after(text, [](flecs::entity card) {
    spawn(card, Part{"foot"}, TextVisual{.text = std::string(120, 'x')}, BoxVisual{.size = {1, 2}});
    part(card, "title").destruct();
  });
  EXPECT_NE(merged.find("foot"), std::string::npos);
  EXPECT_NE(merged.find("// the rest\r\n"), std::string::npos);
  for (std::size_t i = 0; i < merged.size(); ++i) {
    ASSERT_TRUE(merged[i] != '\n' || (i > 0 && merged[i - 1] == '\r')) << merged;
    ASSERT_TRUE(merged[i] != '\r' || (i + 1 < merged.size() && merged[i + 1] == '\n')) << merged;
  }
}

TEST_F(TemplateMergeTest, WordsTheWriterDoesNotUseStay) {
  // A default written out, a number in another form, strings in pieces, a type's name.
  const std::string text = R"(node("Odd",
  LayoutContainer{.padding = glm::vec4{8}, .gap = 0, .columns = {SizeRule::grow(1), SizeRule::fixed(3.0)}},
  TextVisual{.text = "in " "pieces", .size = 1.4e1F},
  node("a", Hidden{})))";
  EXPECT_EQ(after(text, [](flecs::entity odd) { part(odd, "a").add<Interactive>(); }),
            replaced(text, "Hidden{}", "Hidden{}, Interactive{}"));
  EXPECT_EQ(after(replaced(text, "Odd", "Odd2"), [](flecs::entity odd) { write<LayoutContainer>(odd, "wrap", "true"); }),
            replaced(replaced(text, "Odd", "Odd2"), ".gap = 0,", ".gap = 0, .wrap = true,"));
}

TEST_F(TemplateMergeTest, ListsAreChangedElementByElement) {
  EXPECT_EQ(after(R"(node("List", Dropdown{.options = {
      "One",   // the first
      "Two",   // the second
      "Three", // the third
    }, .selected = 1}))",
                  [](flecs::entity list) { write<Dropdown>(list, "options", R"(["One", "Three", "Four"])"); }),
            R"(node("List", Dropdown{.options = {
      "One",   // the first
      // the second
      "Three", // the third
      "Four",
    }, .selected = 1}))");
  EXPECT_THAT(left, ElementsAre("// the second"));
}

TEST_F(TemplateMergeTest, InstancesAndVariantsAreChangedInPlace) {
  ASSERT_TRUE(readTemplate(world, R"(node("Button", Button{}, BoxVisual{}, link<&Button::label>("label"),
    node("icon", Hidden{}), node("label", TextVisual{.text = "Button", .size = 14})))"));
  const std::string bar = R"(node("Bar",
  // Agrees.
  use("Button", "yes",  // left
    BoxVisual{.size = {1, 2}},  // over the template's
    with<&TextVisual::text>("label", "Yes" /* short */)),
  use("Button", "no")) // right
)";
  EXPECT_EQ(after(bar, [](flecs::entity made) {
              write<TextVisual>(part(made, "yes.label"), "text", "\"OK\"");
              write<TextVisual>(part(made, "no.label"), "text", "\"No\"");
              part(made, "no.icon").destruct();
            }),
            replaced(replaced(bar, R"("Yes")", R"("OK")"), R"("no")", R"("no", without("icon"), with<&TextVisual::text>("label", "No"))"));
  EXPECT_THAT(lost, IsEmpty());

  const std::string danger = R"(variant("Danger", "Button",
  // Not needed.
  without("icon"),
  before("label", /* mark */ node("mark", TextVisual{.text = "!"})),
  with<&TextVisual::text>("label", "Delete"))
)";
  EXPECT_EQ(after(danger, [](flecs::entity made) {
              write<TextVisual>(part(made, "mark"), "text", "\"!!\"");
              write<TextVisual>(part(made, "label"), "size", "20");
            }),
            replaced(replaced(danger, "\"!\"", "\"!!\""), R"("Delete"))", "\"Delete\"),\n  with<&TextVisual::size>(\"label\", 20)"));
  EXPECT_THAT(lost, IsEmpty());
}

// move() and moveBefore() are done in the file's order: a new one gets its place among them, the
// others and their comments stay.
TEST_F(TemplateMergeTest, MovesInAVariantAreChangedInPlace) {
  ASSERT_TRUE(readTemplate(world, R"(node("Card", node("title"), node("box", node("icon")), node("note"), node("foot")))"));
  const auto put = [](flecs::entity in, const char* name, const char* parent, const std::vector<const char*>& children) {
    part(in, name).child_of(*parent != '\0' ? part(in, parent) : in);
    std::vector<flecs::entity> inOrder;
    std::ranges::transform(children, std::back_inserter(inOrder), [&](const char* child) { return part(in, child); });
    order(*parent != '\0' ? part(in, parent) : in, inOrder);
  };
  const std::string red = R"(variant("Red", "Card",
  Hidden{}, // for now
  // Below the icon.
  move( "title", "box" )  // the big one
  /* end */)
)";
  const std::string both = after(red, [&](flecs::entity made) { put(made, "foot", "", {"foot", "box", "note"}); });
  EXPECT_EQ(both, replaced(red, "  // Below", "  moveBefore(\"foot\", \"box\"),\n  // Below"));
  EXPECT_THAT(lost, IsEmpty());

  // Another place for the same part.
  const std::string other = after(replaced(red, "\"Red\"", "\"Red2\""), [&](flecs::entity made) { put(made, "title", "box", {"title", "icon"}); });
  EXPECT_THAT(other, HasSubstr("// Below the icon.\n  moveBefore(\"title\", \"icon\")  // the big one"));

  // None.
  const std::string none = after(replaced(red, "\"Red\"", "\"Red3\""), [&](flecs::entity made) { ASSERT_TRUE(restorePlace(part(made, "title"))); });
  EXPECT_THAT(none, ::testing::Not(HasSubstr("move(")));
  EXPECT_THAT(none, HasSubstr("Hidden{}"));
  EXPECT_THAT(left, ::testing::Not(IsEmpty()));

  // What goes only after something was taken out of it, and a new name after both.
  const std::string emptied = after(replaced(red, "\"Red\"", "\"Red4\""), [&](flecs::entity made) {
    put(made, "title", "", {"title", "box", "note", "foot"});
    part(made, "icon").child_of(made);
    part(made, "box").destruct();
    part(made, "note").set<Part>({"text"});
  });
  EXPECT_THAT(emptied, HasSubstr("// for now"));
  EXPECT_LT(emptied.find("move"), emptied.find("without(\"box\")"));
  EXPECT_LT(emptied.find("without(\"box\")"), emptied.find("with<&Part::name>(\"note\", \"text\")"));
}

TEST_F(TemplateMergeTest, LinksFollow) {
  const std::string text = R"(node("Grips", node("a"), node("b"),
  node("grip", Draggable{} /* by hand */, link<&Draggable::target>("a" /* or b */)),
  node(PathThrough{}, link<&PathThrough::points>(
    "a", // from
    "b"  // to
  ))))";
  EXPECT_EQ(after(text, [](flecs::entity grips) {
              flecs::entity grip = part(grips, "grip");
              grip.ensure<Draggable>().target = part(grips, "b");
              grip.modified<Draggable>();
              part(grips, "a").set<Part>({"from"});
            }),
            replaced(replaced(replaced(text, R"(node("a"))", R"(node("from"))"), R"("a" /*)", R"("b" /*)"), R"("a", //)", R"("from", //)"));
}

TEST_F(TemplateMergeTest, WhatTheWriterFormattedIsFormattedByItAgain) {
  const auto made = readTemplate(world, R"(node("Card", node("title", TextVisual{.text = "Title"})))");
  ASSERT_TRUE(made);
  const std::string text = writeTemplate(*made).text;
  for (int i = 0; i < 4; ++i) {
    spawn(part(*made, "title"), TextVisual{.text = "a line of its own when it does not fit"});
  }
  const std::string now = writeTemplate(*made).text;
  const auto merged = detail::mergeTemplateText(*made, text, text, now);
  ASSERT_TRUE(merged);
  EXPECT_EQ(merged->text, now);
}

TEST_F(TemplateMergeTest, LongLinesAreBroken) {
  const std::string text = "node(\"Card\", /* c */ node(\"title\", TextVisual{.text = \"Title\"}))";
  EXPECT_EQ(after(text, [](flecs::entity card) { spawn(card, Part{"more"}, TextVisual{.text = std::string(60, 'x')}); }),
            replaced(text, "}))", "}),\n  node(\"more\", TextVisual{.text = \"" + std::string(60, 'x') + "\"}))"));
}

// --- Entities that move to another parent ---

constexpr const char* kPanel = R"(node("Panel",
  // The head.
  node("head", LayoutContainer{.gap = 4}, // a row
    // What it says.
    node("title", TextVisual{
      .text = "Title",   // short
      .size = 14 }),  // on top
    node("icon", Hidden{})
  ),
  node("foot", // empty
    Interactive{}),
  node("box")
))";

TEST_F(TemplateMergeTest, AnEntityTakesItsCommentsToAnotherParent) {
  EXPECT_EQ(after(kPanel, [](flecs::entity panel) { part(panel, "title").child_of(part(panel, "foot")); }),
            R"(node("Panel",
  // The head.
  node("head", LayoutContainer{.gap = 4}, // a row
    node("icon", Hidden{})
  ),
  node("foot", // empty
    Interactive{},
    // What it says.
    node("title", TextVisual{
      .text = "Title",   // short
      .size = 14 })  // on top
    ),
  node("box")
))");
  EXPECT_THAT(lost, IsEmpty());
  EXPECT_THAT(left, IsEmpty());
}

TEST_F(TemplateMergeTest, AMovedEntityIsIndentedAsItsNewPlaceAndMayHaveChanged) {
  // Up, into a file's place with less white space; into an entity the writer had formatted.
  EXPECT_EQ(after(kPanel, [](flecs::entity panel) {
              const flecs::entity title = part(panel, "title");
              title.child_of(panel);
              write<TextVisual>(title, "text", "\"New\"");
            }),
            R"(node("Panel",
  // The head.
  node("head", LayoutContainer{.gap = 4}, // a row
    node("icon", Hidden{})
  ),
  node("foot", // empty
    Interactive{}),
  node("box"),
  // What it says.
  node("title", TextVisual{
    .text = "New",   // short
    .size = 14 })  // on top
))");
  EXPECT_THAT(lost, IsEmpty());
  const std::string boxed = after(replaced(kPanel, "Panel", "Panel2"),
                                  [](flecs::entity panel) { part(panel, "title").child_of(part(panel, "box")); });
  EXPECT_THAT(boxed, ::testing::HasSubstr(R"(  node("box",
    // What it says.
    node("title", TextVisual{
      .text = "Title",   // short
      .size = 14 })  // on top
  ))"));
  EXPECT_THAT(lost, IsEmpty());
}

TEST_F(TemplateMergeTest, EntitiesPutIntoANewOneOrTakenOutOfARemovedOneKeepTheirComments) {
  EXPECT_THAT(after(kPanel, [](flecs::entity panel) {
                const flecs::entity wrap = spawn(part(panel, "head"), Part{"wrap"}, BoxVisual{});
                part(panel, "icon").child_of(wrap);
                part(panel, "title").child_of(wrap);
              }),
              ::testing::HasSubstr(R"(    node("wrap",
      BoxVisual{},
      node("icon", Hidden{}),
      // What it says.
      node("title", TextVisual{
        .text = "Title",   // short
        .size = 14 })  // on top
    ))"));
  EXPECT_THAT(lost, IsEmpty());
  EXPECT_THAT(left, IsEmpty());
  const std::string freed = after(replaced(kPanel, "Panel", "Panel2"), [](flecs::entity panel) {
    part(panel, "title").child_of(part(panel, "box"));
    part(panel, "head").destruct();
  });
  EXPECT_THAT(freed, ::testing::HasSubstr("// What it says.\n"));
  EXPECT_THAT(lost, ElementsAre("// a row"));
  EXPECT_THAT(left, ElementsAre("// The head."));
}

TEST_F(TemplateMergeTest, WithoutANameTheContentTellsWhatMoved) {
  const std::string text = R"(node("Rows",
  node("one", node("label", TextVisual{.text = "A"} /* a */), node(BoxVisual{.size = {1, 2}} /* mark */)),
  node("two", node("label", TextVisual{.text = "B"} /* b */)))
)";
  EXPECT_EQ(after(text, [](flecs::entity rows) {
              const flecs::entity one = part(rows, "one");
              const auto children = ecs_get_ordered_children(rows.world(), one);
              const flecs::entity label = rows.world().entity(children.ids[0]);
              const flecs::entity mark = rows.world().entity(children.ids[1]);
              label.child_of(part(rows, "two"));
              mark.child_of(rows);
            }),
            R"(node("Rows",
  node("one"),
  node("two", node("label", TextVisual{.text = "B"} /* b */),
    node("label", TextVisual{.text = "A"} /* a */)),
  node(BoxVisual{.size = {1, 2}} /* mark */))
)");
  EXPECT_THAT(lost, IsEmpty());
}

TEST_F(TemplateMergeTest, WhichOneMovedIsNotGuessed) {
  // Two alike, or a name others have too with other content: nothing says which it was.
  after(R"(node("Twins", node("one", node(Hidden{} /* a */)), node("two", node(Hidden{} /* b */)), node("box")))",
        [](flecs::entity twins) {
          for (const char* const from : {"one", "two"}) {
            const flecs::entity parent = part(twins, from);
            twins.world().entity(ecs_get_ordered_children(twins.world(), parent).ids[0]).child_of(part(twins, "box"));
          }
        });
  EXPECT_THAT(lost, ::testing::UnorderedElementsAre("/* a */", "/* b */"));
  after(R"(node("Labels", node("one", node("label", TextVisual{.text = "A"} /* a */)),
  node("two", node("label", TextVisual{.text = "B"} /* b */)), node("box")))",
        [](flecs::entity labels) {
          const flecs::entity label = part(labels, "one.label").is_valid() ? part(labels, "one.label")
                                                                           : part(labels, "label");
          write<TextVisual>(label, "text", "\"C\"");
          label.child_of(part(labels, "box"));
        });
  EXPECT_THAT(lost, ElementsAre("/* a */"));
}

// Many changes at once, on a file with comments everywhere: whatever the merge does, the
// result says the same (checked in after()), and no comment disappears unnamed.
TEST_F(TemplateMergeTest, NoCommentDisappearsUnnamed) {
  const std::string text = R"(node(/*1*/ "Many" /*2*/, /*3*/ BoxVisual{ /*4*/ .size /*5*/ = /*6*/ {1 /*7*/, 2}, /*8*/ } // 9
  /*10*/ , /*11*/ node("a" /*12*/) /*13*/, // 14
  // 15
  node("b", // 16
    Hidden{} /*17*/, node() /*18*/), /*19*/ node(TextVisual{.text = "// no" /*20*/}) /*21*/
  /*22*/))";
  const std::vector<std::function<void(flecs::entity)>> changes{
      [](flecs::entity many) { many.remove<BoxVisual>(); },
      [](flecs::entity many) { part(many, "a").destruct(); },
      [](flecs::entity many) { part(many, "b").destruct(); },
      [](flecs::entity many) { order(many, {part(many, "b"), part(many, "a")}); },
      [](flecs::entity many) { many.add<Interactive>(); },
      [](flecs::entity many) { write<BoxVisual>(many, "size", "{\"x\": 3, \"y\": 2}"); },
      [](flecs::entity many) { spawn(many, Part{"end"}); },
      [](flecs::entity many) { many.set<TextVisual>({.text = "t"}); },
      [](flecs::entity many) { part(many, "b").remove<Hidden>(); },
      [](flecs::entity many) { part(many, "a").child_of(part(many, "b")); },
      [](flecs::entity many) { part(many, "b").child_of(spawn(many, Part{"wrap"}, BoxVisual{})); },
  };
  for (std::size_t i = 0; i < changes.size(); ++i) {
    for (std::size_t k = 0; k < changes.size(); ++k) {
      SCOPED_TRACE(std::to_string(i) + " then " + std::to_string(k));
      const std::string name = "Many" + std::to_string(i) + "x" + std::to_string(k);
      const std::string merged = after(replaced(text, "Many", name), [&](flecs::entity many) {
        for (const std::size_t which : {i, k}) {
          if (which == 1 && !part(many, "a").is_valid()) {
            continue;
          }
          if (which == 9 && (!part(many, "a").is_valid() || !part(many, "b").is_valid())) {
            continue;
          }
          if ((which == 2 || which == 8 || which == 10) && !part(many, "b").is_valid()) {
            continue;
          }
          if (which == 3 && (!part(many, "a").is_valid() || !part(many, "b").is_valid() ||
                             part(many, "a").parent() != many || part(many, "b").parent() != many)) {
            continue;
          }
          if (which == 5 && !many.has<BoxVisual>()) {
            continue;
          }
          changes[which](many);
        }
      });
      if (i == k && i >= 9) {
        EXPECT_THAT(lost, IsEmpty()) << "only moved";
      }
      std::string all = merged;
      for (const std::string& comment : lost) {
        all += comment + "\n";
      }
      for (int number = 1; number <= 22; ++number) {
        const std::string digits = std::to_string(number);
        EXPECT_TRUE(all.contains("/*" + digits + "*/") || all.contains("// " + digits + "\n")) << digits << " in\n"
                                                                                               << merged;
      }
    }
  }
}

}  // namespace
