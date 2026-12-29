// SPDX-License-Identifier: MPL-2.0
// The tutorial: its reader of Markdown, that the lessons and their code agree, that the examples
// do what the lessons say, and its window.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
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
#include "plum/assets/image_cache.hpp"
#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/links.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/template_file.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/themes.hpp"
#include "plum/ecs/widgets.hpp"
#include "fake_windows.hpp"
#include "find.hpp"
#include "guide_snippets.hpp"
#include "lessons.hpp"
#include "lessons/app_templates.hpp"
#include "markdown.hpp"
#include "test_image_cache.hpp"
#include "tutorial.hpp"
#include "ui_fixture.hpp"
#include "test_paths.hpp"

namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::SizeIs;
using tutorial::Block;
using tutorial::BlockKind;
using tutorial::InlineKind;
using tutorial::InlineSpan;

const std::filesystem::path kLessons = plum::testing_support::tutorialLessons();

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
  for (const std::filesystem::path& folder : {kLessons, kLessons / "first_templates", kLessons / "../../examples/todo", kLessons / "../../examples/tasks", kLessons / "../../examples/tasks/templates"}) {
    for (const auto& file : std::filesystem::directory_iterator(folder)) {
      if (file.path().extension() == ".cpp" || file.path().extension() == ".hpp") {
        code.merge(plum::guide::extractSnippets(readFile(file.path())));
      } else if (file.path().extension() == ".plum") {
        std::string text = readFile(file.path());
        text.pop_back();
        code[file.path().stem().string()] = std::move(text);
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
    images.emplace(plum::testing_support::getTestImageCacheComponent, static_cast<plum::IRenderer*>(&renderer), &assets);
    plum::registerImageAssets(world, *images->get<plum::IImageCache*>());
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
  void wait(int frames) {  // 60 a second
    for (int i = 0; i < frames; ++i) {
      uiSeconds += 1.0F / 60.0F;
      frame();
    }
  }
  // The text field of an example that has one.
  flecs::entity field() {
    flecs::entity found;
    world.each([&](flecs::entity e, const plum::TextField&) { found = e; });
    return found;
  }
  std::vector<std::shared_ptr<plum::SlugFont>> loaded;
  plum::AssetConfig assets{.root = kLessons / "../../assets", .imagesInBackground = false};
  std::optional<fruit::Injector<plum::IFontCache>> fonts;
  std::optional<fruit::Injector<plum::IImageCache>> images;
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

TEST_F(TutorialExampleTest, ImagesAreShownInTheSizeTheLayoutSays) {
  build("an-image");
  flecs::entity image;
  const auto find = [&] { world.each([&](flecs::entity e, const plum::ImageVisual&) { image = e; }); };
  find();
  EXPECT_FALSE(image.get<plum::ImageVisual>().image.isMissing());
  EXPECT_EQ(image.get<plum::ImageVisual>().image.size(), glm::uvec2(256, 256));
  EXPECT_EQ(image.get<plum::LayoutRect>().size, glm::vec2(96, 96));
  page.destruct();
  build("squashed");
  find();
  EXPECT_EQ(image.get<plum::LayoutRect>().size, glm::vec2(160, 60));
  page.destruct();
  build("missing-image");
  find();
  EXPECT_TRUE(image.get<plum::ImageVisual>().image.isMissing());
  page.destruct();
  // Without a size: the file's, but as wide as a column that stretches it.
  const flecs::entity column = plum::spawn(root, plum::LayoutContainer{.align = plum::LayoutAlign::Stretch},
                                           plum::LayoutItem{.width = plum::SizeRule::fixed(500)});
  image = plum::spawn(column, plum::ImageVisual{.path = "images/plum.png"});
  frame();
  EXPECT_EQ(image.get<plum::LayoutRect>().size, glm::vec2(500, 256));
  // A LayoutItem makes it no smaller than its size.
  image = plum::spawn(plum::spawn(root, plum::LayoutContainer{}), plum::ImageVisual{.path = "images/plum.png", .size = {96, 96}}, plum::LayoutItem{plum::SizeRule::fixed(40), plum::SizeRule::fixed(40)});
  frame();
  EXPECT_EQ(image.get<plum::LayoutRect>().size, glm::vec2(96, 96));
}

TEST_F(TutorialExampleTest, APictureIsPressedLikeAButton) {
  build("image-button");
  press(plum::Key::Tab);
  press(plum::Key::Enter);
  frame();
  EXPECT_NE(text("Eaten: 1").id(), 0U);
}

// ---- Part two, from lesson 16 on: the app of examples/tasks ------------------------------

TEST_F(TutorialExampleTest, CardsAreBundles) {
  build("cards");
  EXPECT_FLOAT_EQ(text("A card").parent().get<plum::LayoutRect>().size.x, 220.0F);
  const flecs::entity wide = text("A wider card").parent();
  EXPECT_FLOAT_EQ(wide.get<plum::LayoutRect>().size.x, 320.0F);
  EXPECT_FLOAT_EQ(wide.get<plum::LayoutContainer>().padding.x, 16.0F);  // what is not named stays
  page.destruct();
  build("card-function-use");
  EXPECT_EQ(text("Today").parent(), text("Water the plants").parent());
  page.destruct();
  build("hint-use");
  EXPECT_FLOAT_EQ(text("Tick a task when it is done.").get<plum::TextVisual>().size, 13.0F);
  page.destruct();
  build("urgent-card-use");
  const flecs::entity urgent = text("Pay the rent").parent();
  EXPECT_TRUE(urgent.has<plum::BorderVisual>());
  EXPECT_EQ(urgent.get<plum::Themed>().border, plum::ThemeColor::Danger);
  EXPECT_EQ(urgent.get<plum::Themed>().box, plum::ThemeColor::Surface);
}

TEST_F(TutorialExampleTest, InstancesFollowTheirTemplate) {
  build("a-template");
  const flecs::entity tag = text("home").parent();
  clickText("Paint the template");
  EXPECT_EQ(tag.get<plum::Themed>().box, plum::ThemeColor::Accent);
  EXPECT_EQ(text("garden").parent().get<plum::Themed>().box, plum::ThemeColor::Accent);
  EXPECT_NE(text("work").id(), 0U);  // values of their own stay
  // The answers: a new child reaches them too, and they outlive the template.
  const flecs::entity templ = plum::findTemplate(world, "Tag");
  plum::spawn(templ, plum::LayoutItem{plum::SizeRule::fixed(6), plum::SizeRule::fixed(6)}, plum::surface(plum::ThemeColor::Danger));
  plum::templateChanged(templ);
  frame();
  frame();
  int children = 0;
  tag.children([&](flecs::entity) { ++children; });
  EXPECT_EQ(children, 2);
  templ.destruct();
  frame();
  EXPECT_NE(text("home").id(), 0U);
  EXPECT_GT(tag.get<plum::LayoutRect>().size.x, 0.0F);
}

TEST_F(TutorialExampleTest, AVariantFollowsInWhatItDoesNotSay) {
  build("a-variant");
  std::vector<flecs::entity> labels;
  world.each([&](flecs::entity e, const plum::TextVisual& shown) {
    if (shown.text == "Call Ada") {
      labels.push_back(e.parent());
    }
  });
  ASSERT_THAT(labels, SizeIs(2));
  const auto themed = [&](std::size_t i) { return labels[i].get<plum::Themed>(); };
  EXPECT_EQ(themed(0).radius, plum::ThemeRadius::Round);
  EXPECT_EQ(themed(1).radius, plum::ThemeRadius::Round);
  clickText("Make the corners square");
  EXPECT_EQ(themed(0).radius, plum::ThemeRadius::Control);
  EXPECT_EQ(themed(1).radius, plum::ThemeRadius::Control);
  EXPECT_EQ((std::set{themed(0).box, themed(1).box}), (std::set{std::optional{plum::ThemeColor::Raised}, std::optional{plum::ThemeColor::Danger}}));
}

TEST_F(TutorialExampleTest, AnInstanceKeepsItsOwnValue) {
  build("own-value");
  int followed = 0;
  int kept = 0;
  clickText("Change the template");
  world.each([&](flecs::entity e, const plum::TextVisual& shown) {
    if (shown.text == "A note") {
      const auto color = e.parent().get<plum::Themed>().box;
      followed += color == plum::ThemeColor::Danger ? 1 : 0;
      kept += color == plum::ThemeColor::Accent ? 1 : 0;
    }
  });
  EXPECT_EQ(followed, 1);
  EXPECT_EQ(kept, 1);
}

TEST_F(TutorialExampleTest, EachStepperHasItsOwnNumber) {
  build("steppers");
  clickText("+");  // of one of the two
  clickText("+");
  EXPECT_NE(text("2").id(), 0U);
  EXPECT_NE(text("0").id(), 0U);
  clickText("-");
  EXPECT_NE(text("1").id(), 0U);
}

TEST_F(TutorialExampleTest, AnOptionalPartMayBeMissing) {
  build("optional-part");
  const flecs::entity counter = text("Reset").parent().parent();
  click(center(plum::part(counter, "more")));
  frame();
  EXPECT_NE(text("1").id(), 0U);
  clickText("Reset");
  EXPECT_EQ(text("1").id(), 0U);
}

TEST_F(TutorialExampleTest, ATemplateFileIsEditedLive) {
  build("live-template");
  const auto edit = [&](const std::string& from, const std::string& to) {
    std::string file = field().get<plum::TextField>().text;
    ASSERT_NE(file.find(from), std::string::npos);
    file.replace(file.find(from), from.size(), to);
    field().ensure<plum::TextField>().text = file;
    field().modified<plum::TextField>();
    frame();
    click(center(field()));
    press(plum::Key::End);
    type(U" ");  // the edit a person makes: TextChanged comes from the keyboard
    frame();
    frame();
  };
  edit("Change me", "Changed");
  EXPECT_NE(text("Changed").id(), 0U);
  edit("LayoutContainer{", "LayoutContainr{");
  bool said = false;
  world.each([&](const plum::TextVisual& shown) { said = said || shown.text.starts_with("Line 3: "); });
  EXPECT_TRUE(said);
  EXPECT_NE(text("Changed").id(), 0U);  // the last good one
  edit("LayoutContainr{", "LayoutContainer{");
  said = false;
  world.each([&](const plum::TextVisual& shown) { said = said || shown.text.starts_with("Line "); });
  EXPECT_FALSE(said);
}

// Lessons 17 and 18 make the app's templates in code, lesson 19 turns them into files that
// "say the same", before it gives them a new look.
TEST_F(TutorialExampleTest, TheFirstTemplateFilesSayWhatTheCodeSaid) {
  struct NoParts {};
  plum::behavior<NoParts>(world, "add-bar", [](flecs::entity, const NoParts&) {});
  tutorial::app::makeTemplates(world);
  tutorial::app::makeAddBar(world);
  const flecs::entity both = plum::spawn(root, plum::LayoutContainer{});
  const flecs::entity codeRow = plum::instantiate(both, plum::findTemplate(world, "TaskRow"));
  const flecs::entity codeBar = plum::instantiate(both, plum::findTemplate(world, "AddBar"));
  plum::findTemplate(world, "TaskRow").destruct();
  plum::findTemplate(world, "AddBar").destruct();
  const auto fromFile = [&](const char* name) {
    const auto made = plum::readTemplate(world, readFile(kLessons / "first_templates" / name));
    EXPECT_TRUE(made) << made.error().message;
    return plum::instantiate(both, *made);
  };
  const flecs::entity fileRow = fromFile("first_task_row.plum");
  const flecs::entity fileBar = fromFile("first_add_bar.plum");
  frame();
  frame();
  const auto same = [](this const auto& self, flecs::entity a, flecs::entity b) -> void {
    ASSERT_EQ(a.has<plum::LayoutRect>(), b.has<plum::LayoutRect>());
    if (a.has<plum::LayoutRect>()) {
      EXPECT_EQ(a.get<plum::LayoutRect>().size, b.get<plum::LayoutRect>().size);
    }
    ASSERT_EQ(a.has<plum::Themed>(), b.has<plum::Themed>());
    if (a.has<plum::Themed>()) {
      const plum::Themed& at = a.get<plum::Themed>();
      const plum::Themed& bt = b.get<plum::Themed>();
      EXPECT_EQ(at.box, bt.box);
      EXPECT_EQ(at.text, bt.text);
      EXPECT_EQ(at.radius, bt.radius);
      EXPECT_EQ(at.interactive, bt.interactive);
    }
    EXPECT_EQ(a.has<plum::Focusable>(), b.has<plum::Focusable>());
    EXPECT_EQ(a.has<plum::Interactive>(), b.has<plum::Interactive>());
    EXPECT_EQ(a.has<plum::Button>(), b.has<plum::Button>());
    std::vector<flecs::entity> as;
    std::vector<flecs::entity> bs;
    a.children([&](flecs::entity e) { as.push_back(e); });
    b.children([&](flecs::entity e) { bs.push_back(e); });
    ASSERT_EQ(as.size(), bs.size());
    for (std::size_t i = 0; i < as.size(); ++i) {
      self(as[i], bs[i]);
    }
  };
  same(codeRow, fileRow);
  same(codeBar, fileBar);
  // And the text in the button is what the program reads its name from.
  EXPECT_EQ(plum::part(fileRow, "remove").get<plum::Button>().label.get<plum::TextVisual>().text, "Remove");
}

// Lesson 19: other files, another look, and the app goes on.
TEST_F(TutorialExampleTest, TheNewLookComesFromTheFilesAlone) {
  build("new-look");
  wait(30);
  const auto row = [&] { return text("Water the plants").parent().parent(); };
  const flecs::entity before = row();
  const float card = before.get<plum::LayoutRect>().size.y;
  EXPECT_TRUE(before.has<plum::BoxVisual>());
  clickText("The new files");
  wait(2);
  EXPECT_EQ(row(), before);  // the same row
  EXPECT_FALSE(before.has<plum::BoxVisual>());
  EXPECT_LT(before.get<plum::LayoutRect>().size.y, card);
  EXPECT_NE(text("2 tasks left").id(), 0U);

  clickText("The new files");
  wait(2);
  EXPECT_TRUE(before.has<plum::BoxVisual>());
  EXPECT_FLOAT_EQ(before.get<plum::LayoutRect>().size.y, card);
  click(center(field()));
  type(U"Pay the rent");
  press(plum::Key::Enter);
  wait(30);
  EXPECT_NE(text("3 tasks left").id(), 0U);  // once: the behavior does not listen twice
  EXPECT_FLOAT_EQ(text("Pay the rent").parent().parent().get<plum::LayoutRect>().size.y, card);

  // Another lesson shows the app as it is, also after this one was left with the first files.
  clickText("The new files");
  wait(2);
  page.destruct();
  build("animated-todo");
  wait(30);
  EXPECT_FLOAT_EQ(text("Pay the rent").parent().parent().get<plum::LayoutRect>().size.y, card);
}

// The start of part two shows its end.
TEST_F(TutorialExampleTest, PartTwoStartsWithTheFinishedApp) {
  build("finished-tasks");
  wait(30);
  EXPECT_NE(text("2 tasks left").id(), 0U);
  clickText("Undo tick");
  wait(2);
  EXPECT_NE(text("3 tasks left").id(), 0U);
}

TEST_F(TutorialExampleTest, RowsCloseBeforeTheyGo) {
  build("animated-todo");
  wait(60);
  const flecs::entity row = text("Pay the rent").parent().parent();
  EXPECT_FLOAT_EQ(row.get<plum::Transform2D>().scale.y, 1.0F);
  const flecs::entity remove = plum::part(row, "remove");
  click(center(remove));
  EXPECT_NE(text("3 tasks left").id(), 0U);
  EXPECT_TRUE(row.is_alive());
  wait(3);
  EXPECT_LT(row.get<plum::Transform2D>().scale.y, 1.0F);
  plum::Click again{};
  plum::detail::sendClick(remove, again);  // the answer: a second click removes nothing more
  wait(60);
  EXPECT_FALSE(row.is_alive());
  EXPECT_NE(text("2 tasks left").id(), 0U);
  clickText("Undo remove");
  frame();
  EXPECT_NE(text("Pay the rent").id(), 0U);
  EXPECT_LT(text("Pay the rent").parent().parent().get<plum::Transform2D>().scale.y, 1.0F);  // opens
  wait(60);
  EXPECT_NE(text("3 tasks left").id(), 0U);
}

TEST_F(TutorialExampleTest, ATweenGoesAndATransitionFollows) {
  build("a-tween");
  const flecs::entity button = text("Pop").parent();
  flecs::entity box;
  page.children([&](flecs::entity e) { box = e == button ? box : e; });
  clickText("Pop");
  float largest = 0.0F;
  for (int i = 0; i < 60; ++i) {
    wait(1);
    largest = std::max(largest, box.get<plum::Transform2D>().scale.x);
  }
  EXPECT_GT(largest, 1.0F);  // outBack goes a little too far
  EXPECT_FLOAT_EQ(box.get<plum::Transform2D>().scale.x, 1.0F);
  page.destruct();

  build("a-transition");
  const flecs::entity change = text("Change").parent();
  page.children([&](flecs::entity e) { box = e == change ? box : e; });
  const float green = box.get<plum::BoxVisual>().color.r;
  clickText("Change");
  wait(3);
  const float between = box.get<plum::BoxVisual>().color.r;
  EXPECT_GT(between, green);
  EXPECT_LT(between, 0.8F);
  wait(60);
  EXPECT_NEAR(box.get<plum::BoxVisual>().color.r, 0.8F, 0.001F);
}

TEST_F(TutorialExampleTest, AScreenReaderIsToldNames) {
  build("read-aloud");
  wait(30);
  clickText("What does a screen reader get?");
  frame();
  std::string told;
  world.each([&](const plum::TextVisual& shown) {
    if (shown.text.contains('\n')) {
      told = shown.text;
    }
  });
  for (const char* line : {"TextInput \"New task\"", "Button \"Add\"", "CheckBox \"Water the plants\"", "Button \"Remove Water the plants\"",
                           "Button \"Remove Call Ada\"", "2 tasks left"}) {
    EXPECT_TRUE(told.contains(line)) << line << " in\n"
                                     << told;
  }
}

TEST_F(TutorialExampleTest, AShapeIsPressedWithTheKeyboard) {
  build("own-button");
  press(plum::Key::Tab);
  press(plum::Key::Enter);
  press(plum::Key::Space);
  frame();
  EXPECT_NE(text("Chosen 2 times").id(), 0U);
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
  EXPECT_EQ(title(), "Shipping it");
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

// No title is cut off, however wide the reader makes the list; the width is kept.
TEST_F(TutorialTest, TheListIsMadeWiderAndNarrower) {
  start();
  const auto divider = [&] {
    flecs::entity found;
    world.each([&](flecs::entity e, const plum::SplitDivider&) { found = e; });
    return found;
  };
  const auto left = [](flecs::entity e) { return plum::transformPoint(e.get<plum::WorldTransform2D>().matrix, {0, 0}).x; };
  const auto dragBy = [&](float x) {
    const glm::vec2 from = center(divider());
    for (int i = 0; i <= 4; ++i) {
      frame({.position = from + glm::vec2{x * static_cast<float>(i) / 4.0F, 0}, .primaryDown = true});
    }
    frame({.position = from + glm::vec2{x, 0}});
    frame();
  };
  const auto fits = [&] {
    for (std::size_t i = 0; i < tutorial::lessons().size(); ++i) {
      const flecs::entity title = text(std::to_string(i + 1) + ".  " + tutorial::parseLesson(tutorial::lessons()[i].markdown).title());
      ASSERT_NE(title.id(), 0U);
      EXPECT_LE(left(title) + title.get<plum::LayoutRect>().size.x, left(divider())) << title.get<plum::TextVisual>().text;
    }
  };
  const flecs::entity longest = text("19.  Template files and the Inspector");
  const float line = longest.get<plum::LayoutRect>().size.y;
  EXPECT_FLOAT_EQ(line, text("14.  Undo").get<plum::LayoutRect>().size.y);  // on one line at first
  fits();
  const float before = left(divider());
  dragBy(80);
  EXPECT_NEAR(left(divider()), before + 80, 1);
  dragBy(-180);
  EXPECT_NEAR(left(divider()), before - 100, 1);
  EXPECT_GT(longest.get<plum::LayoutRect>().size.y, line * 1.5F);  // two lines now
  fits();
  window.reset();
  root.children([](flecs::entity e) { e.destruct(); });
  start();
  EXPECT_NEAR(left(divider()), before - 100, 1);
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

// ---- Finding -----------------------------------------------------------------------------

TEST(TutorialFind, FindsWordsInAllLessonsInOrder) {
  const tutorial::LessonTexts texts;
  EXPECT_THAT(texts.find(""), IsEmpty());
  EXPECT_THAT(texts.find("no lesson says this"), IsEmpty());
  const std::vector<tutorial::Match> found = texts.find("BUTTON");
  EXPECT_EQ(found, texts.find("button"));
  EXPECT_TRUE(std::ranges::is_sorted(found));
  EXPECT_NE(found.front().lesson, found.back().lesson);
  for (const tutorial::Match& match : found) {
    const auto blocks = tutorial::parseLesson(tutorial::lessons()[static_cast<std::size_t>(match.lesson)].markdown).blocks;
    std::string words = tutorial::blockText(blocks[static_cast<std::size_t>(match.block)]).substr(match.begin, match.end - match.begin);
    std::ranges::transform(words, words.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    ASSERT_EQ(words, "button");
  }
}

TEST(TutorialFind, TheNearestMatchGoesRoundTheEnds) {
  const std::vector<tutorial::Match> matches{{.lesson = 1, .block = 2, .begin = 3, .end = 5}, {.lesson = 1, .block = 4, .begin = 0, .end = 2}, {.lesson = 3, .block = 0, .begin = 0, .end = 2}};
  EXPECT_EQ(tutorial::nearestMatch({}, {}), std::nullopt);
  EXPECT_EQ(tutorial::nearestMatch(matches, {.lesson = 1}), 0);
  EXPECT_EQ(tutorial::nearestMatch(matches, {.lesson = 2}), 2);
  EXPECT_EQ(tutorial::nearestMatch(matches, {.lesson = 4}), 0);
  EXPECT_EQ(tutorial::nearestMatch(matches, {.lesson = 2}, true), 1);
  EXPECT_EQ(tutorial::nearestMatch(matches, {.lesson = 0}, true), 2);
  EXPECT_THAT(tutorial::matchesIn(matches, 1), SizeIs(2));
  EXPECT_THAT(tutorial::matchesIn(matches, 1, 4), SizeIs(1));
  EXPECT_THAT(tutorial::matchesIn(matches, 2), IsEmpty());
}

class TutorialFindTest : public TutorialTest {
 protected:
  static constexpr plum::KeyModifiers kCommand{.control = true};

  void find(const std::u32string& words) {
    plum::setShortcutStyle(world, plum::ShortcutStyle::Standard);
    press(plum::Key::F, kCommand);
    settle();
    type(words);
    settle();
  }
  // Until what was asked for is laid out and scrolled to (smoothly, so time has to pass).
  void settle() {
    for (int i = 0; i < 8; ++i) {
      uiSeconds += 0.25F;
      frame();
    }
  }
  void enter(plum::KeyModifiers modifiers = {}) {
    press(plum::Key::Enter, modifiers);
    settle();
  }
  flecs::entity named(const std::string& name) {
    flecs::entity found;
    world.each([&](flecs::entity e, const plum::Accessible& a) {
      if (a.name == name && !(e.has<plum::Button>() && !e.has<plum::Interactive>())) {
        found = e;
      }
    });
    return found;
  }
  // The bar's text field.
  flecs::entity words() {
    flecs::entity found;
    world.each([&](flecs::entity e, const plum::TextField& field) {
      if (field.placeholder == "Find in all lessons") {
        found = e;
      }
    });
    return found;
  }
  // The text whose match is underlined, and that part of it.
  struct Shown {
    flecs::entity text;
    std::string words;
    float top{};  // in the window
  };
  std::optional<Shown> shown() {
    std::optional<Shown> found;
    const auto look = [&](flecs::entity e, const std::string& text, const std::vector<plum::TextSpan>& spans) {
      for (const plum::TextSpan& span : spans) {
        if (span.underline && span.color && span.url.empty()) {
          EXPECT_FALSE(found) << "two are current";
          float top = 0.0F;
          if (const auto areas = plum::textAreas(e, span.begin, span.end); !areas.empty()) {
            top = areas.front().min.y;
          } else {  // code, one line per line in a window this wide
            const auto line = static_cast<float>(std::count(text.begin(), text.begin() + span.begin, '\n'));
            const auto lines = static_cast<float>(1 + std::ranges::count(text, '\n'));
            top = e.get<plum::LayoutRect>().size.y * line / lines;
          }
          found = Shown{e, text.substr(span.begin, span.end - span.begin),
                        plum::transformPoint(e.get<plum::WorldTransform2D>().matrix, {0.0F, top}).y};
        }
      }
    };
    world.each([&](flecs::entity e, const plum::TextVisual& text) { look(e, text.text, text.spans); });
    world.each([&](flecs::entity e, const plum::TextField& field) { look(e, field.text, field.spans); });
    return found;
  }
};

TEST_F(TutorialFindTest, CtrlFOpensTheBarAndEscapeClosesIt) {
  start();
  EXPECT_TRUE(words().parent().has<plum::Hidden>());
  find(U"window");
  EXPECT_FALSE(words().parent().has<plum::Hidden>());
  EXPECT_EQ(words().get<plum::TextField>().text, "window");
  ASSERT_TRUE(shown());
  EXPECT_EQ(shown()->words, "window");
  press(plum::Key::Escape);
  settle();
  EXPECT_TRUE(words().parent().has<plum::Hidden>());
  EXPECT_FALSE(shown());
  EXPECT_NE(text("2.  Your first window").id(), 0U);  // no number behind it any more
  // The words are still there, selected: typing replaces them, and Escape closes at once.
  find(U"box");
  EXPECT_EQ(words().get<plum::TextField>().text, "box");
  press(plum::Key::F, kCommand);
  settle();
  press(plum::Key::Escape);
  settle();
  EXPECT_TRUE(words().parent().has<plum::Hidden>());
}

TEST_F(TutorialFindTest, EnterGoesThroughAllLessonsAndIntoView) {
  start({1100, 700});
  find(U"spawn(");
  const auto matches = tutorial::LessonTexts{}.find("spawn(");
  ASSERT_GT(matches.size(), 20U);
  std::set<int> lessons;
  for (std::size_t i = 0; i < matches.size(); ++i) {
    if (i > 0 || matches.front().lesson != 0) {
      enter();
    }
    EXPECT_EQ(window->current(), matches[i].lesson);
    lessons.insert(window->current());
    const auto now = shown();
    ASSERT_TRUE(now) << i;
    EXPECT_EQ(now->words, "spawn(");
    // Below the bar, above the window's end.
    EXPECT_GT(now->top, 40.0F) << i;
    EXPECT_LT(now->top, 690.0F) << i;
    EXPECT_NE(text(std::to_string(i + 1) + " of " + std::to_string(matches.size())).id(), 0U);
  }
  EXPECT_GT(lessons.size(), 5U);
  enter();  // round the end, and back
  EXPECT_EQ(window->current(), matches.front().lesson);
  enter({.shift = true});
  EXPECT_EQ(window->current(), matches.back().lesson);
}

TEST_F(TutorialFindTest, TypingStaysInTheLesson) {
  start();
  find(U"BGFX_NOT_HERE");
  EXPECT_NE(text("Not found").id(), 0U);
  enter();  // nothing to go to
  EXPECT_EQ(window->current(), 0);
  press(plum::Key::F, kCommand);
  settle();
  type(U"undostack");
  settle();
  EXPECT_EQ(window->current(), 0);
  EXPECT_FALSE(shown());
  enter();
  EXPECT_NE(window->current(), 0);
  EXPECT_TRUE(shown());
  // The lesson before is in the browser's history.
  address.goBack();
  settle();
  EXPECT_EQ(window->current(), 0);
  EXPECT_FALSE(shown());
}

TEST_F(TutorialFindTest, AFoldOpensForAMatchInIt) {
  start();
  const auto blocks = tutorial::parseLesson(tutorial::lessons()[0].markdown).blocks;
  const auto fold = std::ranges::find(blocks, BlockKind::Fold, &Block::kind);
  ASSERT_NE(fold, blocks.end());
  ASSERT_NE(named("Show: " + fold->text.text).id(), 0U);
  const std::string inside = tutorial::blockText(*(fold + 1));
  find(std::u32string(inside.begin(), inside.end()));
  EXPECT_NE(named("Hide: " + fold->text.text).id(), 0U);
  ASSERT_TRUE(shown());
  EXPECT_LT(shown()->top, 690.0F);
}

TEST_F(TutorialFindTest, TheListSaysHowManyAndAClickStartsThere) {
  start();
  find(U"window");
  const auto matches = tutorial::LessonTexts{}.find("window");
  const std::string second = "2.  Your first window  (" + std::to_string(tutorial::matchesIn(matches, 1).size()) + ")";
  clickText(second);
  settle();
  EXPECT_EQ(window->current(), kSecond);
  EXPECT_FALSE(shown());
  click(center(named("Next match")));
  settle();
  EXPECT_EQ(window->current(), kSecond);
  ASSERT_TRUE(shown());
  click(center(named("Previous match")));
  settle();
  EXPECT_EQ(window->current(), 0);
  click(center(named("Close the find bar")));
  settle();
  EXPECT_FALSE(shown());
}

TEST_F(TutorialFindTest, ANarrowWindowHasAButtonForIt) {
  start({390, 780});
  clickText("Find");
  settle();
  type(U"undostack");
  settle();
  enter();
  ASSERT_TRUE(shown());
  EXPECT_LT(shown()->top, 770.0F);
  const flecs::entity close = named("Close the find bar");
  EXPECT_LT(center(close).x, 385.0F);
}

}  // namespace
