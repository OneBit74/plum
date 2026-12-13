#include <gtest/gtest.h>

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

class CaretPositionTest : public ::testing::Test {
 protected:
  void SetUp() override {
    font = engine::buildSlugFontData(
        engine::FontFace{std::filesystem::path{ENGINE_TEST_ASSETS_DIR} / "fonts/Inter-Regular.ttf"},
        std::u32string_view{U"Wil"});
  }
  engine::SlugFontData font;
};

TEST_F(CaretPositionTest, CaretXSumsAdvancesAndOffsetAtXRoundsToTheNearestEdge) {
  constexpr float kSize = 20.0F;
  const float w = font.find(U'W')->advance * kSize;
  const float i = font.find(U'i')->advance * kSize;
  EXPECT_FLOAT_EQ(engine::caretX(font, "Wil", kSize, 0), 0.0F);
  EXPECT_FLOAT_EQ(engine::caretX(font, "Wil", kSize, 2), w + i);
  EXPECT_FLOAT_EQ(engine::caretX(font, "Wil", kSize, 3),
                  engine::measureText(font, U"Wil", kSize).width);

  EXPECT_EQ(engine::offsetAtX(font, "Wil", kSize, -5.0F), 0U);
  EXPECT_EQ(engine::offsetAtX(font, "Wil", kSize, w * 0.4F), 0U);
  EXPECT_EQ(engine::offsetAtX(font, "Wil", kSize, w * 0.6F), 1U);
  EXPECT_EQ(engine::offsetAtX(font, "Wil", kSize, 1000.0F), 3U);
}

}  // namespace
