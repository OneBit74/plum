// SPDX-License-Identifier: MPL-2.0
// Where text may break (Unicode's rules, kept with the shaped text), and that wrapping and
// the narrowest width layout allows agree about it.
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "plum/text/slug_font_data.hpp"
#include "plum/text/text_editor.hpp"
#include "plum/text/text_layout.hpp"
#include "test_paths.hpp"

namespace {

using namespace plum;
using Parts = std::vector<std::string>;

constexpr float kSize = 20.0F;
const std::filesystem::path kFonts = plum::testing_support::testAssets() / "fonts";

std::shared_ptr<SlugFont> load(const char* file) { return std::make_shared<SlugFont>(FontFace{kFonts / file}); }

// UTF-8 in tests: u8"..." as plain text.
std::string utf8(std::u8string_view text) { return {text.begin(), text.end()}; }
Parts utf8Parts(const std::vector<std::u8string_view>& texts) {
  Parts parts;
  for (const std::u8string_view text : texts) {
    parts.push_back(utf8(text));
  }
  return parts;
}

class LineBreakTest : public ::testing::Test {
 protected:
  LineBreakTest() { font->setFallbacks({load("NotoSansCJK-Regular.otf")}); }

  // The parts no line break falls into.
  static Parts pieces(SlugFont& in, std::u8string_view of) {
    const std::string text = utf8(of);
    Parts parts;
    std::size_t start = 0;
    for (const ShapedPiece& piece : in.shape(text)->pieces) {
      parts.push_back(text.substr(start, piece.end - start));
      start = piece.end;
    }
    return parts;
  }
  Parts pieces(std::u8string_view text) const { return pieces(*font, text); }

  Parts wrapped(std::u8string_view of, float maxWidth) const {
    const std::string text = utf8(of);
    Parts parts;
    for (const TextLine& line : wrapLines(*font, text, kSize, maxWidth)) {
      parts.push_back(text.substr(line.start, line.end - line.start));
    }
    return parts;
  }
  float width(std::u8string_view text) const { return font->shape(utf8(text))->width * kSize; }

  std::shared_ptr<SlugFont> font = load("Inter-Regular.ttf");
};

TEST_F(LineBreakTest, WordsKeepTheirPunctuationAndSpaces) {
  EXPECT_EQ(pieces(u8"Hello,  (big) world!"), utf8Parts({u8"Hello,  ", u8"(big) ", u8"world!"}));
  EXPECT_EQ(pieces(u8"well-known and/or"), utf8Parts({u8"well-", u8"known ", u8"and/", u8"or"}));
  EXPECT_EQ(pieces(u8"$10,000.50 or 25 % of 3/4"), utf8Parts({u8"$10,000.50 ", u8"or ", u8"25 ", u8"% ", u8"of ", u8"3/4"}));
  EXPECT_EQ(pieces(u8""), Parts{});
  EXPECT_EQ(pieces(u8"  x"), utf8Parts({u8"  ", u8"x"}));
}

TEST_F(LineBreakTest, HyphensThatStartAWordStayWithIt) {
  EXPECT_EQ(pieces(u8"-x or --long-flag -5"), utf8Parts({u8"-x ", u8"or ", u8"--long-", u8"flag ", u8"-5"}));
}

TEST_F(LineBreakTest, LigaturesAreNotBroken) {
  EXPECT_EQ(pieces(u8"a->b"), utf8Parts({u8"a->b"}));  // an arrow in Inter
}

TEST_F(LineBreakTest, NoBreakCharactersHoldWordsTogether) {
  EXPECT_EQ(pieces(u8"10\u00A0km far"), utf8Parts({u8"10\u00A0km ", u8"far"}));
  EXPECT_EQ(pieces(u8"well\u2011known"), utf8Parts({u8"well\u2011known"}));      // no-break hyphen
  EXPECT_EQ(pieces(u8"\u65E5\u2060\u672C"), utf8Parts({u8"\u65E5\u2060\u672C"}));  // word joiner
  EXPECT_EQ(pieces(u8"long\u200Bword"), utf8Parts({u8"long\u200B", u8"word"}));  // zero width space: may break
}

TEST_F(LineBreakTest, ChineseJapaneseAndKoreanBreakBetweenCharacters) {
  EXPECT_EQ(pieces(u8"你好，世界！"), utf8Parts({u8"你", u8"好，", u8"世", u8"界！"}));
  // No line starts with closing punctuation, a small kana or a long sound mark, none ends
  // with an opening bracket.
  EXPECT_EQ(pieces(u8"「東京」へ行った。"), utf8Parts({u8"「東", u8"京」", u8"へ", u8"行っ", u8"た。"}));
  EXPECT_EQ(pieces(u8"スーパー"), utf8Parts({u8"スー", u8"パー"}));
  EXPECT_EQ(pieces(u8"한국어 문장."), utf8Parts({u8"한", u8"국", u8"어 ", u8"문", u8"장."}));
  EXPECT_EQ(pieces(u8"日本　語"), utf8Parts({u8"日", u8"本　", u8"語"}));  // U+3000
}

TEST_F(LineBreakTest, MixedTextBreaksWhereTheScriptsMeet) {
  EXPECT_EQ(pieces(u8"PLUMは2D UIです (v1)。"),
            utf8Parts({u8"PLUM", u8"は", u8"2D ", u8"UI", u8"で", u8"す ", u8"(v1)。"}));
}

TEST_F(LineBreakTest, BreaksDoNotDependOnTheFontsGlyphs) {
  const auto plain = load("Inter-Regular.ttf");  // boxes for all of these
  for (const std::u8string_view text : {u8"「東京」へ行った。", u8"你好，世界！", u8"한국어 문장.", u8"PLUMは2D UIです"}) {
    EXPECT_EQ(pieces(*plain, text), pieces(text));
  }
}

TEST_F(LineBreakTest, MalformedTextIsWrappedToo) {
  const std::string text = "ab\xE3\x81 cd\x80\x80 \xFF";
  const auto run = font->shape(text);
  ASSERT_FALSE(run->pieces.empty());
  EXPECT_EQ(run->pieces.back().end, text.size());
  EXPECT_EQ(wrapLines(*font, text, kSize, 1.0F).back().end, text.size());
  EXPECT_EQ(wrapLines(*font, "\x80\x80", kSize, 1.0F).back().end, 2U);
}

TEST_F(LineBreakTest, LinesTakeAsManyPiecesAsFit) {
  EXPECT_EQ(wrapped(u8"「東京」へ行った。", width(u8"「東京」へ行") + 1), utf8Parts({u8"「東京」へ", u8"行った。"}));
  EXPECT_EQ(wrapped(u8"a well-known word", width(u8"a well-kn")), utf8Parts({u8"a well-", u8"known ", u8"word"}));
  EXPECT_EQ(wrapped(u8"see 日本語 text", width(u8"see 日本") + 1), utf8Parts({u8"see 日本", u8"語 text"}));
}

TEST_F(LineBreakTest, SpacesAtALinesEndHangOverIt) {
  const float room = width(u8"one") + 1;
  EXPECT_EQ(wrapped(u8"one    two", room), utf8Parts({u8"one    ", u8"two"}));
  EXPECT_EQ(wrapped(u8"one    ", room), utf8Parts({u8"one    "}));  // no line of spaces
  EXPECT_EQ(wrapped(u8"one  \n two", room), utf8Parts({u8"one  ", u8" ", u8"two"}));
  EXPECT_EQ(wrapped(u8"日本　語", width(u8"日本") + 1), utf8Parts({u8"日本　", u8"語"}));
  EXPECT_EQ(withoutTrailingSpaces("a b \t "), "a b");
  EXPECT_EQ(withoutTrailingSpaces(utf8(u8"a\u3000 ")), "a");
  EXPECT_EQ(withoutTrailingSpaces("a\xC2\xA0"), "a\xC2\xA0");  // no-break space: part of the word
  EXPECT_EQ(withoutTrailingSpaces("  "), "");
}

TEST_F(LineBreakTest, HardBreaksStayWhereTheyAre) {
  EXPECT_EQ(wrapped(u8"日本\n\n語\n", 1000.0F), utf8Parts({u8"日本", u8"", u8"語", u8""}));
  EXPECT_EQ(wrapped(u8"日本\n\n語\n", 1.0F), utf8Parts({u8"日", u8"本", u8"", u8"語", u8""}));
}

TEST_F(LineBreakTest, ASoftHyphenShowsOnlyWhereALineEnds) {
  EXPECT_FLOAT_EQ(width(u8"auto\u00ADmatic"), width(u8"auto") + width(u8"matic"));
  EXPECT_FLOAT_EQ(width(u8"auto\u00AD"), width(u8"auto-"));
  const std::string text = utf8(u8"auto\u00ADmatic");
  const auto lines = wrapLines(*font, text, kSize, width(u8"automa"));
  ASSERT_EQ(lines.size(), 2U);
  EXPECT_EQ(text.substr(0, lines[0].end), utf8(u8"auto\u00AD"));
  EXPECT_NEAR(lines[0].width, width(u8"auto-"), 0.5F);
  // Carets of the line as drawn: behind the hyphen at its end.
  EXPECT_FLOAT_EQ(caretX(*font, text.substr(0, lines[0].end), kSize, lines[0].end), width(u8"auto\u00AD"));
  // No room for the hyphen: back to an earlier place, else split as if there were none.
  EXPECT_EQ(wrapped(u8"a auto\u00ADmatic", width(u8"a auto") + 1), utf8Parts({u8"a ", u8"auto\u00AD", u8"matic"}));
  EXPECT_EQ(wrapped(u8"mmm\u00ADilil", width(u8"mmm") + 1), utf8Parts({u8"mmm\u00AD", u8"ilil"}));
}

TEST_F(LineBreakTest, OverlongWordsAreSplitBetweenWhatReadersSeeAsCharacters) {
  // An e with a combining accent is one, whatever the width.
  for (const std::string& part : wrapped(u8"ae\u0301e\u0301e\u0301b", 1.0F)) {
    EXPECT_NE(part.substr(0, 2), "\xCC\x81") << part;
  }
  EXPECT_EQ(wrapped(u8"ae\u0301b", 1.0F), utf8Parts({u8"a", u8"e\u0301", u8"b"}));
  // A family emoji (three joined), in no font here.
  EXPECT_EQ(wrapped(u8"\U0001F468\u200D\U0001F469\u200D\U0001F467x", 1.0F),
            utf8Parts({u8"\U0001F468\u200D\U0001F469\u200D\U0001F467", u8"x"}));
  // It starts on a line of its own, and what follows it stays on its last line.
  EXPECT_EQ(wrapped(u8"a mmmmmm b", width(u8"mmmm") + 1), utf8Parts({u8"a ", u8"mmmm", u8"mm b"}));
}

// Layout never makes a text narrower than narrowestWrap(): there no piece is split, and with
// less room one is. Any width: every character on one line, and no line too wide.
TEST_F(LineBreakTest, WrappingAgreesWithTheNarrowestWidth) {
  for (const std::u8string_view sample :
       {u8"The quick brown fox jumps over the lazy dog.", u8"「東京」へ行った。スーパーで買い物をした。", u8"你好，世界！PLUM是一个引擎。",
        u8"한국어 문장은 이렇게 나뉩니다.", u8"auto\u00ADmatic hy\u00ADphen\u00ADation", u8"10\u00A0km  and\n\nmore --flags ",
        u8"AVAVAV Te To. WAVE", u8"mixed 日本語 and \u05E9\u05DC\u05D5\u05DD text"}) {
    const std::string text = utf8(sample);
    std::vector<std::size_t> ends;  // of the pieces, and of the paragraphs
    for (std::size_t start = 0; start <= text.size();) {
      const std::size_t end = std::min(text.find('\n', start), text.size());
      ends.push_back(end);
      for (const ShapedPiece& piece : font->shape(std::string_view{text}.substr(start, end - start))->pieces) {
        ends.push_back(start + piece.end);
      }
      start = end + 1;
    }
    for (const float size : {11.0F, 13.7F, 20.0F, 31.3F}) {
      const auto splits = [&](float maxWidth) {
        return std::ranges::count_if(wrapLines(*font, text, size, maxWidth),
                                     [&](const TextLine& line) { return !std::ranges::contains(ends, line.end); });
      };
      const float narrowest = narrowestWrap(*font, text, size);
      EXPECT_EQ(splits(narrowest), 0) << text << " at " << size;
      if (!text.contains("\xC2\xAD")) {  // a line without room for its hyphen still ends there
        EXPECT_GT(splits(narrowest - 0.1F), 0) << text << " at " << size;
      }
      const float natural = measureText(*font, text, size).width;
      EXPECT_EQ(wrapLines(*font, text, size, natural).size(), 1U + static_cast<std::size_t>(std::ranges::count(text, '\n')));

      for (float maxWidth = size; maxWidth < natural; maxWidth += size * 0.37F) {
        std::size_t at = 0;
        for (const TextLine& line : wrapLines(*font, text, size, maxWidth)) {
          EXPECT_TRUE(line.start == at || (line.start == at + 1 && text[at] == '\n')) << text;
          at = line.end;
          const std::string_view visible = withoutTrailingSpaces(std::string_view{text}.substr(line.start, line.end - line.start));
          if (splits(maxWidth) == 0) {
            // Shaped on its own it may differ by the kerning with its neighbours.
            EXPECT_LE(font->shape(visible)->width * size, maxWidth + (0.12F * size)) << visible;
          }
        }
        EXPECT_EQ(at, text.size());
      }
    }
  }
}

TEST_F(LineBreakTest, CachedTextIsNotAnalyzedAgain) {
  const std::string text = utf8(u8"PLUMは2D UIです。 auto\u00ADmatic wrapping");
  (void)wrapLines(*font, text, kSize, 60.0F);
  font->resetShapeCacheStats();
  for (const float maxWidth : {30.0F, 60.0F, 90.0F, 0.0F}) {
    (void)wrapLines(*font, text, kSize, maxWidth);
    (void)narrowestWrap(*font, text, kSize);
  }
  EXPECT_EQ(font->shapeCacheStats().misses, 0U);
  EXPECT_EQ(font->shapeCacheStats().hits, 8U);  // one look-up a call
}

}  // namespace
