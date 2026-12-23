// SPDX-License-Identifier: MPL-2.0
// Text fields for reading by character: the runs a field's text is told in, the selection, and
// setting it for a screen reader.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

#include "access_text.hpp"
#include "accessibility_fixture.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/text/slug_font_data.hpp"
#include "text_field_parts.hpp"

namespace {

using namespace plum;
using ::testing::_;
using ::testing::Contains;
using ::testing::Each;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::Le;
using ::testing::SizeIs;

constexpr const char* kHebrew = "\u05E9\u05DC\u05D5\u05DD";  // shalom
constexpr const char* kFamily = "\U0001F468\u200D\U0001F469\u200D\U0001F467";
constexpr const char* kBullet = "\u2022";

std::shared_ptr<SlugFont> load(const char* name) {
  return std::make_shared<SlugFont>(FontFace{std::filesystem::path{PLUM_TEST_ASSETS_DIR} / "fonts" / name});
}

class AccessTextTest : public testing_support::AccessibilityTest {
 protected:
  AccessTextTest() {
    font->setFallbacks({load("NotoSansHebrew-Regular.ttf")});
    ON_CALL(renderer, font(_)).WillByDefault([this](FontId) { return font; });
    setShortcutStyle(world, ShortcutStyle::Standard);
  }
  // A field of 120 pixels inside its padding, with a reader connected.
  void makeField(const std::string& content, TextField options = {.textSize = 16}, Transform2D place = {.position = {50, 60}}) {
    options.text = content;
    field = spawn(spawn(root, place, LayoutContainer{}), LayoutItem{SizeRule::fixed(136), SizeRule::fit()}, std::move(options));
    access.connect();
    requestFocus(world, field);
    frame();
    frame();
  }
  void makeLines(const std::string& content) { makeField(content, {.multiline = true, .rows = 3}); }

  [[nodiscard]] const AccessNode& told() const { return access.tree.at(field.id()); }
  [[nodiscard]] std::vector<AccessTextRun> runs() const {
    std::vector<AccessTextRun> all;
    for (const auto& run : told().text->runs) {
      all.push_back(*run);
    }
    return all;
  }
  [[nodiscard]] std::vector<std::string> texts() const {
    std::vector<std::string> all;
    for (const AccessTextRun& run : runs()) {
      all.push_back(run.text);
    }
    return all;
  }
  void key(Key k, KeyModifiers modifiers = {}) {
    frame({KeyEvent{.key = k, .action = KeyAction::Press, .modifiers = modifiers}});
  }
  void select(AccessTextPosition anchor, AccessTextPosition focus) {
    access.actions = {{.action = AccessAction::SetTextSelection, .target = field.id(), .selection = AccessTextSelection{anchor, focus}}};
    frame();
  }
  TextFieldState& state() { return field.ensure<TextFieldState>(); }

  std::shared_ptr<SlugFont> font = load("Inter-Regular.ttf");
  flecs::entity field;
};

// What holds for every run: its characters are its text, and stand in it side by side.
void expectSound(const std::vector<AccessTextRun>& runs) {
  for (std::size_t i = 0; i < runs.size(); ++i) {
    const AccessTextRun& run = runs[i];
    SCOPED_TRACE("run " + std::to_string(i) + " \"" + run.text + "\"");
    EXPECT_EQ(std::accumulate(run.lengths.begin(), run.lengths.end(), std::size_t{0}), run.text.size());
    ASSERT_THAT(run.positions, SizeIs(run.lengths.size()));
    ASSERT_THAT(run.widths, SizeIs(run.lengths.size()));
    EXPECT_THAT(run.lengths, SizeIs(Le(255U)));
    float x = 0.0F;
    for (std::size_t c = 0; c < run.positions.size(); ++c) {
      EXPECT_NEAR(run.positions[c], x, 0.2F);
      x = run.positions[c] + run.widths[c];
    }
    EXPECT_NEAR(x, run.max.x - run.min.x, 0.2F);
    EXPECT_GT(run.max.y, run.min.y);
    EXPECT_EQ(run.startsLine, i == 0 || runs[i - 1].endsLine);
  }
  EXPECT_TRUE(runs.back().endsLine);
}

TEST_F(AccessTextTest, ALineIsARunWithItsCharactersAndWords) {
  makeField("Hello, big world");
  ASSERT_EQ(texts(), std::vector<std::string>{"Hello, big world"});
  expectSound(runs());
  const AccessTextRun run = runs().front();
  EXPECT_THAT(run.lengths, Each(1));
  EXPECT_THAT(run.wordStarts, ElementsAre(0, 7, 11));
  EXPECT_FALSE(run.rtl);
  EXPECT_THAT(told().actions, Contains(AccessAction::SetTextSelection));
  EXPECT_EQ(told().value, "Hello, big world");
  EXPECT_EQ(told().textSelection, (AccessTextSelection{{0, 16}, {0, 16}}));
}

TEST_F(AccessTextTest, VisualLinesAreRunsAndABreakIsACharacterOfItsLine) {
  makeLines("one two three four five\n\nlast\n");
  const std::vector<std::string> lines = texts();
  ASSERT_GE(lines.size(), 5U);
  expectSound(runs());
  EXPECT_EQ(std::accumulate(lines.begin(), lines.end(), std::string{}), "one two three four five\n\nlast\n");
  EXPECT_EQ(lines[lines.size() - 3], "\n");
  EXPECT_EQ(lines[lines.size() - 2], "last\n");
  EXPECT_EQ(lines.back(), "") << "where the caret stands behind the last break";
  const std::vector<AccessTextRun> all = runs();
  EXPECT_EQ(all[all.size() - 2].widths.back(), 0.0F);
  for (std::size_t i = 1; i < all.size(); ++i) {
    EXPECT_TRUE(all[i].startsLine);
    EXPECT_GT(all[i].min.y, all[i - 1].min.y);
  }
  EXPECT_EQ(told().textSelection->focus, (AccessTextPosition{all.size() - 1, 0}));
  // At the end of a line that a break ends, the caret is before the break.
  state().editor.moveTo(state().editor.text().size() - 1, false);
  frame();
  EXPECT_EQ(told().textSelection->focus, (AccessTextPosition{all.size() - 2, 4}));
}

TEST_F(AccessTextTest, AnEmptyFieldHasAnEmptyRun) {
  makeField("");
  ASSERT_THAT(runs(), SizeIs(1));
  EXPECT_THAT(runs().front().lengths, IsEmpty());
  EXPECT_TRUE(runs().front().startsLine && runs().front().endsLine);
  EXPECT_EQ(told().textSelection, AccessTextSelection{});
}

TEST_F(AccessTextTest, AccentsAndEmojiAreOneCharacter) {
  makeField(std::string{"ae\u0301"} + kFamily + "b");
  expectSound(runs());
  const AccessTextRun run = runs().front();
  EXPECT_THAT(run.lengths, ElementsAre(1, 3, 18, 1));
  // The reader puts the caret behind the family; asked about a place in it, the field's caret is
  // told as before it.
  select({0, 3}, {0, 3});
  EXPECT_EQ(state().editor.caret(), 22U);
  EXPECT_EQ(told().textSelection->focus, (AccessTextPosition{0, 3}));
}

TEST_F(AccessTextTest, RunsEndWhereTheDirectionChanges) {
  const std::string text = std::string{"ab "} + kHebrew + " cd";
  makeField(text);
  const std::vector<AccessTextRun> all = runs();
  expectSound(all);
  ASSERT_THAT(all, SizeIs(3));
  EXPECT_FALSE(all[0].rtl);
  EXPECT_TRUE(all[1].rtl);
  EXPECT_EQ(all[1].text, kHebrew);
  EXPECT_FALSE(all[2].rtl);
  EXPECT_TRUE(all[0].startsLine && !all[0].endsLine && !all[1].startsLine && !all[1].endsLine && all[2].endsLine);
  EXPECT_NEAR(all[0].max.x, all[1].min.x, 0.2F);
  EXPECT_NEAR(all[1].max.x, all[2].min.x, 0.2F);
  // Every character stands where the field draws it.
  const auto shaped = font->shape(text);
  std::size_t offset = 0;
  for (const AccessTextRun& run : all) {
    for (std::size_t c = 0; c < run.lengths.size(); ++c) {
      const float left = run.rtl ? run.max.x - run.positions[c] - run.widths[c] : run.min.x + run.positions[c];
      const auto at = static_cast<std::size_t>(std::ranges::find(shaped->boundaries, offset) - shaped->boundaries.begin());
      EXPECT_NEAR(left, shaped->lefts[at] * 16.0F, 0.2F);
      offset += run.lengths[c];
    }
  }
  // The caret in the Hebrew, both ways.
  select({1, 1}, {1, 3});
  EXPECT_EQ(state().editor.selectedText(), std::string_view{kHebrew}.substr(2, 4));
  EXPECT_EQ(told().textSelection, (AccessTextSelection{{1, 1}, {1, 3}}));
}

TEST_F(AccessTextTest, ALongLineIsSeveralRuns) {
  makeField(std::string(300, 'a') + " b");
  const std::vector<AccessTextRun> all = runs();
  expectSound(all);
  ASSERT_THAT(all, SizeIs(2));
  EXPECT_THAT(all[0].lengths, SizeIs(255));
  EXPECT_FALSE(all[0].endsLine);
  EXPECT_THAT(all[1].wordStarts, ElementsAre(46));
  EXPECT_EQ(told().textSelection->focus, (AccessTextPosition{1, 47}));
  // A full run has no room for the break behind it.
  makeField(std::string(255, 'b') + "\nc", {.multiline = false});
  expectSound(runs());
  EXPECT_EQ(texts()[1], "\n");
  EXPECT_EQ(texts()[2], "c");
}

TEST_F(AccessTextTest, OfAPasswordOnlyBulletsAreTold) {
  makeField("top \u00E9 word", {.password = true});
  const AccessTextRun run = runs().front();
  std::string bullets;
  for (int i = 0; i < 10; ++i) {
    bullets += kBullet;
  }
  EXPECT_EQ(run.text, bullets);
  EXPECT_THAT(run.wordStarts, IsEmpty());
  EXPECT_EQ(told().value, "");
  EXPECT_EQ(told().name, "");
  select({0, 4}, {0, 5});  // the é
  EXPECT_EQ(state().editor.selectedText(), "\u00E9");
}

TEST_F(AccessTextTest, TheSelectionGoesBothWaysAndToTheEndOfALineThatWraps) {
  makeLines(std::string(40, 'm'));  // wraps without a space: a line's end is the next one's start
  ASSERT_GE(texts().size(), 2U);
  const std::size_t first = texts()[0].size();
  state().editor.moveTo(1, false);
  frame();
  key(Key::End);
  EXPECT_EQ(state().editor.caret(), first);
  EXPECT_EQ(told().textSelection->focus, (AccessTextPosition{0, first}));
  key(Key::Right);
  key(Key::Left);
  EXPECT_EQ(told().textSelection->focus, (AccessTextPosition{1, 0}));

  select({0, 2}, {0, first});
  EXPECT_EQ(state().editor.anchor(), 2U);
  EXPECT_EQ(state().editor.caret(), first);
  EXPECT_EQ(told().textSelection, (AccessTextSelection{{0, 2}, {0, first}}));
  select({1, 3}, {0, 1});  // backwards
  EXPECT_EQ(state().editor.anchor(), first + 3);
  EXPECT_EQ(state().editor.caret(), 1U);
  EXPECT_EQ(told().textSelection, (AccessTextSelection{{1, 3}, {0, 1}}));
  select({9, 9}, {99, 0});  // a place that is gone: the end
  EXPECT_EQ(state().editor.caret(), 40U);
  EXPECT_FALSE(state().editor.hasSelection());
}

TEST_F(AccessTextTest, OnlyWhatChangedIsMadeAgain) {
  makeLines("first line here\nsecond\nthird\nfourth\nfifth");
  const std::shared_ptr<const AccessText> before = told().text;
  access.updates = 0;
  frame();
  EXPECT_EQ(access.lastSent, 0U);
  // Scrolling moves the text as a whole.
  const glm::vec2 top{told().textPlace[2]};
  state().editor.moveTo(0, false);
  state().revealCaret = true;
  frame();
  frame();
  EXPECT_EQ(told().text, before);
  EXPECT_GT(told().textPlace[2].y, top.y);
  // Typing in the last line: the others are the same objects.
  state().editor.moveTo(state().editor.text().size(), false);
  state().editor.insert("!");
  frame();
  frame();
  ASSERT_NE(told().text, before);
  ASSERT_EQ(told().text->runs.size(), before->runs.size());
  EXPECT_EQ(told().text->runs[0], before->runs[0]);
  EXPECT_NE(told().text->runs.back(), before->runs.back());
  EXPECT_EQ(texts().back(), "fifth!");
}

TEST_F(AccessTextTest, TheTextStandsInItsFieldATurnedOneToo) {
  makeField("abc", {}, {.position = {300, 200}, .rotation = 1.5707964F});
  const detail::FieldView f = *detail::viewField(field);
  const glm::vec2 inField{f.options.padding.x, detail::textFieldTextTop(f, f.state.fontData->data(), field.get<LayoutRect>().size)};
  const glm::vec2 expected = transformPoint(field.get<WorldTransform2D>().matrix, inField);
  const glm::vec2 told2 = transformPoint(told().textPlace, runs().front().min);
  EXPECT_NEAR(told2.x, expected.x, 0.01F);
  EXPECT_NEAR(told2.y, expected.y, 0.01F);
  // The text runs down the window: so does its end.
  const glm::vec2 end = transformPoint(told().textPlace, {runs().front().max.x, runs().front().min.y});
  EXPECT_NEAR(end.x, told2.x, 0.01F);
  EXPECT_GT(end.y, told2.y + 10.0F);
}

TEST_F(AccessTextTest, WhatAnInputMethodComposesIsInTheTextAndStays) {
  makeField("ab");
  frame({CompositionEvent{.text = "xyz", .caret = 1}});
  EXPECT_EQ(texts(), std::vector<std::string>{"abxyz"});
  EXPECT_EQ(told().textSelection, (AccessTextSelection{{0, 3}, {0, 3}}));
  select({0, 0}, {0, 1});
  EXPECT_EQ(state().composition, "xyz");
  EXPECT_EQ(state().editor.caret(), 2U);
}

TEST_F(AccessTextTest, AReaderWritesOverTheSelectionByTheFieldsRules) {
  makeField("ab 12", {.accepts = textFilters::digits});
  int changes = 0;
  field.observe<TextChanged>([&changes] { ++changes; });
  select({0, 0}, {0, 3});
  access.actions = {{.action = AccessAction::ReplaceSelectedText, .target = field.id(), .text = "9x8"}};
  frame();
  EXPECT_EQ(state().editor.text(), "9812");
  EXPECT_EQ(changes, 1);
  EXPECT_EQ(texts(), std::vector<std::string>{"9812"});
  EXPECT_EQ(told().textSelection->focus, (AccessTextPosition{0, 2}));
}

TEST_F(AccessTextTest, NothingIsMadeForAnAdapterThatTakesNoText) {
  access.wantsText = false;
  makeField("abc");
  EXPECT_EQ(told().text, nullptr);
  EXPECT_FALSE(told().textSelection.has_value());
  EXPECT_EQ(told().value, "abc");
  select({0, 0}, {0, 1});  // not offered: nobody asks
}

// A reader going through the text brings its lines into view, without moving the caret.
TEST_F(AccessTextTest, ALineOfTheTextScrollsIntoView) {
  makeLines("0\n1\n2\n3\n4\n5\n6\n7\n8\n9");
  ASSERT_THAT(runs(), SizeIs(10));
  const std::size_t caret = field.get<TextFieldState>().editor.caret();
  const auto scrollTo = [this](std::size_t run) {
    access.actions = {{.action = AccessAction::ScrollIntoView, .target = field.id(), .run = run}};
    frame();
    frame();
    const TextFieldState& state = field.get<TextFieldState>();
    const AccessTextRun line = runs()[run];
    EXPECT_GE(line.min.y, state.scroll.y - 0.5F) << "line " << run;
    EXPECT_LE(line.max.y, state.scroll.y + field.get<LayoutRect>().size.y - (2.0F * field.get<TextField>().padding.y) + 0.5F)
        << "line " << run;
    return state.scroll.y;
  };
  EXPECT_EQ(scrollTo(0), 0.0F);
  EXPECT_EQ(scrollTo(1), 0.0F) << "in view already";
  const float middle = scrollTo(5);
  EXPECT_GT(middle, 0.0F);
  EXPECT_EQ(scrollTo(4), middle) << "no further than needed";
  EXPECT_EQ(scrollTo(9), field.get<TextFieldState>().scrollRange);
  EXPECT_EQ(field.get<TextFieldState>().editor.caret(), caret);
  // Of the field as a whole and of a line that is gone nothing moves inside.
  const float before = field.get<TextFieldState>().scroll.y;
  access.actions = {{.action = AccessAction::ScrollIntoView, .target = field.id()},
                    {.action = AccessAction::ScrollIntoView, .target = field.id(), .run = 99}};
  frame();
  EXPECT_EQ(field.get<TextFieldState>().scroll.y, before);
}

}  // namespace
