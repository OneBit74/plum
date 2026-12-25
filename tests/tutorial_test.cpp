// SPDX-License-Identifier: MPL-2.0
// The tutorial: its reader of Markdown, that the lessons and their code agree, that the examples
// do what the lessons say, and its window.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <fruit/fruit.h>

#include "plum/assets/font_cache.hpp"
#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/links.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/themes.hpp"
#include "plum/ecs/widgets.hpp"
#include "fake_windows.hpp"
#include "guide_snippets.hpp"
#include "lessons.hpp"
#include "markdown.hpp"
#include "tutorial.hpp"
#include "ui_fixture.hpp"

namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::SizeIs;
using tutorial::Block;
using tutorial::BlockKind;
using tutorial::InlineKind;
using tutorial::InlineSpan;

const std::filesystem::path kLessons = PLUM_LESSONS_DIR;

// ---- Markdown ----------------------------------------------------------------------------

TEST(TutorialMarkdown, ReadsBlocks) {
  const tutorial::Document document = tutorial::parseLesson(
      "# Title\n\nTwo lines\nof text.\n\n- one\n- two,\n  longer\n\n1. first\n2. second\n\n> A\n> note\n\n```sh\nls\n\ncd\n```\n");
  EXPECT_THAT(document.problems, IsEmpty());
  ASSERT_THAT(document.blocks, SizeIs(8));
  EXPECT_EQ(document.title(), "Title");
  EXPECT_EQ(document.blocks[0].level, 1);
  EXPECT_EQ(document.blocks[1].text.text, "Two lines of text.");
  EXPECT_EQ(document.blocks[3].kind, BlockKind::Bullet);
  EXPECT_EQ(document.blocks[3].text.text, "two, longer");
  EXPECT_EQ(document.blocks[5].kind, BlockKind::Numbered);
  EXPECT_EQ(document.blocks[5].level, 2);
  EXPECT_EQ(document.blocks[6].kind, BlockKind::Note);
  EXPECT_EQ(document.blocks[6].text.text, "A note");
  EXPECT_EQ(document.blocks[7].code, "ls\n\ncd");
  EXPECT_EQ(document.blocks[7].language, "sh");
}

TEST(TutorialMarkdown, ReadsMarkupInText) {
  const tutorial::Document document = tutorial::parseLesson("Use `a_b`, **the `x` one** and [this](https://a.org/).");
  EXPECT_THAT(document.problems, IsEmpty());
  ASSERT_THAT(document.blocks, SizeIs(1));
  EXPECT_EQ(document.blocks[0].text.text, "Use a_b, the x one and this.");
  EXPECT_THAT(document.blocks[0].text.spans,
              ElementsAre(InlineSpan{InlineKind::Code, 4, 7}, InlineSpan{InlineKind::Strong, 9, 13}, InlineSpan{InlineKind::Code, 13, 14},
                          InlineSpan{InlineKind::Strong, 14, 18}, InlineSpan{InlineKind::Link, 23, 27, "https://a.org/"}));
}

TEST(TutorialMarkdown, ReadsMarkers) {
  const tutorial::Document document = tutorial::parseLesson(
      "<!-- guide-example: a -->\n```cpp\nx();\n```\n\n<img src=\"images/a.png\">\n<!-- /guide-example -->\n"
      "<!-- demo: b -->\n<img src=\"images/b.png\">\n<!-- /demo -->\n<!-- code: c -->\n```cpp\ny();\n```\n<!-- /code -->\nAfter\n");
  EXPECT_THAT(document.problems, IsEmpty());
  ASSERT_THAT(document.blocks, SizeIs(4));
  EXPECT_EQ(document.blocks[0].kind, BlockKind::Example);
  EXPECT_EQ(document.blocks[0].code, "x();");
  EXPECT_EQ(document.blocks[1].name, "b");
  EXPECT_EQ(document.blocks[1].code, "");
  EXPECT_EQ(document.blocks[2].kind, BlockKind::Code);
  EXPECT_EQ(document.blocks[2].name, "c");
  EXPECT_EQ(document.blocks[3].text.text, "After");
}

TEST(TutorialMarkdown, ReadsFolds) {
  const tutorial::Document document =
      tutorial::parseLesson("<details>\n<summary>The answer</summary>\n\nIt is\n42.\n</details>\n\nAfter\n");
  EXPECT_THAT(document.problems, IsEmpty());
  ASSERT_THAT(document.blocks, SizeIs(4));
  EXPECT_EQ(document.blocks[0].kind, BlockKind::Fold);
  EXPECT_EQ(document.blocks[0].text.text, "The answer");
  EXPECT_EQ(document.blocks[1].text.text, "It is 42.");
  EXPECT_EQ(document.blocks[2].kind, BlockKind::FoldEnd);
  EXPECT_EQ(document.blocks[3].text.text, "After");
  for (const char* text : {"<details>\n<summary>Open</summary>\n\nno end", "</details>", "<details>\n\nno name\n\n</details>",
                           "<details>\n<summary>Tight</summary>\ntext\n\n</details>",
                           "<details>\n<summary>A</summary>\n\n<details>\n<summary>B</summary>\n\n</details>\n\n</details>"}) {
    EXPECT_THAT(tutorial::parseLesson(text).problems, ::testing::Not(IsEmpty())) << text;
  }
}

TEST(TutorialMarkdown, ReportsWhatItDoesNotKnow) {
  for (const char* text : {"#### deep", "| a | b |", "an *emphasis*", "a `tick", "a **star", "a **[link](https://a.org/)**", "a [link]", "```\nno language\n```", "```sh\nno end",
                           "```cpp\nnotCompiled();\n```", "- a\n  - nested", "<b>html</b>", "<!-- what -->", "<!-- demo: a -->", "~~gone~~"}) {
    EXPECT_THAT(tutorial::parseLesson(text).problems, ::testing::Not(IsEmpty())) << text;
  }
  EXPECT_EQ(tutorial::parseLesson("fine\n\n| table |").problems.at(0).line, 3);
}

// ---- The lessons -------------------------------------------------------------------------

std::string readFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>{in}, {}};
}

TEST(TutorialLessons, EveryFileIsALessonInOrder) {
  std::set<std::string> files;
  for (const auto& file : std::filesystem::directory_iterator(kLessons)) {
    if (file.path().extension() == ".md") {
      files.insert(file.path().stem().string());
    }
  }
  std::vector<std::string> ids;
  for (const tutorial::Lesson& lesson : tutorial::lessons()) {
    ids.emplace_back(lesson.id);
    EXPECT_EQ(readFile(kLessons / (ids.back() + ".md")), lesson.markdown);
  }
  EXPECT_EQ(ids, (std::vector<std::string>{files.begin(), files.end()}));
}

TEST(TutorialLessons, TheTextsShowTheCodeThatIsCompiled) {
  std::map<std::string, std::string> code;
  for (const std::filesystem::path& folder : {kLessons, kLessons / "../../examples/todo"}) {
    for (const auto& file : std::filesystem::directory_iterator(folder)) {
      if (file.path().extension() == ".cpp" || file.path().extension() == ".hpp") {
        code.merge(plum::guide::extractSnippets(readFile(file.path())));
      }
    }
  }
  std::set<std::string> shown;
  for (const tutorial::Lesson& lesson : tutorial::lessons()) {
    SCOPED_TRACE(lesson.id);
    const tutorial::Document document = tutorial::parseLesson(lesson.markdown);
    for (const tutorial::Problem& problem : document.problems) {
      ADD_FAILURE() << "line " << problem.line << ": " << problem.message;
    }
    EXPECT_EQ(std::ranges::count_if(document.blocks, [](const Block& b) { return b.kind == BlockKind::Heading && b.level == 1; }), 1);
    std::set<std::string> running;
    for (const Block& block : document.blocks) {
      if (block.name.empty()) {
        continue;
      }
      SCOPED_TRACE(block.name);
      const bool demo = block.kind == BlockKind::Example && block.code.empty();
      if (!demo) {
        ASSERT_TRUE(code.contains(block.name)) << "no guide:begin marker";
        EXPECT_EQ(block.code, code.at(block.name)) << "run tutorial_images";
        shown.insert(block.name);
        // Longer lines wrap in the tutorial.
        for (const std::string& line : plum::guide::splitLines(block.code)) {
          EXPECT_LE(line.size(), 90U) << line;
        }
      }
      if (block.kind == BlockKind::Example) {
        running.insert(block.name);
        EXPECT_TRUE(std::filesystem::exists(kLessons / "images" / (block.name + ".png"))) << "run tutorial_images";
      }
    }
    std::set<std::string> built;
    for (const tutorial::Example& example : lesson.examples) {
      built.insert(example.name);
    }
    EXPECT_EQ(running, built) << "what the text shows, and what lessons/*.cpp has";
  }
  for (const auto& [name, unused] : code) {
    EXPECT_TRUE(shown.contains(name)) << name << " is in no lesson";
  }
}

// Whoever wants to try it first does not see the answer.
TEST(TutorialLessons, AnswersAreFolded) {
  for (const tutorial::Lesson& lesson : tutorial::lessons()) {
    SCOPED_TRACE(lesson.id);
    bool answers = false;
    bool folded = false;
    int folds = 0;
    for (const Block& block : tutorial::parseLesson(lesson.markdown).blocks) {
      if (block.kind == BlockKind::Heading) {
        EXPECT_TRUE(!answers || folds > 0) << "no answer under the heading";
        answers = block.text.text.starts_with("Answer");
      } else if (block.kind == BlockKind::Fold || block.kind == BlockKind::FoldEnd) {
        folded = block.kind == BlockKind::Fold;
        folds += folded ? 1 : 0;
      } else if (answers) {
        EXPECT_TRUE(folded) << block.text.text << block.code;
      }
    }
    EXPECT_TRUE(!answers || folds > 0);
  }
}

TEST(TutorialLessons, LinksLeadSomewhere) {
  for (const tutorial::Lesson& lesson : tutorial::lessons()) {
    for (const Block& block : tutorial::parseLesson(lesson.markdown).blocks) {
      for (const InlineSpan& span : block.text.spans) {
        if (span.kind == InlineKind::Link && !span.url.contains(':')) {
          EXPECT_TRUE(std::filesystem::exists(kLessons / span.url.substr(0, span.url.find('#')))) << lesson.id << ": " << span.url;
        }
      }
    }
  }
  EXPECT_EQ(tutorial::linkTarget("02-first-window.md"), "lesson:02-first-window");
  EXPECT_EQ(tutorial::linkTarget("../../docs/GUIDE.md#events"), "https://github.com/OneBit74/plum/blob/main/docs/GUIDE.md#events");
  EXPECT_EQ(tutorial::linkTarget("https://nixos.org/"), "https://nixos.org/");
}

// Texts have a size only with the real fonts.
fruit::Component<plum::IFontCache> getFonts(plum::IRenderer* renderer, plum::AssetConfig* config) {
  return fruit::createComponent().bindInstance(*renderer).bindInstance(*config).install(plum::getFontCacheComponent);
}

// ---- What the examples do ----------------------------------------------------------------

class TutorialExampleTest : public plum::testing_support::UiFixture {
 protected:
  TutorialExampleTest() {
    ON_CALL(renderer, addFont(::testing::_)).WillByDefault([this](std::shared_ptr<plum::SlugFont> font) {
      loaded.push_back(std::move(font));
      return static_cast<plum::FontId>(loaded.size() - 1);
    });
    ON_CALL(renderer, font(::testing::_)).WillByDefault([this](plum::FontId id) {
      const auto index = static_cast<std::size_t>(id);
      return index < loaded.size() ? loaded[index] : nullptr;
    });
    fonts.emplace(getFonts, static_cast<plum::IRenderer*>(&renderer), &assets);
    plum::registerFontAssets(world, *fonts->get<plum::IFontCache*>(), "fonts/Inter-Regular.ttf");
  }
  ~TutorialExampleTest() override { root.destruct(); }  // before the fonts go

  void build(const std::string& name) {
    for (const tutorial::Lesson& lesson : tutorial::lessons()) {
      for (const tutorial::Example& example : lesson.examples) {
        if (example.name == name) {
          page = plum::spawn(root, plum::LayoutContainer{.gap = 12});
          example.build(page);
          frame();
          frame();
          return;
        }
      }
    }
    FAIL() << name;
  }
  flecs::entity text(const std::string& shown) {
    flecs::entity found;
    world.each([&](flecs::entity e, const plum::TextVisual& visual) {
      if (visual.text == shown) {
        found = e;
      }
    });
    return found;
  }
  void clickText(const std::string& shown) {
    ASSERT_NE(text(shown).id(), 0U) << shown;
    click(center(text(shown)));
    frame();
  }
  // The text field of an example that has one.
  flecs::entity field() {
    flecs::entity found;
    world.each([&](flecs::entity e, const plum::TextField&) { found = e; });
    return found;
  }
  std::vector<std::shared_ptr<plum::SlugFont>> loaded;
  plum::AssetConfig assets{.root = kLessons / "../../assets"};
  std::optional<fruit::Injector<plum::IFontCache>> fonts;
  flecs::entity page;
};

TEST_F(TutorialExampleTest, EveryExampleBuilds) {
  for (const tutorial::Lesson& lesson : tutorial::lessons()) {
    for (const tutorial::Example& example : lesson.examples) {
      SCOPED_TRACE(example.name);
      build(example.name);
      EXPECT_GT(page.get<plum::LayoutRect>().size.y, 0.0F);
      EXPECT_FALSE(example.title.empty());
      page.destruct();
    }
  }
}

TEST_F(TutorialExampleTest, TheCounterCounts) {
  build("counter");
  EXPECT_NE(text("Clicked 0 times").id(), 0U);
  clickText("Click me");
  clickText("Click me");
  EXPECT_NE(text("Clicked 2 times").id(), 0U);
}

TEST_F(TutorialExampleTest, HidingTheCardHidesItsTexts) {
  build("hide-a-parent");
  const flecs::entity card = text("So am I.").parent();
  clickText("Show or hide the card");
  EXPECT_TRUE(card.has<plum::Hidden>());
  clickText("Show or hide the card");
  EXPECT_FALSE(card.has<plum::Hidden>());
}

TEST_F(TutorialExampleTest, TheTreeIsAsDrawn) {
  build("a-tree");
  const flecs::entity card = text("Delete all tasks?").parent();
  EXPECT_EQ(card.parent(), page);
  EXPECT_EQ(text("Delete").parent().parent().parent(), card);
  EXPECT_EQ(text("Delete").parent().parent(), text("Cancel").parent().parent());
}

TEST_F(TutorialExampleTest, TheSecondTextFollowsTheCounter) {
  build("second-text");
  EXPECT_NE(text("That is an even number.").id(), 0U);
  clickText("Click me");
  EXPECT_NE(text("That is an odd number.").id(), 0U);
}

TEST_F(TutorialExampleTest, TheCardIsDeletedOnce) {
  build("delete-the-card");
  const flecs::entity card = text("I am a child of the card.").parent();
  clickText("Delete the card");
  EXPECT_FALSE(card.is_alive());
  clickText("Delete the card");
}

TEST_F(TutorialExampleTest, LongTextWraps) {
  build("long-text");
  flecs::entity shown;
  world.each([&](flecs::entity e, const plum::TextVisual&) { shown = e; });
  EXPECT_FLOAT_EQ(shown.get<plum::LayoutRect>().size.x, 200.0F);
  EXPECT_GT(shown.get<plum::LayoutRect>().size.y, 2 * 15.0F);
}

// Lesson 5: the page of these examples has a corner to drag.
TEST_F(TutorialExampleTest, GrowTakesWhatIsLeft) {
  build("grow");
  const flecs::entity button = text("Add").parent();
  const flecs::entity panel = button.parent().parent();
  flecs::entity area;
  button.parent().children([&](flecs::entity e) { area = e == button ? area : e; });
  const float before = area.get<plum::LayoutRect>().size.x;
  EXPECT_FLOAT_EQ(before + 8.0F + button.get<plum::LayoutRect>().size.x, 300.0F - 2 * 12.0F);

  const glm::vec2 corner = plum::transformPoint(panel.get<plum::WorldTransform2D>().matrix, panel.get<plum::LayoutRect>().size - 4.0F);
  frame({.position = corner, .primaryDown = true});
  frame({.position = corner + glm::vec2{50, 40}, .primaryDown = true});
  frame({.position = corner + glm::vec2{50, 40}});
  frame();
  EXPECT_NEAR(area.get<plum::LayoutRect>().size.x, before + 50.0F, 1.0F);
  EXPECT_NEAR(panel.get<plum::LayoutRect>().size.y, 224.0F, 1.0F);
}

TEST_F(TutorialExampleTest, TheListFillsTheAppsFrame) {
  build("app-frame");
  const flecs::entity remove = text("Remove done").parent();
  const flecs::entity bottom = remove.parent();
  const flecs::entity panel = bottom.parent();
  const auto lowerRight = [](flecs::entity e) {
    return plum::transformPoint(e.get<plum::WorldTransform2D>().matrix, e.get<plum::LayoutRect>().size);
  };
  EXPECT_NEAR(lowerRight(remove).x, lowerRight(panel).x - 12.0F, 0.5F);
  EXPECT_NEAR(lowerRight(bottom).y, lowerRight(panel).y - 12.0F, 0.5F);
}

TEST_F(TutorialExampleTest, SharesAndTheMiddle) {
  build("two-to-one");
  std::vector<float> widths;
  world.each([&](flecs::entity e, const plum::LayoutItem& item) {
    if (item.height == plum::SizeRule::fixed(40)) {
      widths.push_back(e.get<plum::LayoutRect>().size.x);
    }
  });
  ASSERT_THAT(widths, SizeIs(2));
  EXPECT_NEAR(std::ranges::max(widths), 2 * std::ranges::min(widths), 1.0F);
  page.destruct();

  build("in-the-middle");
  const flecs::entity label = text("Nothing to do");
  EXPECT_LT(glm::distance(center(label), center(label.parent())), 1.0F);
}

TEST_F(TutorialExampleTest, ClicksChangeWhatIsClicked) {
  build("click-a-box");
  flecs::entity box;
  world.each([&](flecs::entity e, const plum::BoxVisual&) { box = e; });
  click(center(box));
  EXPECT_TRUE(box.has<plum::BorderVisual>());
  click(center(box));
  EXPECT_FALSE(box.has<plum::BorderVisual>());
  page.destruct();

  build("one-handler");
  std::vector<flecs::entity> boxes;
  world.each([&](flecs::entity e, const plum::BoxVisual&) { boxes.push_back(e); });
  ASSERT_THAT(boxes, SizeIs(3));
  click(center(boxes[1]));
  EXPECT_FLOAT_EQ(boxes[1].get<plum::BoxVisual>().color.r, 0.9F);
  EXPECT_FLOAT_EQ(boxes[0].get<plum::BoxVisual>().color.r, 0.3F);
}

TEST_F(TutorialExampleTest, HintsAndRowsGo) {
  build("hide-a-hint");
  clickText("Got it");
  EXPECT_TRUE(text("Tick a task when it is done.").has<plum::Hidden>());
  page.destruct();

  build("show-again");
  clickText("Show or hide the hint");
  EXPECT_TRUE(text("Tick a task when it is done.").has<plum::Hidden>());
  clickText("Show or hide the hint");
  EXPECT_FALSE(text("Tick a task when it is done.").has<plum::Hidden>());
  page.destruct();

  build("remove-a-row");
  const flecs::entity row = text("Water the plants").parent();
  clickText("Remove");
  EXPECT_FALSE(row.is_alive());
}

TEST_F(TutorialExampleTest, ClicksGoUpUnlessHandled) {
  build("bubbling");
  const flecs::entity card = text("The card hears me").parent().parent();
  clickText("The card does not hear me");
  EXPECT_FALSE(card.has<plum::BorderVisual>());
  clickText("The card hears me");
  EXPECT_TRUE(card.has<plum::BorderVisual>());
  const glm::vec2 besideTheButtons = plum::transformPoint(card.get<plum::WorldTransform2D>().matrix, {6, 6});
  click(besideTheButtons);
  EXPECT_FALSE(card.has<plum::BorderVisual>());
  // The answer's last claim: without Interactive only the buttons' clicks arrive.
  card.remove<plum::Interactive>();
  click(besideTheButtons);
  EXPECT_FALSE(card.has<plum::BorderVisual>());
  clickText("The card hears me");
  EXPECT_TRUE(card.has<plum::BorderVisual>());
}

TEST_F(TutorialExampleTest, ControlsShareAState) {
  build("done-state");
  flecs::entity box;
  flecs::entity toggle;
  world.each([&](flecs::entity e, const plum::Checkbox&) { box = e; });
  world.each([&](flecs::entity e, const plum::ToggleSwitch&) { toggle = e; });
  clickText("Water the plants");
  EXPECT_TRUE(toggle.get<plum::ToggleSwitch>().on);
  EXPECT_NE(text("Done").id(), 0U);
  clickText("The same task");
  EXPECT_FALSE(box.get<plum::Checkbox>().checked);
  EXPECT_NE(text("Still to do").id(), 0U);
}

TEST_F(TutorialExampleTest, TheCountAndTheButtonFollowTheTasks) {
  build("tasks-left");
  const flecs::entity again = text("Start again").parent();
  EXPECT_NE(text("1 left").id(), 0U);
  clickText("Water the plants");
  EXPECT_NE(text("Nothing to do").id(), 0U);
  clickText("Start again");
  EXPECT_NE(text("2 left").id(), 0U);
  EXPECT_TRUE(again.has<plum::Hidden>());
}

TEST_F(TutorialExampleTest, TheCounterIsSetBack) {
  build("reset-counter");
  const flecs::entity reset = text("Reset").parent();
  EXPECT_TRUE(reset.has<plum::Hidden>());
  clickText("Click me");
  EXPECT_FALSE(reset.has<plum::Hidden>());
  clickText("Reset");
  EXPECT_NE(text("Clicked 0 times").id(), 0U);
  EXPECT_TRUE(reset.has<plum::Hidden>());
}

TEST_F(TutorialExampleTest, TheSlidersTextFollows) {
  build("slider-text");
  flecs::entity slider;
  world.each([&](flecs::entity e, const plum::Slider&) { slider = e; });
  EXPECT_NE(text("Volume: 50 %").id(), 0U);
  slider.ensure<plum::Slider>().value = 80.0F;
  slider.modified<plum::Slider>();
  frame();
  EXPECT_NE(text("Volume: 80 %").id(), 0U);
}

TEST_F(TutorialExampleTest, FieldsAreTypedInto) {
  build("a-field");
  EXPECT_NE(text("Who are you?").id(), 0U);
  click(center(field()));
  type(U"Ada");
  frame();
  EXPECT_NE(text("Hello, Ada").id(), 0U);
  page.destruct();

  build("characters-left");
  click(center(field()));
  type(U"Ada");
  frame();
  EXPECT_NE(text("17 left").id(), 0U);
}

TEST_F(TutorialExampleTest, TasksAreAddedWithEnterAndTheButton) {
  build("add-a-task");
  click(center(field()));
  type(U"One");
  press(plum::Key::Enter);
  frame();
  EXPECT_NE(text("Added: One").id(), 0U);
  EXPECT_EQ(field().get<plum::TextField>().text, "");
  EXPECT_EQ(field().get<plum::TextField>().placeholder, "What needs to be done?");
  type(U"Two");
  clickText("Add");
  EXPECT_NE(text("Added: Two").id(), 0U);
}

TEST_F(TutorialExampleTest, FieldsAreEmptied) {
  build("escape-clears");
  click(center(field()));
  press(plum::Key::Escape);
  frame();
  EXPECT_EQ(field().get<plum::TextField>().text, "");
  page.destruct();

  build("focus-again");
  clickText("Clear");
  EXPECT_EQ(field().get<plum::TextField>().text, "");
  type(U"New");
  EXPECT_EQ(field().get<plum::TextField>().text, "New");
}

TEST_F(TutorialExampleTest, RowsFollowTheList) {
  build("a-list");
  clickText("Add a task");
  EXPECT_NE(text("Task number 3").id(), 0U);
  page.destruct();

  build("rows-that-change");
  EXPECT_NE(text("2 left").id(), 0U);
  clickText("Water the plants");
  EXPECT_NE(text("1 left").id(), 0U);
  const flecs::entity row = text("Call Ada").parent().parent();
  row.children([&](flecs::entity part) {
    if (!part.has<plum::Checkbox>() && part.has<plum::Interactive>()) {
      click(center(part));
    }
  });
  frame();
  EXPECT_EQ(text("Call Ada").id(), 0U);
  EXPECT_NE(text("Pay the rent").id(), 0U);
  EXPECT_NE(text("Nothing to do").id() + text("0 left").id(), 0U);
}

// "They are moved, not made again."
TEST_F(TutorialExampleTest, SortedRowsAreMoved) {
  build("sort-tasks");
  const flecs::entity plants = text("Water the plants");
  const flecs::entity ada = text("Call Ada");
  EXPECT_LT(center(plants).y, center(ada).y);
  clickText("Sort by title");
  EXPECT_EQ(text("Water the plants"), plants);
  EXPECT_EQ(text("Call Ada"), ada);
  EXPECT_GT(center(plants).y, center(ada).y);
}

TEST_F(TutorialExampleTest, LongListsScroll) {
  build("scrolling");
  const flecs::entity list = text("Task number 1").parent();
  EXPECT_FLOAT_EQ(list.get<plum::LayoutRect>().size.y, 170.0F);
  frame({.position = center(list), .wheel = {0, -2}}, {}, 1.0F);
  frame({.position = center(list)}, {}, 1.1F);  // it scrolls smoothly, which takes time
  EXPECT_GT(list.get<plum::ScrollState>().offset.y, 0.0F);
}

TEST_F(TutorialExampleTest, ThemesAreSwitched) {
  build("switch-theme");
  clickText("Light");
  EXPECT_EQ(plum::currentTheme(world), "Light");
  clickText("Dark");
  EXPECT_EQ(plum::currentTheme(world), "Dark");
  page.destruct();
  build("own-theme");
  clickText("Into the forest");
  EXPECT_EQ(plum::currentTheme(world), "Forest");
  page.destruct();
  build("round-theme");
  clickText("Make it round");
  EXPECT_FLOAT_EQ(plum::themeOf(world).controlRadius, 14.0F);
}

TEST_F(TutorialExampleTest, TheFinishedAppRuns) {
  build("finished-todo");
  EXPECT_NE(text("1 task left").id(), 0U);
  click(center(field()));
  type(U"Water the plants");
  press(plum::Key::Enter);
  frame();
  EXPECT_NE(text("2 tasks left").id(), 0U);
}

// Lesson 13.
TEST_F(TutorialExampleTest, TheAppStartsWithWhatWasSaved) {
  build("saved-tasks");
  EXPECT_NE(text("(nothing yet)").id(), 0U);  // the first tasks are not saved until something changes
  click(center(field()));
  type(U"Water the plants");
  press(plum::Key::Enter);
  frame();
  clickText("Learn PLUM");
  frame();
  EXPECT_NE(text("tasks=1 x Learn PLUM\\n2 - Water the plants\\n").id(), 0U);
  const flecs::entity before = text("Water the plants");
  clickText("Close it and start it again");
  frame();
  EXPECT_FALSE(before.is_alive());
  EXPECT_NE(text("Water the plants").id(), 0U);
  EXPECT_NE(text("1 task left").id(), 0U);
  page.destruct();

  build("saved-switch");
  EXPECT_EQ(plum::currentTheme(world), "Dark");
  clickText("Light theme");
  EXPECT_EQ(plum::currentTheme(world), "Light");
}

// Lesson 14.
TEST_F(TutorialExampleTest, StepsAreUndoneAndRedone) {
  build("undo-counter");
  for (const char* button : {"Click me", "Click me", "Click me", "Undo", "Undo"}) {
    clickText(button);
  }
  EXPECT_NE(text("Clicked 1 times").id(), 0U);
  clickText("Redo");
  EXPECT_NE(text("Clicked 2 times").id(), 0U);
  clickText("Click me");
  clickText("Redo");  // a new step replaced the ones taken back
  EXPECT_NE(text("Clicked 3 times").id(), 0U);
  page.destruct();

  build("redo-button");
  const flecs::entity redo = text("Redo add").parent();
  clickText("Redo add");
  EXPECT_TRUE(redo.has<plum::Hidden>());
}

TEST_F(TutorialExampleTest, EveryChangeOfTheTasksIsUndone) {
  build("undo-todo");
  const flecs::entity undo = text("Undo ").parent();
  EXPECT_TRUE(undo.has<plum::Hidden>());
  const auto undone = [&](const std::string& button) {
    clickText(button);
    EXPECT_NE(text("Learn PLUM").id(), 0U);
    EXPECT_NE(text("Water the plants").id(), 0U);
    EXPECT_NE(text("Call Ada").id(), 0U);
    EXPECT_NE(text("2 tasks left").id(), 0U);
    EXPECT_TRUE(undo.has<plum::Hidden>());
  };
  clickText("Remove");
  EXPECT_FALSE(undo.has<plum::Hidden>());
  undone("Undo remove");
  clickText("Call Ada");
  EXPECT_NE(text("1 task left").id(), 0U);
  undone("Undo tick");
  const float place = center(text("Remove done").parent()).x;
  clickText("Remove done");
  EXPECT_EQ(text("Water the plants").id(), 0U);
  undone("Undo remove done");
  EXPECT_FLOAT_EQ(center(text("Remove done").parent()).x, place);
  click(center(field()));
  type(U"Pay the rent");
  press(plum::Key::Enter);
  frame();
  EXPECT_NE(text("3 tasks left").id(), 0U);
  undone("Undo add");
}

// "It gets the keys first while the cursor is in it."
TEST_F(TutorialExampleTest, TheFieldHasItsOwnUndo) {
  plum::setShortcutStyle(world, plum::ShortcutStyle::Standard);
  build("undo-todo");
  const plum::KeyModifiers ctrl{.control = true};
  clickText("Call Ada");
  EXPECT_NE(text("1 task left").id(), 0U);
  click(center(field()));
  type(U"word");
  press(plum::Key::Z, ctrl);
  frame();
  EXPECT_EQ(field().get<plum::TextField>().text, "");
  EXPECT_NE(text("1 task left").id(), 0U);
  click({790, 590});  // beside the field
  press(plum::Key::Z, ctrl);
  frame();
  EXPECT_NE(text("2 tasks left").id(), 0U);
  press(plum::Key::Y, ctrl);
  frame();
  EXPECT_NE(text("1 task left").id(), 0U);
}

TEST_F(TutorialExampleTest, ADragIsOneStep) {
  build("undo-slider");
  flecs::entity slider;
  world.each([&](flecs::entity e, const plum::Slider&) { slider = e; });
  const auto value = [&] { return slider.get<plum::Slider>().value; };
  const auto drag = [&](float to) {
    const glm::vec2 from = center(slider);
    for (int i = 0; i <= 4; ++i) {
      frame({.position = from + glm::vec2{to * static_cast<float>(i) / 4.0F, 0}, .primaryDown = true});
    }
    frame({.position = from + glm::vec2{to, 0}});
    frame();
  };
  drag(60.0F);
  const float first = value();
  EXPECT_GT(first, 60.0F);
  drag(-60.0F);
  EXPECT_LT(value(), 40.0F);
  clickText("Undo");
  EXPECT_FLOAT_EQ(value(), first);
  clickText("Undo");
  EXPECT_FLOAT_EQ(value(), 50.0F);
}

// ---- The window --------------------------------------------------------------------------

class TutorialTest : public TutorialExampleTest {
 protected:
  static constexpr int kSecond = 1;
  static constexpr int kThird = 2;

  void start(glm::vec2 size = {1100, 700}) {
    ON_CALL(renderer, viewportSize()).WillByDefault(::testing::Return(size));
    ui.setSettings(&settings);
    window.emplace(root, tutorial::Services{&clipboard, &settings, &address});
    window->setWindowSize(size);
    frame();
    frame();
  }
  // The title of the lesson that is shown.
  std::string title() {
    std::string found;
    world.each([&](flecs::entity e, const plum::Accessible& a) {
      if (a.role == plum::AccessRole::Heading && found.empty()) {
        found = e.get<plum::TextVisual>().text;
      }
    });
    return found;
  }
  flecs::entity scroller() {
    flecs::entity found;
    world.each([&](flecs::entity e, const plum::ScrollContainer&, const plum::Persist& kept) {
      if (kept.key.starts_with("tutorial/read/")) {
        found = e;
      }
    });
    return found;
  }
  void scrollTo(float y) {
    scroller().ensure<plum::ScrollState>().offset.y = y;
    frame();
    frame();
  }

  plum::testing_support::FakeClipboard clipboard;
  plum::testing_support::FakePageAddress address;
  plum::SettingsStore settings;
  std::optional<tutorial::Tutorial> window;
};

TEST_F(TutorialTest, StartsWithTheFirstLessonAndGoesOn) {
  start();
  EXPECT_EQ(title(), "What a UI is");
  EXPECT_EQ(address.fragment(), "01-what-a-ui-is");
  clickText("2.  Your first window");
  EXPECT_EQ(title(), "Your first window");
  EXPECT_EQ(address.fragment(), "02-first-window");
  scrollTo(1e6F);
  clickText("Next lesson \u2192");
  EXPECT_EQ(title(), "Entities and components");
  EXPECT_EQ(scroller().get<plum::ScrollState>().offset.y, 0.0F);
  scrollTo(1e6F);
  clickText("\u2190 Previous");
  EXPECT_EQ(title(), "Your first window");
  window->go(static_cast<int>(tutorial::lessons().size()) - 1);
  frame();
  frame();
  EXPECT_EQ(title(), "Undo");
  EXPECT_EQ(text("Next lesson \u2192").id(), 0U);  // the last one
}

TEST_F(TutorialTest, TheAddressNamesTheLesson) {
  address.history = {"03-entities-and-components"};
  settings.set("tutorial/lesson", std::string{"02-first-window"});
  start();
  EXPECT_EQ(window->current(), kThird);
  clickText("1.  What a UI is");
  address.goBack();
  frame();
  EXPECT_EQ(title(), "Entities and components");
  address.changed("no-such-lesson");
  frame();
  EXPECT_EQ(window->current(), kThird);
}

TEST_F(TutorialTest, ContinuesWhereTheReaderStopped) {
  start();
  window->go(kSecond);
  frame();
  frame();
  scrollTo(300.0F);
  window.reset();
  root.children([](flecs::entity e) { e.destruct(); });
  address.history = {""};
  start();
  EXPECT_EQ(window->current(), kSecond);
  EXPECT_FLOAT_EQ(scroller().get<plum::ScrollState>().offset.y, 300.0F);
}

// A page of code fields scrolls as a whole; none of them is cut to a line.
TEST_F(TutorialTest, CodeIsShownWhole) {
  start();
  window->go(kSecond);
  frame();
  frame();
  std::vector<flecs::entity> folds;
  world.each([&](flecs::entity e, const plum::Accessible& a) {
    if (a.name.starts_with("Show: ")) {
      folds.push_back(e);
    }
  });
  EXPECT_THAT(folds, SizeIs(4));
  for (const flecs::entity fold : folds) {
    scrollTo(scroller().get<plum::ScrollState>().offset.y + center(fold).y - 200.0F);
    click(center(fold));
    frame();
  }
  int fields = 0;
  world.each([&](flecs::entity e, const plum::TextField& field) {
    if (field.readOnly) {
      ++fields;
      const auto lines = static_cast<float>(1 + std::ranges::count(field.text, '\n'));
      EXPECT_GE(e.get<plum::LayoutRect>().size.y, lines * field.textSize) << field.text;
    }
  });
  EXPECT_EQ(fields, 6);
}

TEST_F(TutorialTest, AnswersFoldOut) {
  start();
  const flecs::entity name = text("A second text");
  ASSERT_NE(name.id(), 0U);
  const flecs::entity button = name.parent();
  flecs::entity answer;  // below the button
  button.parent().children([&](flecs::entity part) { answer = part; });
  ASSERT_NE(answer, button);
  const auto shown = [&] { return !answer.has<plum::Hidden>(); };
  EXPECT_FALSE(shown());
  EXPECT_EQ(button.get<plum::Accessible>().name, "Show: A second text");
  scrollTo(center(button).y - 200.0F);
  const float closed = scroller().get<plum::ScrollState>().content.y;
  click(center(button));
  frame();
  EXPECT_TRUE(shown());
  EXPECT_EQ(button.get<plum::Accessible>().name, "Hide: A second text");
  EXPECT_GT(scroller().get<plum::ScrollState>().content.y, closed + 200.0F);
  press(plum::Key::Enter);  // the click gave it the focus
  frame();
  EXPECT_FALSE(shown());
}

TEST_F(TutorialTest, CodeIsCopied) {
  start();
  window->go(kThird);
  frame();
  frame();
  flecs::entity copy;
  world.each([&](flecs::entity e, const plum::TextVisual& shown) {
    if (shown.text == "Copy" && e.has<plum::LayoutRect>() && (copy.id() == 0 || center(e).y < center(copy).y)) {
      copy = e;
    }
  });
  scrollTo(center(copy).y - 200.0F);
  click(center(copy));
  frame();
  EXPECT_EQ(copy.get<plum::TextVisual>().text, "Copied");
  EXPECT_TRUE(clipboard.text.starts_with("plum::spawn(page,")) << clipboard.text;
}

TEST_F(TutorialTest, LinksBetweenLessonsStayInside) {
  start();
  text("In the next lesson you open a window of your own.").children([](flecs::entity part) {
    if (part.has<plum::Link>()) {
      plum::Click click{};
      plum::detail::sendClick(part, click);
    }
  });
  frame();
  frame();
  EXPECT_EQ(title(), "Your first window");
}

TEST_F(TutorialTest, NarrowWindowsHaveAMenu) {
  start({420, 800});
  flecs::entity menu;
  world.each([&](flecs::entity e, const plum::Dropdown&) { menu = e; });
  EXPECT_FALSE(menu.parent().has<plum::Hidden>());
  EXPECT_TRUE(text("Learn PLUM").parent().parent().has<plum::Hidden>());
  EXPECT_LE(scroller().get<plum::LayoutRect>().size.x, 420.0F);
  world.each([](flecs::entity e, const plum::TextVisual& shown) {
    if (shown.wrap && e.has<plum::LayoutRect>()) {
      EXPECT_LE(e.get<plum::LayoutRect>().size.x, 420.0F) << shown.text;
    }
  });
  EXPECT_EQ(menu.get<plum::Dropdown>().selected, 0);
  click(center(menu));
  frame();
  frame();
  clickText("2. Your first window");
  EXPECT_EQ(title(), "Your first window");
  window->setWindowSize({1100, 800});
  frame();
  EXPECT_TRUE(menu.parent().has<plum::Hidden>());
}

// Lesson 10's examples change the theme of the whole window, until the reader goes on.
TEST_F(TutorialTest, AnExamplesThemeEndsWithItsLesson) {
  start();
  window->go(9);
  frame();
  frame();
  EXPECT_EQ(title(), "Themes");
  plum::useTheme(world, "Forest");
  EXPECT_EQ(plum::currentTheme(world), "Forest");
  window->go(kThird);
  frame();
  frame();
  EXPECT_EQ(plum::currentTheme(world), "Dark");
}

TEST_F(TutorialTest, TheThemeIsKept) {
  start();
  clickText("Light theme");
  EXPECT_EQ(world.get<plum::Themes>().used, "Light");
  EXPECT_EQ(settings.get<bool>("tutorial/light"), true);
}

}  // namespace
