// SPDX-License-Identifier: MPL-2.0
// Folders of template files: compiled in by plum_add_templates (tests/CMakeLists.txt),
// templates updated in place (updateTemplate), files followed and saved while the program
// runs (plum/dev/template_files.hpp).
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "plum/core/file.hpp"
#include "plum/dev/template_files.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/template_file.hpp"
#include "plum/ecs/template_folder.hpp"
#include "plum/ecs/template_groups.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/ui_thread.hpp"
#include "plum/ecs/widgets.hpp"
#include "template_file_types.hpp"
#include "watched_directory.hpp"
#include "testTemplates.hpp"

namespace {

using namespace plum;
using template_file_test::Health;
using ::testing::Each;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::SizeIs;

std::vector<flecs::entity> childrenOf(flecs::entity entity) {
  std::vector<flecs::entity> children;
  entity.children([&](flecs::entity child) { children.push_back(child); });
  return children;
}
std::vector<std::string> textsOf(flecs::entity entity) {
  std::vector<std::string> texts;
  for (const flecs::entity child : childrenOf(entity)) {
    const TextVisual* text = child.try_get<TextVisual>();
    texts.push_back(text != nullptr ? text->text : "-");
  }
  return texts;
}

struct TemplateFolderTest : ::testing::Test {
  TemplateFolderTest() {
    reflect<Health>(world).member(&Health::points, "points").member(&Health::name, "name");
  }
  flecs::entity read(const std::string& text) {
    const auto made = readTemplate(world, text);
    EXPECT_TRUE(made) << made.error().message;
    return made.value_or(flecs::entity{});
  }
  void update(flecs::entity templ, const std::string& text) {
    const auto updated = updateTemplate(templ, text);
    ASSERT_TRUE(updated) << "line " << updated.error().line << ": " << updated.error().message;
    syncTemplates(world);
    // Whatever it was before, it is now what the file makes from nothing.
    const std::string now = writeTemplate(templ).text;
    flecs::world fresh;
    reflect<Health>(fresh).member(&Health::points, "points").member(&Health::name, "name");
    for (const flecs::entity other : templatesOf(world)) {
      if (other == templ) {
        break;
      }
      ASSERT_TRUE(readTemplate(fresh, writeTemplate(other).text));
    }
    const auto alone = readTemplate(fresh, text);
    ASSERT_TRUE(alone) << "line " << alone.error().line << ": " << alone.error().message;
    EXPECT_EQ(now, writeTemplate(*alone).text);
    EXPECT_THAT(templatesOf(world), Each(::testing::Truly([](flecs::entity t) {
                  return std::string{t.name().c_str()}.find("__") == std::string::npos;
                })));
  }
  flecs::world world;
};

TEST_F(TemplateFolderTest, TemplatesAreListedInTheOrderTheyWereMade) {
  const flecs::entity first = makeTemplate(world, "First");
  const flecs::entity second = makeTemplate(world, "Second");
  first.set<TextVisual>({.text = "other components now"});
  EXPECT_THAT(templatesOf(world), ElementsAre(first, second));
}

// --- The CMake function -----------------------------------------------------------------------

TEST_F(TemplateFolderTest, AFolderIsCompiledInAndDefinedInTheOrderItNeeds) {
  const TemplateFolder& folder = testTemplates();
  ASSERT_THAT(folder.files, SizeIs(4));
  EXPECT_EQ(folder.files[0].file, "button.plum");
  EXPECT_EQ(folder.directory, PLUM_DEV_TOOLS != 0 ? PLUM_TEMPLATE_FILES_DIR : "");
  // Panel uses a variant of Button and Card, which uses Button: also when they come first.
  const std::array reversed{folder.files[3], folder.files[2], folder.files[1], folder.files[0]};
  EXPECT_THAT(defineTemplates(world, {.directory = "somewhere", .files = reversed}), IsEmpty());
  const flecs::entity card = findTemplate(world, "Card");
  ASSERT_TRUE(card.is_valid());
  EXPECT_EQ(card.get<TemplateSource>().file, "card.plum");
  EXPECT_EQ(card.get<TemplateSource>().directory, "somewhere");
  EXPECT_FALSE(instantiate(world.entity(), card).has<TemplateSource>());

  const std::vector<TemplateProblem> again = defineTemplates(world, folder);
  ASSERT_THAT(again, SizeIs(4));
  EXPECT_THAT(again[0].message, HasSubstr("exists"));
  // Alone, it says what it lacks.
  flecs::world other;
  const std::vector<TemplateProblem> lacking = defineTemplates(other, {.directory = {}, .files = folder.files.subspan(1)});
  ASSERT_THAT(lacking, SizeIs(3));
  EXPECT_EQ(lacking[0].file, "card.plum");
  EXPECT_EQ(lacking[0].message, "no template 'Button'");
  EXPECT_EQ(lacking[1].file, "danger_button.plum") << "its base";
  EXPECT_EQ(lacking[1].message, "no template 'Button'");
}

// --- updateTemplate ---------------------------------------------------------------------------

TEST_F(TemplateFolderTest, TheSameTextChangesNothing) {
  ASSERT_THAT(defineTemplates(world, testTemplates()), IsEmpty());
  const flecs::entity button = findTemplate(world, "Button");
  const flecs::entity card = findTemplate(world, "Card");
  const flecs::entity instance = instantiate(world.entity(), card);
  syncTemplates(world);
  const std::vector<flecs::entity> before = childrenOf(card);
  for (const auto& [templ, file] : {std::pair{button, "/button.plum"}, std::pair{card, "/card.plum"}}) {
    std::ifstream in{std::string{PLUM_TEMPLATE_FILES_DIR} + file};
    const auto same = updateTemplate(templ, std::string{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}});
    ASSERT_TRUE(same) << same.error().message;
    EXPECT_FALSE(syncTemplates(world)) << file << ": instances had to change";
  }
  EXPECT_EQ(childrenOf(card), before);
  EXPECT_EQ(part(card, "save").get<Button>().label, part(card, "save.label"));
  EXPECT_EQ(part(instance, "save").get<Button>().label, part(instance, "save.label"));
}

TEST_F(TemplateFolderTest, AnUpdateReachesInstancesWhichKeepTheirOverrides) {
  const flecs::entity card = read(R"(node("Card", LayoutContainer{.gap = 4},
    node("title", TextVisual{.text = "Title", .size = 14}),
    node("old", TextVisual{.text = "Old"})))");
  const flecs::entity instance = instantiate(world.entity(), card);
  const flecs::entity title = part(instance, "title");
  title.ensure<TextVisual>().text = "Mine";
  const flecs::entity mine = spawn(instance, TextVisual{.text = "Added"});
  update(card, R"(node("Card", LayoutContainer{.gap = 8},
    node("new", TextVisual{.text = "New"}),
    node("title", TextVisual{.text = "Heading", .size = 20}, Hidden{})))");
  EXPECT_EQ(instance.get<LayoutContainer>().gap, 8.0F);
  EXPECT_EQ(part(instance, "title"), title) << "still the same entity";
  EXPECT_EQ(title.get<TextVisual>().text, "Mine");
  EXPECT_EQ(title.get<TextVisual>().size, 20.0F);
  EXPECT_TRUE(title.has<Hidden>());
  EXPECT_FALSE(part(instance, "old").is_valid());
  EXPECT_TRUE(mine.is_alive());
  EXPECT_EQ(textsOf(card), (std::vector<std::string>{"New", "Heading"}));
}

TEST_F(TemplateFolderTest, MovesRenamesAndInsertionsKeepTheEntities) {
  const flecs::entity card = read(R"(node("Card",
    node("a", TextVisual{.text = "A"}, node("b", TextVisual{.text = "B"})),
    node(TextVisual{.text = "1"}), node(TextVisual{.text = "2"}),
    node("grip", Draggable{}, link<&Draggable::target>("b"))))");
  const flecs::entity a = part(card, "a");
  const flecs::entity b = part(card, "b");
  const flecs::entity grip = part(card, "grip");
  const flecs::entity two = childrenOf(card)[2];
  const flecs::entity instance = instantiate(world.entity(), card);
  const flecs::entity instanceB = part(instance, "b");
  // a and b change places; a wrapper around one; an entity before the unnamed ones; one changed.
  update(card, R"(node("Card",
    node("b", TextVisual{.text = "B"}, node("a", TextVisual{.text = "A"})),
    node(TextVisual{.text = "0"}),
    node(node(TextVisual{.text = "1"})),
    node(TextVisual{.text = "2"}),
    node("handle", Draggable{}, link<&Draggable::target>("a"))))");
  EXPECT_EQ(part(card, "a"), a);
  EXPECT_EQ(part(card, "b"), b);
  EXPECT_EQ(a.parent(), b);
  EXPECT_TRUE(two.is_alive());
  EXPECT_EQ(childrenOf(card)[3], two);
  EXPECT_EQ(part(card, "handle"), grip) << "the same contents: renamed";
  EXPECT_EQ(grip.get<Draggable>().target, a);
  EXPECT_EQ(part(instance, "b"), instanceB);
  EXPECT_EQ(part(instance, "a").parent(), instanceB);
  EXPECT_EQ(part(instance, "handle").get<Draggable>().target, part(instance, "a"));
}

TEST_F(TemplateFolderTest, NestedInstancesGetAndLoseOverrides) {
  const flecs::entity button = read(R"(node("Button", Button{}, link<&Button::label>("label"),
    node("label", TextVisual{.text = "Button", .size = 14})))");
  const flecs::entity bar = read(R"(node("Bar", use("Button", "yes", with<&TextVisual::text>("label", "Yes")),
    use("Button", "no")))");
  const flecs::entity yes = part(bar, "yes");
  const flecs::entity instance = instantiate(world.entity(), bar);
  update(bar, R"(node("Bar", use("Button", "no", with<&TextVisual::text>("label", "No"), at("label", node("dot", Hidden{}))),
    use("Button", "yes"), use("Button", "more")))");
  EXPECT_EQ(part(bar, "yes"), yes);
  EXPECT_EQ(part(instance, "yes.label").get<TextVisual>().text, "Button") << "the override is gone from the file";
  EXPECT_EQ(part(instance, "no.label").get<TextVisual>().text, "No");
  EXPECT_TRUE(part(instance, "no.dot").is_valid());
  EXPECT_EQ(part(instance, "more").get<Button>().label, part(instance, "more.label"));
  // The adopted instance follows its template.
  ASSERT_TRUE(writeField<TextVisual>(part(button, "label"), "text", "\"Press\""));
  syncTemplates(world);
  EXPECT_EQ(part(instance, "more.label").get<TextVisual>().text, "Press");
  EXPECT_EQ(part(instance, "no.label").get<TextVisual>().text, "No");
}

TEST_F(TemplateFolderTest, AVariantIsUpdatedInPlaceAndCanChangeItsBase) {
  const flecs::entity button = read(R"(node("Button", BoxVisual{}, node("icon", Hidden{}),
    node("label", TextVisual{.text = "Button"})))");
  const flecs::entity link = read(R"(node("Link", node("label", TextVisual{.text = "Link"})))");
  const flecs::entity danger = read(R"(variant("Danger", "Button", without("icon"),
    with<&TextVisual::text>("label", "Delete")))");
  const flecs::entity instance = instantiate(world.entity(), danger);
  const flecs::entity label = part(instance, "label");
  EXPECT_FALSE(part(instance, "icon").is_valid());

  // The icon again, a mark before the label, the label's own text gone.
  update(danger, R"(variant("Danger", "Button", before("label", node("mark", TextVisual{.text = "!"}))))");
  EXPECT_THAT(textsOf(instance), ElementsAre("-", "!", "Button"));
  EXPECT_EQ(part(instance, "label"), label) << "the same entity";
  ASSERT_TRUE(writeField<TextVisual>(part(button, "label"), "text", "\"Press\""));
  syncTemplates(world);
  EXPECT_THAT(textsOf(instance), ElementsAre("-", "!", "Press"));

  // Another base, then none, then one again.
  update(danger, R"(variant("Danger", "Link", before("label", node("mark", TextVisual{.text = "!"}))))");
  EXPECT_EQ(baseOf(danger), link);
  EXPECT_THAT(textsOf(instance), ElementsAre("!", "Link"));
  ASSERT_TRUE(writeField<TextVisual>(part(link, "label"), "text", "\"Go\""));
  syncTemplates(world);
  EXPECT_THAT(textsOf(instance), ElementsAre("!", "Go"));
  update(danger, R"(node("Danger", node("label", TextVisual{.text = "Alone"})))");
  EXPECT_FALSE(baseOf(danger).is_valid());
  EXPECT_THAT(textsOf(instance), ElementsAre("Alone"));
  update(danger, R"(variant("Danger", "Button"))");
  EXPECT_EQ(baseOf(danger), button);
  EXPECT_THAT(textsOf(instance), ElementsAre("-", "Press"));
  EXPECT_EQ(templateOf(instance), danger);
}

TEST_F(TemplateFolderTest, WhatFilesCannotHoldStays) {
  const flecs::entity card = read(R"(node("Card", node("title", TextVisual{.text = "Title"})))");
  struct Undescribed {
    int value{0};
  };
  card.set<Undescribed>({3});
  card.observe<Click>([](Click&) {});
  update(card, R"(node("Card", node("title", TextVisual{.text = "New"})))");
  EXPECT_EQ(card.get<Undescribed>().value, 3);
  EXPECT_THAT(childrenOf(card), SizeIs(2)) << "the title and the event handler";
}

TEST_F(TemplateFolderTest, AnUpdateWithAnErrorChangesNothing) {
  const flecs::entity inner = read(R"(node("Inner", node("x", Hidden{})))");
  const flecs::entity outer = read(R"(node("Outer", use("Inner", "in")))");
  const std::string before = writeTemplate(inner).text;
  const std::vector<std::pair<std::string, std::string>> cases{
      {"node(\"Inner\",\n Hiden{})", "no component 'Hiden'"},
      {"node(\"Other\")", "is named 'Inner', not 'Other'"},
      {"node(\"Inner\", use(\"Inner\", \"\"))", "would contain itself"},
      {"node(\"Inner\", node(\"y\"),\n use(\"Outer\", \"\"))", "would contain itself"},
      {"variant(\"Inner\", \"Outer\")", "would be based on itself"},
  };
  for (const auto& [text, message] : cases) {
    const auto updated = updateTemplate(inner, text);
    ASSERT_FALSE(updated) << text;
    EXPECT_THAT(updated.error().message, HasSubstr(message));
    EXPECT_EQ(writeTemplate(inner).text, before);
  }
  EXPECT_THAT(templatesOf(world), ElementsAre(inner, outer));
  EXPECT_FALSE(updateTemplate(world.entity(), "node(\"A\")"));
}

// --- Files followed and saved (dev tools) -------------------------------------------------------

#if PLUM_DEV_TOOLS

struct TemplateWatchTest : testing_support::WatchedDirectory, TemplateFolderTest {
  void watch() {
    dev::watchTemplates(world, {.directory = path, .files = {}},
                        {.interval = std::chrono::milliseconds{5}, .reloaded = [this](const dev::TemplateReload& r) {
                           reports.push_back(r.file + (r.error.empty() ? " ok" : ":" + std::to_string(r.line) + ": " + r.error) +
                                             (r.replacedChanges ? " over changes" : ""));
                         }});
  }
  // Frames until `count` more reports came; what they are.
  std::vector<std::string> next(std::size_t count = 1) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds{10};
    while (reports.size() < count && std::chrono::steady_clock::now() < end) {
      frame();
      std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    return std::exchange(reports, {});
  }
  // Time enough for a report that should not come.
  std::vector<std::string> settle() {
    for (int i = 0; i < 20; ++i) {
      frame();
      std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    return std::exchange(reports, {});
  }
  void frame() {
    runPosted(world);
    syncTemplates(world);
  }
  std::vector<std::string> reports;
};

constexpr const char* kButton = R"(node("Button", node("label", TextVisual{.text = "Button"})))";

TEST_F(TemplateWatchTest, AChangedFileReachesRunningInstances) {
  write("card.plum", R"(node("Card", node("title", TextVisual{.text = "Title"})))");
  watch();
  EXPECT_THAT(next(), ElementsAre("card.plum ok"));
  const flecs::entity instance = instantiate(world.entity(), findTemplate(world, "Card"));
  const flecs::entity title = part(instance, "title");
  write("card.plum", R"(node("Card", node("title", TextVisual{.text = "Changed"})))");
  EXPECT_THAT(next(), ElementsAre("card.plum ok"));
  EXPECT_EQ(title.get<TextVisual>().text, "Changed");
  // An error leaves the template; the corrected file is taken.
  write("card.plum", "node(\"Card\",\n  node(\"title\", TextVisual{.txt = \"X\"}))");
  EXPECT_THAT(next(), ElementsAre("card.plum:2: TextVisual has no field 'txt'"));
  EXPECT_EQ(title.get<TextVisual>().text, "Changed");
  write("card.plum", R"(node("Card", node("title", TextVisual{.text = "Fixed"})))");
  EXPECT_THAT(next(), ElementsAre("card.plum ok"));
  EXPECT_EQ(title.get<TextVisual>().text, "Fixed");
  EXPECT_THAT(settle(), IsEmpty());
}

TEST_F(TemplateWatchTest, ReorderedChildrenInAFileReachRunningInstances) {
  write("card.plum", R"(node("Card", node("a", TextVisual{.text = "A"}), node("b", TextVisual{.text = "B"})))");
  watch();
  EXPECT_THAT(next(), ElementsAre("card.plum ok"));
  const flecs::entity instance = instantiate(world.entity(), findTemplate(world, "Card"));
  const flecs::entity a = part(instance, "a");
  const flecs::entity b = part(instance, "b");
  write("card.plum", R"(node("Card", node("b", TextVisual{.text = "B"}), node("a", TextVisual{.text = "A"})))");
  EXPECT_THAT(next(), ElementsAre("card.plum ok"));
  std::vector<flecs::entity> children;
  instance.children([&](flecs::entity child) { children.push_back(child); });
  EXPECT_THAT(children, ElementsAre(b, a));
}

TEST_F(TemplateWatchTest, TheFilesOnDiskWinOverTheCompiledOnes) {
  std::filesystem::copy(PLUM_TEMPLATE_FILES_DIR, directory, std::filesystem::copy_options::overwrite_existing);
  ASSERT_THAT(defineTemplates(world, {.directory = path, .files = testTemplates().files}), IsEmpty());
  watch();
  EXPECT_THAT(reports, IsEmpty()) << "they say the same";
  EXPECT_FALSE(dev::hasUnsavedChanges(findTemplate(world, "Card")));
  EXPECT_THAT(settle(), IsEmpty());
}

TEST_F(TemplateWatchTest, FilesThatUseEachOtherAreTakenInAnyOrder) {
  write("a_bar.plum", R"(node("Bar", use("Button", "ok", with<&TextVisual::text>("label", "OK"))))");
  watch();
  EXPECT_THAT(next(), ElementsAre("a_bar.plum:1: no template 'Button'"));
  write("parts/button.plum", kButton);
  EXPECT_THAT(next(2), ElementsAre("a_bar.plum ok", "parts/button.plum ok"));
  const flecs::entity instance = instantiate(world.entity(), findTemplate(world, "Bar"));
  EXPECT_EQ(part(instance, "ok.label").get<TextVisual>().text, "OK");
  // The part goes: the bar's file does not fit any more. It comes back, with the override.
  write("parts/button.plum", R"(node("Button"))");
  EXPECT_THAT(next(2), ElementsAre("a_bar.plum:1: no part 'label'", "parts/button.plum ok"));
  write("parts/button.plum", kButton);
  EXPECT_THAT(next(2), ElementsAre("a_bar.plum ok", "parts/button.plum ok"));
  EXPECT_EQ(part(instance, "ok.label").get<TextVisual>().text, "OK");
}

TEST_F(TemplateWatchTest, AVariantFollowsTheFileOfItsBase) {
  write("a_danger.plum", R"(variant("Danger", "Button", with<&TextVisual::text>("label", "Delete")))");
  watch();
  EXPECT_THAT(next(), ElementsAre("a_danger.plum:1: no template 'Button'"));
  write("button.plum", R"(node("Button", node("icon", Hidden{}), node("label", TextVisual{.text = "Button"})))");
  EXPECT_THAT(next(2), ElementsAre("a_danger.plum ok", "button.plum ok"));
  const flecs::entity danger = findTemplate(world, "Danger");
  const flecs::entity instance = instantiate(world.entity(), danger);
  EXPECT_THAT(textsOf(instance), ElementsAre("-", "Delete"));
  EXPECT_FALSE(dev::hasUnsavedChanges(danger));

  // The base's file changes: the variant and its instance follow, its own file still fits.
  write("button.plum", R"(node("Button", node("icon", Hidden{}), node("more", TextVisual{.text = "More"}),
    node("label", TextVisual{.text = "Press", .size = 20})))");
  EXPECT_THAT(next(), ElementsAre("button.plum ok"));
  EXPECT_THAT(textsOf(instance), ElementsAre("-", "More", "Delete"));
  EXPECT_EQ(part(instance, "label").get<TextVisual>().size, 20.0F);
  EXPECT_FALSE(dev::hasUnsavedChanges(danger));

  // Changed in the application and saved: only what differs from the base.
  part(danger, "icon").destruct();
  templateChanged(danger);
  EXPECT_TRUE(dev::hasUnsavedChanges(danger));
  EXPECT_EQ(dev::saveTemplate(danger).status, dev::SaveStatus::Saved);
  EXPECT_THAT(content("a_danger.plum"),
              HasSubstr(R"(variant("Danger", "Button", without("icon"), with<&TextVisual::text>("label", "Delete")))"));
  EXPECT_THAT(settle(), IsEmpty());

  // The base loses the label: the variant's file does not fit any more.
  write("button.plum", R"(node("Button", node("icon", Hidden{})))");
  EXPECT_THAT(next(2), ElementsAre("a_danger.plum:1: no part 'label'", "button.plum ok"));
}

// The files of a template group, and those of templates that use what it switches.
TEST_F(TemplateWatchTest, AMovedPartIsSavedAndStaysWhenTheBasesFileChanges) {
  write("card.plum", R"(node("Card", node("title"), node("box", node("icon")), node("note")))");
  write("red.plum", "variant(\"Red\", \"Card\",\n  Hidden{})  // the red one\n");
  watch();
  reports.clear();
  const flecs::entity red = findTemplate(world, "Red");
  part(red, "title").child_of(part(red, "box"));
  templateChanged(red);
  EXPECT_EQ(dev::saveTemplate(red).status, dev::SaveStatus::Saved);
  EXPECT_EQ(content("red.plum"), "variant(\"Red\", \"Card\",\n  Hidden{},\n  move(\"title\", \"box\"))  // the red one\n");
  EXPECT_THAT(settle(), IsEmpty());

  write("card.plum", R"(node("Card", node("note"), node("title"), node("box", node("icon")), node("new")))");
  EXPECT_THAT(next(), ElementsAre("card.plum ok"));
  EXPECT_EQ(part(red, "title").parent(), part(red, "box"));
  EXPECT_TRUE(part(red, "new").is_valid());
  EXPECT_FALSE(dev::hasUnsavedChanges(red));

  // Without the box the variant's file is wrong, which is said; the variant goes on without it.
  write("card.plum", R"(node("Card", node("note"), node("title")))");
  EXPECT_THAT(next(2), ::testing::UnorderedElementsAre("card.plum ok", HasSubstr("red.plum:3: no part 'box'")));
  EXPECT_EQ(part(red, "title").parent(), red);
}

TEST_F(TemplateWatchTest, FilesOfAGroupAreFollowedAndSaved) {
  write("button.plum", kButton);
  write("button.fantasy.plum",
        R"(node("Button", groups("Fantasy"), node("frame", node("label", TextVisual{.text = "Rune"}))))");
  watch();
  reports.clear();
  const flecs::entity button = findTemplate(world, "Button");
  const flecs::entity group = findTemplateGroup(world, "Fantasy");
  ASSERT_TRUE(group.is_valid()) << "made for the file";
  const flecs::entity version = findGroupTemplate(group, "Button");
  ASSERT_TRUE(version.is_valid());
  const flecs::entity instance = instantiate(world.entity(), button);
  enableTemplateGroup(group);
  syncTemplates(world);
  EXPECT_EQ(part(instance, "label").get<TextVisual>().text, "Rune");
  write("button.fantasy.plum",
        R"(node("Button", groups("Fantasy"), node("frame", node("label", TextVisual{.text = "Sigil"}))))");
  EXPECT_THAT(next(), ElementsAre("button.fantasy.plum ok"));
  EXPECT_EQ(part(instance, "label").get<TextVisual>().text, "Sigil");

  ASSERT_TRUE(writeField<TextVisual>(part(version, "label"), "text", "\"Glyph\""));
  EXPECT_TRUE(dev::hasUnsavedChanges(version));
  EXPECT_FALSE(dev::hasUnsavedChanges(button));
  EXPECT_EQ(dev::saveTemplate(version).status, dev::SaveStatus::Saved);
  EXPECT_THAT(content("button.fantasy.plum"), HasSubstr("Glyph"));
  EXPECT_EQ(content("button.plum"), kButton);

  // One that contains a switched template is written with the regular one.
  write("bar.plum", R"(node("Bar", use("Button", "ok", with<&TextVisual::text>("label", "OK"))))");
  EXPECT_THAT(next(), ElementsAre("bar.plum ok"));
  const flecs::entity bar = findTemplate(world, "Bar");
  syncTemplates(world);
  EXPECT_FALSE(dev::hasUnsavedChanges(bar));
  EXPECT_EQ(dev::saveTemplate(bar).status, dev::SaveStatus::Unchanged);
  EXPECT_EQ(part(bar, "ok.label").get<TextVisual>().text, "OK");
  EXPECT_EQ(templateOf(part(bar, "ok")), version) << "still shown";
  spawn(bar, TextVisual{.text = "More"}, Part{"more"});
  templateChanged(bar);
  EXPECT_TRUE(dev::hasUnsavedChanges(bar));
  EXPECT_EQ(dev::saveTemplate(bar).status, dev::SaveStatus::Saved);
  EXPECT_THAT(content("bar.plum"), HasSubstr("use(\"Button\", \"ok\", with<&TextVisual::text>(\"label\", \"OK\"))"));
  EXPECT_THAT(content("bar.plum"), HasSubstr("More"));
  EXPECT_FALSE(dev::hasUnsavedChanges(bar));

  // The file names other groups, among them a new one; it cannot become the regular one.
  write("button.fantasy.plum", R"(node("Button", groups("Rounded", "Fantasy"), node("label", TextVisual{.text = "Both"})))");
  EXPECT_THAT(next(), ElementsAre("button.fantasy.plum ok"));
  const flecs::entity rounded = findTemplateGroup(world, "Rounded");
  EXPECT_THAT(groupsOfTemplate(version), ElementsAre(rounded, group));
  EXPECT_EQ(part(instance, "label").get<TextVisual>().text, "Both");
  write("button.fantasy.plum", kButton);
  EXPECT_THAT(next(), ElementsAre(HasSubstr("cannot become a regular template")));
  EXPECT_THAT(groupsOfTemplate(version), ElementsAre(rounded, group));
}

TEST_F(TemplateWatchTest, ANewVersionIsSavedBesideTheRegularTemplate) {
  write("widgets/button.plum", kButton);
  watch();
  reports.clear();
  const flecs::entity button = findTemplate(world, "Button");
  const flecs::entity group = makeTemplateGroup(world, "HighFantasy");
  const flecs::entity version = makeGroupVariant(group, button);
  ASSERT_TRUE(writeField<TextVisual>(part(version, "label"), "text", "\"Rune\""));
  enableTemplateGroup(group);
  syncTemplates(world);
  EXPECT_TRUE(dev::hasUnsavedChanges(version));
  const dev::TemplateSave saved = dev::saveTemplate(version);
  EXPECT_EQ(saved.status, dev::SaveStatus::Saved) << ::testing::PrintToString(saved.reasons);
  EXPECT_EQ(saved.file, "button.high_fantasy.plum");
  EXPECT_THAT(content(saved.file), HasSubstr("variant(\"Button\", \"Button\", groups(\"HighFantasy\"), "));
  EXPECT_THAT(content(saved.file), HasSubstr("Rune"));
  EXPECT_FALSE(dev::hasUnsavedChanges(version));
  EXPECT_EQ(content("widgets/button.plum"), kButton);

  // The names of its groups are part of the file, comments beside them stay.
  write(saved.file,
        "variant(\"Button\", \"Button\",\n  // For whom.\n  groups(\"HighFantasy\"),\n"
        "  with<&TextVisual::text>(\"label\", \"Rune\"))\n");
  EXPECT_THAT(next(), ElementsAre("button.high_fantasy.plum ok"));
  ASSERT_TRUE(renameTemplateGroup(group, "Medieval"));
  EXPECT_TRUE(dev::hasUnsavedChanges(version));
  ASSERT_TRUE(setGroupsOfTemplate(version, {group, makeTemplateGroup(world, "Plain")}));
  EXPECT_EQ(dev::saveTemplate(version).status, dev::SaveStatus::Saved);
  EXPECT_EQ(content(saved.file),
            "variant(\"Button\", \"Button\",\n  // For whom.\n  groups(\"Medieval\", \"Plain\"),\n"
            "  with<&TextVisual::text>(\"label\", \"Rune\"))\n");
}

TEST_F(TemplateWatchTest, ChangesAreSavedBackToTheFile) {
  const std::string text = "// PLUM template 1\n// About the card.\nnode(\"Card\", node(\"title\", TextVisual{.text = \"Title\"}))\n";
  write("card.plum", text);
  watch();
  reports.clear();
  const flecs::entity card = findTemplate(world, "Card");
  EXPECT_FALSE(dev::hasUnsavedChanges(card));
  EXPECT_EQ(dev::saveTemplate(card).status, dev::SaveStatus::Unchanged);
  EXPECT_EQ(content("card.plum"), text);
  ASSERT_TRUE(writeField<TextVisual>(part(card, "title"), "text", "\"Edited\""));
  EXPECT_TRUE(dev::hasUnsavedChanges(card));
  const dev::TemplateSave saved = dev::saveTemplate(card);
  EXPECT_EQ(saved.status, dev::SaveStatus::Saved) << ::testing::PrintToString(saved.reasons);
  EXPECT_EQ(saved.file, "card.plum");
  EXPECT_EQ(content("card.plum"),
            "// PLUM template 1\n// About the card.\nnode(\"Card\", node(\"title\", TextVisual{.text = \"Edited\"}))\n");
  EXPECT_FALSE(dev::hasUnsavedChanges(card));
  EXPECT_THAT(settle(), IsEmpty()) << "its own file is no news";
  std::vector<std::string> files;
  for (const auto& entry : std::filesystem::directory_iterator{directory}) {
    files.push_back(entry.path().filename().string());
  }
  EXPECT_THAT(files, ElementsAre("card.plum"));
}

TEST_F(TemplateWatchTest, SavingRefusesToLoseSomething) {
  const std::string text =
      "node(\"Card\",\n  // The title.\n  node(\"title\", TextVisual{.text = \"Title\"}),\n"
      "  node(\"old\", Hidden{} /* for now */))\n";
  write("card.plum", text);
  watch();
  const flecs::entity card = findTemplate(world, "Card");
  part(card, "old").destruct();
  templateChanged(card);
  const dev::TemplateSave refused = dev::saveTemplate(card);
  EXPECT_EQ(refused.status, dev::SaveStatus::Refused);
  EXPECT_THAT(refused.reasons, ElementsAre(HasSubstr("removed or replaced: /* for now */")));
  EXPECT_EQ(content("card.plum"), text);
  EXPECT_EQ(dev::saveTemplate(card, {.force = true}).status, dev::SaveStatus::Saved);
  EXPECT_EQ(content("card.plum"),
            "node(\"Card\",\n  // The title.\n  node(\"title\", TextVisual{.text = \"Title\"}))\n");
  ASSERT_TRUE(writeField<TextVisual>(part(card, "title"), "text", "\"http://edited\""));
  EXPECT_EQ(dev::saveTemplate(card).status, dev::SaveStatus::Saved);
  // The address in the string is no comment.
  ASSERT_TRUE(writeField<TextVisual>(part(card, "title"), "size", "30"));
  EXPECT_EQ(dev::saveTemplate(card).status, dev::SaveStatus::Saved);
  // Changed on disk and not taken yet (no frame in between).
  ASSERT_TRUE(writeField<TextVisual>(part(card, "title"), "size", "31"));
  write("card.plum", "node(\"Card\", Hiden{})");
  EXPECT_THAT(dev::saveTemplate(card).reasons, ElementsAre(HasSubstr("not taken yet")));
  reports.clear();
  EXPECT_THAT(next(), ElementsAre("card.plum:1: no component 'Hiden'"));
  EXPECT_THAT(dev::saveTemplate(card).reasons, ElementsAre(HasSubstr("has an error")));
  EXPECT_EQ(content("card.plum"), "node(\"Card\", Hiden{})");
}

TEST_F(TemplateWatchTest, OnlyWhatChangedIsReplacedInTheFile) {
  // What the writer would do otherwise: spaces, a number, line breaks (CRLF), comments.
  const std::string text =
      "/* Cards */\r\nnode( \"Card\", // here\r\n   node(\"title\", TextVisual{ .text=\"Title\",\r\n"
      "     .size = 1.5e1 }),\r\n   /* a gap */\r\n   node(\"foot\"))\r\n// end";
  write("card.plum", text);
  watch();
  reports.clear();
  const flecs::entity card = findTemplate(world, "Card");
  EXPECT_EQ(dev::saveTemplate(card).status, dev::SaveStatus::Unchanged);
  EXPECT_EQ(content("card.plum"), text);
  ASSERT_TRUE(writeField<TextVisual>(part(card, "title"), "text", "\"Edited\""));
  EXPECT_EQ(dev::saveTemplate(card).status, dev::SaveStatus::Saved);
  std::string expected = text;
  expected.replace(expected.find("\"Title\""), 7, "\"Edited\"");
  EXPECT_EQ(content("card.plum"), expected);
  part(card, "foot").destruct();
  templateChanged(card);
  const dev::TemplateSave saved = dev::saveTemplate(card);
  EXPECT_EQ(saved.status, dev::SaveStatus::Saved) << ::testing::PrintToString(saved.reasons);
  EXPECT_THAT(saved.commentsLeft, ElementsAre("/* a gap */"));
  EXPECT_THAT(content("card.plum"), HasSubstr("/* a gap */"));
  EXPECT_THAT(settle(), IsEmpty());
  // Back again: the file says what it says, no more is written.
  EXPECT_EQ(dev::saveTemplate(card).status, dev::SaveStatus::Unchanged);
}

TEST_F(TemplateWatchTest, AnOlderSaveSeenLateDoesNotUndoLaterEdits) {
  write("card.plum", R"(node("Card", TextVisual{.text = "A"}))");
  watch();
  reports.clear();
  const flecs::entity card = findTemplate(world, "Card");
  ASSERT_TRUE(writeField<TextVisual>(card, "text", "\"First\""));
  ASSERT_EQ(dev::saveTemplate(card).status, dev::SaveStatus::Saved);
  // The watcher reads the first save (no frame takes it yet); then another one, and an edit.
  std::this_thread::sleep_for(std::chrono::milliseconds{100});
  ASSERT_TRUE(writeField<TextVisual>(card, "text", "\"Second\""));
  ASSERT_EQ(dev::saveTemplate(card).status, dev::SaveStatus::Saved);
  ASSERT_TRUE(writeField<TextVisual>(card, "text", "\"Unsaved\""));
  EXPECT_THAT(settle(), IsEmpty());
  EXPECT_EQ(card.get<TextVisual>().text, "Unsaved");
  EXPECT_TRUE(dev::hasUnsavedChanges(card));
  // A change by somebody else is still taken.
  write("card.plum", R"(node("Card", TextVisual{.text = "B"}))");
  EXPECT_THAT(next(), ElementsAre("card.plum ok over changes"));
}

TEST_F(TemplateWatchTest, AFileReplacesUnsavedChangesAndSaysSo) {
  write("card.plum", R"(node("Card", TextVisual{.text = "A"}))");
  watch();
  reports.clear();
  const flecs::entity card = findTemplate(world, "Card");
  ASSERT_TRUE(writeField<TextVisual>(card, "text", "\"Unsaved\""));
  watch();  // a new configuration, not a new start
  EXPECT_EQ(card.get<TextVisual>().text, "Unsaved");
  write("card.plum", R"(node("Card", TextVisual{.text = "B"}))");
  EXPECT_THAT(next(), ElementsAre("card.plum ok over changes"));
  EXPECT_EQ(card.get<TextVisual>().text, "B");
}

TEST_F(TemplateWatchTest, ATemplateWithoutAFileGetsOne) {
  const flecs::entity card = makeTemplate(world, "GalleryCard2", TextVisual{.text = "A"});
  EXPECT_FALSE(dev::hasUnsavedChanges(card)) << "nothing is watched";
  EXPECT_EQ(dev::saveTemplate(card).status, dev::SaveStatus::Failed);
  watch();
  EXPECT_TRUE(dev::hasUnsavedChanges(card));
  const dev::TemplateSave saved = dev::saveTemplate(card);
  EXPECT_EQ(saved.status, dev::SaveStatus::Saved);
  EXPECT_EQ(saved.file, "gallery_card2.plum");
  EXPECT_EQ(content(saved.file), writeTemplate(card).text);
  EXPECT_FALSE(dev::hasUnsavedChanges(card));
  write("gallery_card2.plum", R"(node("GalleryCard2", TextVisual{.text = "B"}))");
  EXPECT_THAT(next(), ElementsAre("gallery_card2.plum ok"));
  EXPECT_EQ(card.get<TextVisual>().text, "B");
  // Not over another template's file.
  const flecs::entity other = makeTemplate(world, "galleryCard2");
  EXPECT_EQ(dev::saveTemplate(other, {.force = true}).status, dev::SaveStatus::Failed);
}

TEST_F(TemplateWatchTest, AFolderThatIsNotThereIsNotWatched) {
  dev::watchTemplates(world, {.directory = "/nonexistent/templates", .files = {}});
  dev::watchTemplates(world, {.directory = "", .files = {}});
  EXPECT_FALSE(dev::hasUnsavedChanges(makeTemplate(world, "A")));
}

#endif

}  // namespace
