// SPDX-License-Identifier: MPL-2.0
// Words in text that is written without spaces between them: what the lists of plum/text/words
// know, where lines break with them, and moving by those words.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "plum/text/slug_font_data.hpp"
#include "plum/text/text_editor.hpp"
#include "plum/text/utf8.hpp"
#include "plum/text/word_list.hpp"

namespace {

using namespace plum;
using Parts = std::vector<std::string>;

const std::filesystem::path kFonts = std::filesystem::path{PLUM_TEST_ASSETS_DIR} / "fonts";

std::vector<unsigned char> fileOf(const std::string& language) {
  std::ifstream file{std::filesystem::path{PLUM_TEST_WORDS_DIR} / language / (language + ".words"), std::ios::binary};
  return {std::istreambuf_iterator<char>{file}, {}};
}

WordLists listOf(const std::string& language) { return {std::make_shared<const WordList>(fileOf(language))}; }

const WordLists& allLists() {
  static const WordLists lists = [] {
    WordLists all;
    for (const char* language : {"thai", "lao", "khmer", "burmese"}) {
      all.push_back(listOf(language).front());
    }
    return all;
  }();
  return lists;
}

std::string utf8(std::u8string_view text) { return {text.begin(), text.end()}; }

// "|" stands where a word starts behind another.
std::string words(std::u8string_view of, const WordLists& lists = allLists()) {
  std::string text = utf8(of);
  const std::vector<std::size_t> starts = wordStartsWithin(text, lists);
  for (auto start = starts.rbegin(); start != starts.rend(); ++start) {
    text.insert(*start, "|");
  }
  return text;
}

// Sentences of the Universal Declaration of Human Rights.
constexpr std::u8string_view kThai = u8"คนทุกคนมีสิทธิในการดำรงชีวิต เสรีภาพ และความมั่นคงแห่งตัวตน";
constexpr std::u8string_view kLao = u8"ບຸກຄົນທຸກຄົນມີສິດທີ່ຈະຕັ້ງສະມາຄົມ";
constexpr std::u8string_view kKhmer = u8"បុគ្គលម្នាក់ៗ មានសិទ្ធិរស់រានមានជីវិត";
constexpr std::u8string_view kBurmese = u8"လူတိုင်းတွင် မိမိ၏နိုင်ငံရှိ ပြည်သူ့ ဝန်ထမ်း";

TEST(WordLists, FindTheWordsOfASentence) {
  EXPECT_EQ(words(kThai), utf8(u8"คน|ทุก|คน|มี|สิทธิ|ใน|การ|ดำรง|ชีวิต เสรีภาพ และ|ความ|มั่นคง|แห่ง|ตัว|ตน"));
  EXPECT_EQ(words(kLao), utf8(u8"ບຸກຄົນ|ທຸກຄົນ|ມີ|ສິດ|ທີ່|ຈະ|ຕັ້ງ|ສະມາຄົມ"));
  EXPECT_EQ(words(kKhmer), utf8(u8"បុគ្គល|ម្នាក់ៗ មាន|សិទ្ធិ|រស់រាន|មានជីវិត"));
  EXPECT_EQ(words(kBurmese), utf8(u8"လူ|တိုင်း|တွင် မိမိ၏နိုင်ငံ|ရှိ ပြည်|သူ့ ဝန်ထမ်း"));
}

TEST(WordLists, OnlyTheirOwnLanguageAndNothingWithoutAny) {
  EXPECT_EQ(words(kThai, {}), utf8(kThai));
  EXPECT_EQ(words(kThai, listOf("khmer")), utf8(kThai));
  EXPECT_EQ(words(u8"one two, 日本語 שלום"), utf8(u8"one two, 日本語 שלום"));
  EXPECT_EQ(words(u8"PLUMใช้ภาษาไทย"), utf8(u8"PLUMใช้|ภาษา|ไทย"));
}

TEST(WordLists, WhatNoListKnowsStaysWhole) {
  // Letters that are no word, between words; and a sign of repetition stays with its word.
  EXPECT_EQ(words(u8"ภาษาฆฌฎภาษา"), utf8(u8"ภาษา|ฆฌฎ|ภาษา"));
  EXPECT_EQ(words(u8"ฆฌฎฏฐ"), utf8(u8"ฆฌฎฏฐ"));
  EXPECT_EQ(words(u8"ต่างๆภาษา"), utf8(u8"ต่างๆ|ภาษา"));
  // A single letter is no word.
  EXPECT_EQ(words(u8"ภาษาฆ"), utf8(u8"ภาษาฆ"));
}

// Wherever a text is cut off or put together, no letter is parted from what belongs to it.
TEST(WordLists, NoWordStartsWithinACharacter) {
  for (const std::u8string_view sentence : {kThai, kLao, kKhmer, kBurmese}) {
    const std::u32string text = decodeUtf8(utf8(sentence));
    for (std::size_t from = 0; from < text.size(); ++from) {
      for (std::size_t length = 1; from + length <= text.size(); length += 3) {
        const std::u32string part = text.substr(from, length) + text.substr(0, from);
        for (const std::size_t start : detail::wordStartsWithin(part, allLists())) {
          ASSERT_GT(start, 0U);
          ASSERT_LT(start, part.size());
          const char32_t c = part[start];
          const char32_t before = part[start - 1];
          const bool mark = c == 0x0E31 || (c >= 0x0E33 && c <= 0x0E3A) || (c >= 0x0E47 && c <= 0x0E4E) || c == 0x0EB1 ||
                            (c >= 0x0EB3 && c <= 0x0EBC) || (c >= 0x0EC8 && c <= 0x0ECE) || (c >= 0x17B4 && c <= 0x17D3) ||
                            (c >= 0x102B && c <= 0x103E);
          EXPECT_FALSE(mark) << std::hex << static_cast<std::uint32_t>(c);
          EXPECT_FALSE(before == 0x17D2 || before == 0x1039) << "between a letter and the one below it";
          EXPECT_FALSE((before >= 0x0E40 && before <= 0x0E44) || (before >= 0x0EC0 && before <= 0x0EC4)) << "behind a vowel written first";
        }
      }
    }
  }
}

TEST(WordLists, ADamagedFileIsRefusedOrHarmless) {
  EXPECT_THROW(WordList{{}}, std::runtime_error);
  EXPECT_THROW(WordList{std::vector<unsigned char>(100, 'x')}, std::runtime_error);
  const std::vector<unsigned char> whole = fileOf("thai");
  ASSERT_GT(whole.size(), 1000U);
  const std::u32string text = decodeUtf8(utf8(kThai));
  std::uint32_t random = 1;
  for (int i = 0; i < 300; ++i) {
    std::vector<unsigned char> damaged = whole;
    for (int k = 0; k < 40; ++k) {
      random = (random * 1664525U) + 1013904223U;
      // Behind the letters; the root's edges are at the end.
      const std::size_t at = k % 2 == 0 ? 200 + (random % (damaged.size() - 200)) : damaged.size() - 1 - (random % 300);
      damaged[at] = static_cast<unsigned char>(random >> 24U);
    }
    if (i % 3 == 0) {
      damaged.resize(damaged.size() - (random % 200));
    }
    try {
      const WordLists lists{std::make_shared<const WordList>(std::move(damaged))};
      for (const std::size_t start : detail::wordStartsWithin(text, lists)) {
        EXPECT_LT(start, text.size());
      }
    } catch (const std::runtime_error&) {
      continue;
    }
  }
}

// --- Lines ---

class WordBreakTest : public ::testing::Test {
 protected:
  WordBreakTest() { font.setFallbacks({std::make_shared<SlugFont>(FontFace{kFonts / "NotoSansThai-Regular.ttf"})}); }

  Parts pieces(std::u8string_view of) {
    const std::string text = utf8(of);
    Parts parts;
    std::size_t start = 0;
    for (const ShapedPiece& piece : font.shape(text)->pieces) {
      parts.push_back(text.substr(start, piece.end - start));
      start = piece.end;
    }
    return parts;
  }

  SlugFont font{FontFace{kFonts / "Inter-Regular.ttf"}};
};

TEST_F(WordBreakTest, LinesBreakBetweenWordsOnceAListIsThere) {
  EXPECT_EQ(pieces(u8"ภาษาไทย (ภาษาไทย) ดี"), (Parts{utf8(u8"ภาษาไทย "), utf8(u8"(ภาษาไทย) "), utf8(u8"ดี")}));
  const float widest = font.shape(utf8(kThai))->widestPiece;
  font.setWordLists(allLists());
  EXPECT_EQ(pieces(u8"คนทุกคนมีสิทธิ (ภาษา) ดี"),
            (Parts{utf8(u8"คน"), utf8(u8"ทุก"), utf8(u8"คน"), utf8(u8"มี"), utf8(u8"สิทธิ "), utf8(u8"(ภาษา) "), utf8(u8"ดี")}));
  EXPECT_LT(font.shape(utf8(kThai))->widestPiece, widest * 0.6F) << "layout can make it narrower";
  for (const TextLine& line : wrapLines(font, utf8(kThai), 20.0F, 110.0F)) {
    EXPECT_LE(line.width, 110.0F + 6.0F);  // the space at an end may hang over
  }
  font.setWordLists({});
  EXPECT_FLOAT_EQ(font.shape(utf8(kThai))->widestPiece, widest);
}

TEST_F(WordBreakTest, TheFontNeedNotHaveTheLetters) {
  font.setWordLists(allLists());
  std::string joined;
  for (const std::string& piece : pieces(kKhmer)) {
    joined += piece + "|";
  }
  EXPECT_EQ(joined, utf8(u8"បុគ្គល|ម្នាក់ៗ |មាន|សិទ្ធិ|រស់រាន|មានជីវិត|"));
}

TEST_F(WordBreakTest, AWordTooWideIsNotSplitAboveASubscript) {
  // Without lists too: a Khmer letter keeps the one below it.
  const std::string text = utf8(kKhmer);
  for (float width = 5.0F; width < 80.0F; width += 5.0F) {
    for (const TextLine& line : wrapLines(font, text, 20.0F, width)) {
      EXPECT_FALSE(std::string_view{text}.substr(0, line.end).ends_with("\xE1\x9F\x92") && line.end < text.size()) << "at " << width;
    }
  }
}

TEST_F(WordBreakTest, TheListsStayWhenTheFontIsLoadedAgain) {
  font.setWordLists(allLists());
  font.reload(FontFace{kFonts / "Inter-SemiBold.ttf"});
  EXPECT_EQ(font.wordLists().size(), 4U);
  EXPECT_EQ(pieces(u8"ทุกคน").size(), 2U);
}

// --- Editing ---

TEST(WordsInAnEditor, MovesDeletionsAndDoubleClicksTakeOneWord) {
  const std::string text = utf8(u8"say สิทธิเสรีภาพและ!");
  const std::size_t first = 4;
  const std::size_t second = first + utf8(u8"สิทธิ").size();
  const std::size_t third = second + utf8(u8"เสรีภาพ").size();
  TextEditor editor{text};
  editor.moveLeft(true, false);
  EXPECT_EQ(editor.caret(), first) << "without a list all of it is one word";
  editor.setWordLists(allLists());
  editor.moveEnd(false);
  editor.moveLeft(true, false);
  EXPECT_EQ(editor.caret(), third);
  editor.moveLeft(true, false);
  EXPECT_EQ(editor.caret(), second);
  editor.moveLeft(true, false);
  EXPECT_EQ(editor.caret(), first);
  editor.moveLeft(true, false);
  EXPECT_EQ(editor.caret(), 0U);
  editor.moveRight(true, false);
  EXPECT_EQ(editor.caret(), 3U);
  editor.moveRight(true, false);
  EXPECT_EQ(editor.caret(), second);
  editor.moveRight(true, true);
  EXPECT_EQ(editor.selectedText(), utf8(u8"เสรีภาพ"));
  editor.selectWordAt(second + 6);
  EXPECT_EQ(editor.selectedText(), utf8(u8"เสรีภาพ"));
  editor.moveTo(third, false);
  EXPECT_TRUE(editor.backspace(true));
  EXPECT_EQ(editor.text(), utf8(u8"say สิทธิและ!"));
  editor.moveTo(second, false);
  EXPECT_TRUE(editor.deleteForward(true));
  EXPECT_EQ(editor.text(), utf8(u8"say สิทธิ!"));
}

}  // namespace
