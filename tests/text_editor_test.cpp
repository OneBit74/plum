#include <gtest/gtest.h>

#include <memory>

#include "engine/text/text_editor.hpp"
#include "engine/text/text_layout.hpp"

namespace {

using engine::TextEditor;

TEST(TextEditorTest, InsertsAtTheCaretAndReplacesTheSelection) {
  TextEditor e{"helo"};
  e.moveLeft(false, false);  // between "hel" and "o"
  EXPECT_TRUE(e.insert('l'));
  EXPECT_EQ(e.text(), "hello");
  EXPECT_EQ(e.caret(), 4U);

  e.selectAll();
  EXPECT_TRUE(e.insert("bye"));
  EXPECT_EQ(e.text(), "bye");
  EXPECT_FALSE(e.hasSelection());
}

TEST(TextEditorTest, KeepsMultiByteCharactersWhole) {
  TextEditor e{"a\xC3\xA9\xE2\x82\xAC"};  // "aé€"
  e.moveLeft(false, false);
  EXPECT_EQ(e.caret(), 3U);  // before the 3-byte "€"
  e.moveLeft(false, false);
  EXPECT_EQ(e.caret(), 1U);  // before the 2-byte "é"
  EXPECT_TRUE(e.deleteForward());
  EXPECT_EQ(e.text(), "a\xE2\x82\xAC");
  e.moveEnd(false);
  EXPECT_TRUE(e.backspace());
  EXPECT_EQ(e.text(), "a");
  e.moveTo(0, false);
  e.moveTo(1, false);
  EXPECT_EQ(e.caret(), 1U);
}

TEST(TextEditorTest, MovesAndDeletesByWord) {
  TextEditor e{"hello big, world"};
  e.moveLeft(/*word=*/true, false);
  EXPECT_EQ(e.caret(), 11U);  // start of "world"
  e.moveLeft(true, false);
  EXPECT_EQ(e.caret(), 6U);  // start of "big", skipping ", "
  e.moveRight(true, false);
  EXPECT_EQ(e.caret(), 9U);  // end of "big"
  e.moveEnd(false);
  EXPECT_TRUE(e.backspace(/*word=*/true));
  EXPECT_EQ(e.text(), "hello big, ");
  e.moveHome(false);
  EXPECT_TRUE(e.deleteForward(true));
  EXPECT_EQ(e.text(), " big, ");
}

TEST(TextEditorTest, ShiftExtendsAndPlainMovesCollapse) {
  TextEditor e{"abcdef"};
  e.moveTo(2, false);
  e.moveRight(false, /*extend=*/true);
  e.moveRight(false, true);
  EXPECT_EQ(e.selectedText(), "cd");
  e.moveLeft(false, false);  // collapses to the selection start
  EXPECT_EQ(e.caret(), 2U);
  EXPECT_FALSE(e.hasSelection());

  e.moveEnd(true);
  EXPECT_EQ(e.selectedText(), "cdef");
  EXPECT_TRUE(e.backspace());
  EXPECT_EQ(e.text(), "ab");
}

TEST(TextEditorTest, SingleLineInputDropsControlCharacters) {
  TextEditor e;
  EXPECT_TRUE(e.insert("one\ntwo\tthree\x01"));
  EXPECT_EQ(e.text(), "one two three");
  EXPECT_FALSE(e.insert(U'\x07'));
}

TEST(TextEditorTest, SelectsTheWordUnderAnOffset) {
  TextEditor e{"hello big world"};
  e.selectWordAt(7);
  EXPECT_EQ(e.selectedText(), "big");
  e.selectWordAt(5);  // on the space
  EXPECT_EQ(e.selectedText(), " ");
}

TEST(TextEditorTest, EditsAtTheEdgesDoNothing) {
  TextEditor e{"x"};
  e.moveHome(false);
  EXPECT_FALSE(e.backspace());
  e.moveEnd(false);
  EXPECT_FALSE(e.deleteForward());
  EXPECT_EQ(e.text(), "x");
}

TEST(TextEditorTest, MultilineKeepsLineBreaks) {
  TextEditor e{"", /*multiline=*/true};
  EXPECT_TRUE(e.insert("a\r\nb\rc\nd\te"));
  EXPECT_EQ(e.text(), "a\nb\nc\nd e");
  EXPECT_TRUE(e.insert(U'\n'));
  EXPECT_EQ(e.text(), "a\nb\nc\nd e\n");
  e.moveLeft(false, false);
  EXPECT_TRUE(e.backspace());  // the 'e' before the newline
  EXPECT_EQ(e.text(), "a\nb\nc\nd \n");
}

class CaretPositionTest : public ::testing::Test {
 protected:
  void SetUp() override {
    font = std::make_unique<engine::SlugFont>(
        engine::FontFace{std::filesystem::path{ENGINE_TEST_ASSETS_DIR} / "fonts/Inter-Regular.ttf"},
        std::u32string_view{U"Wil"});
  }
  std::unique_ptr<engine::SlugFont> font;
};

TEST_F(CaretPositionTest, CaretXFollowsShapingAndOffsetAtXRoundsToTheNearestEdge) {
  constexpr float kSize = 20.0F;
  const auto run = font->shape("Wil");
  const float w = run->glyphs[0].advance * kSize;  // W as placed (kerning included)
  const float i = run->glyphs[1].advance * kSize;
  EXPECT_FLOAT_EQ(engine::caretX(*font, "Wil", kSize, 0), 0.0F);
  EXPECT_FLOAT_EQ(engine::caretX(*font, "Wil", kSize, 2), w + i);
  EXPECT_FLOAT_EQ(engine::caretX(*font, "Wil", kSize, 3),
                  engine::measureText(*font, "Wil", kSize).width);

  EXPECT_EQ(engine::offsetAtX(*font, "Wil", kSize, -5.0F), 0U);
  EXPECT_EQ(engine::offsetAtX(*font, "Wil", kSize, w * 0.4F), 0U);
  EXPECT_EQ(engine::offsetAtX(*font, "Wil", kSize, w * 0.6F), 1U);
  EXPECT_EQ(engine::offsetAtX(*font, "Wil", kSize, 1000.0F), 3U);
}

}  // namespace

namespace {

class WrapLinesTest : public ::testing::Test {
 protected:
  void SetUp() override {
    font = std::make_unique<engine::SlugFont>(
        engine::FontFace{std::filesystem::path{ENGINE_TEST_ASSETS_DIR} / "fonts/Inter-Regular.ttf"},
        std::u32string_view{U"abcdefghijklmnopqrstuvwxyz "});
  }
  float width(std::string_view text) { return engine::caretX(*font, text, 20.0F, text.size()); }
  std::vector<std::string> split(std::string_view text, float maxWidth) {
    std::vector<std::string> out;
    for (const auto& line : engine::wrapLines(*font, text, 20.0F, maxWidth)) {
      out.emplace_back(text.substr(line.start, line.end - line.start));
    }
    return out;
  }
  std::unique_ptr<engine::SlugFont> font;
};

TEST_F(WrapLinesTest, BreaksAtNewlinesAndKeepsEmptyLines) {
  EXPECT_EQ(split("ab\n\ncd\n", 0.0F), (std::vector<std::string>{"ab", "", "cd", ""}));
  EXPECT_EQ(split("", 0.0F), (std::vector<std::string>{""}));
}

TEST_F(WrapLinesTest, WrapsAfterTheSpacesBeforeAWordThatWouldNotFit) {
  const std::string text = "the quick brown fox";
  // Room for "the quick " but not "the quick brown".
  const float maxWidth = width("the quick bro");
  EXPECT_EQ(split(text, maxWidth), (std::vector<std::string>{"the quick ", "brown fox"}));
  const auto lines = engine::wrapLines(*font, text, 20.0F, maxWidth);
  EXPECT_FLOAT_EQ(lines[0].width, width("the quick "));
  EXPECT_EQ(lines[1].start, lines[0].end);  // soft wrap: no byte skipped
}

TEST_F(WrapLinesTest, SplitsWordsLongerThanTheLine) {
  const auto parts = split("abcdefghij", width("abcd"));
  ASSERT_GE(parts.size(), 2U);
  EXPECT_EQ(parts[0], "abcd");
  std::string joined;
  for (const auto& p : parts) {
    joined += p;
  }
  EXPECT_EQ(joined, "abcdefghij");
}

TEST_F(WrapLinesTest, LineOfPutsSoftWrapBoundariesOnTheNextLine) {
  const std::string text = "the quick brown fox";
  const auto lines = engine::wrapLines(*font, text, 20.0F, width("the quick bro"));
  EXPECT_EQ(engine::lineOf(lines, 0), 0U);
  EXPECT_EQ(engine::lineOf(lines, 4), 0U);
  EXPECT_EQ(engine::lineOf(lines, lines[1].start), 1U);
  EXPECT_EQ(engine::lineOf(lines, text.size()), 1U);
}

// --- Undo / redo and length limit ---

TEST(TextEditorHistoryTest, TypingAWordIsOneStepAndASpaceEndsIt) {
  engine::TextEditor e;
  for (const char32_t c : std::u32string_view{U"hello world"}) {
    e.insert(c);
  }
  EXPECT_TRUE(e.undo());
  EXPECT_EQ(e.text(), "hello ");
  EXPECT_TRUE(e.undo());
  EXPECT_EQ(e.text(), "");
  EXPECT_FALSE(e.undo());
  EXPECT_TRUE(e.redo());
  EXPECT_EQ(e.text(), "hello ");
  EXPECT_TRUE(e.redo());
  EXPECT_EQ(e.text(), "hello world");
  EXPECT_EQ(e.caret(), 11U);
  EXPECT_FALSE(e.redo());
}

TEST(TextEditorHistoryTest, DeletesPastesAndMovesMakeTheirOwnSteps) {
  engine::TextEditor e{"abcdef"};
  e.backspace();
  e.backspace();  // one step
  EXPECT_EQ(e.text(), "abcd");
  e.insert(std::string_view{"XYZ"});  // a paste: its own step
  e.moveLeft(false, false);
  e.insert(U'1');  // after a move: a new typing step
  e.insert(U'2');
  EXPECT_EQ(e.text(), "abcdXY12Z");
  e.undo();
  EXPECT_EQ(e.text(), "abcdXYZ");
  EXPECT_EQ(e.caret(), 6U);  // where it was before the step
  e.undo();
  EXPECT_EQ(e.text(), "abcd");
  e.undo();
  EXPECT_EQ(e.text(), "abcdef");
}

TEST(TextEditorHistoryTest, ANewEditDropsTheRedoStepsAndSetTextClearsHistory) {
  engine::TextEditor e;
  e.insert(std::string_view{"one"});
  e.undo();
  e.insert(std::string_view{"two"});
  EXPECT_FALSE(e.redo());
  e.setText("three");
  EXPECT_FALSE(e.canUndo());
}

TEST(TextEditorHistoryTest, MaxLengthTruncatesInsertsByCodePoints) {
  engine::TextEditor e;
  e.setMaxLength(4);
  e.insert(std::string_view{"a\xC3\xA9" "bcd"});  // a, e-acute, b, c, d: 5 code points
  EXPECT_EQ(e.text(), "a\xC3\xA9" "bc");
  EXPECT_FALSE(e.insert(U'x'));  // full
  e.moveTo(0, false);
  e.moveTo(3, true);              // select "a" + e-acute
  EXPECT_TRUE(e.insert(std::string_view{"XYZ"}));  // replaces 2, fits 2
  EXPECT_EQ(e.text(), "XYbc");
}

TEST(TextEditorFilterTest, OnlyAcceptedCharactersAreInserted) {
  engine::TextEditor e;
  e.setFilter(engine::textFilters::digits);
  e.insert(std::string_view{"a1b2 3"});
  EXPECT_EQ(e.text(), "123");
  EXPECT_FALSE(e.insert(U'x'));
  e.setFilter(engine::textFilters::hexDigits);
  e.insert(std::string_view{"#fF-g"});
  EXPECT_EQ(e.text(), "123#fF");
  e.setFilter({});
  e.insert(U'!');
  EXPECT_EQ(e.text(), "123#fF!");
  EXPECT_TRUE(engine::textFilters::decimal(U','));
  EXPECT_FALSE(engine::textFilters::decimal(U'e'));
}

}  // namespace
