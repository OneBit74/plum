// SPDX-License-Identifier: MPL-2.0
// The order of text in both directions against Unicode's own tests of UAX #9: an extract of them
// with every build, all of them with `tools/bidi-data.sh test`. And what the explicit controls
// mean for widths, carets and lines.
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "plum/text/slug_font_data.hpp"
#include "plum/text/text_editor.hpp"
#include "plum/text/text_layout.hpp"
#include "plum/text/utf8.hpp"

namespace {

using plum::TextDirection;

const std::filesystem::path kFonts = std::filesystem::path{PLUM_TEST_ASSETS_DIR} / "fonts";

std::vector<std::string> split(std::string_view text, char separator) {
  std::vector<std::string> parts;
  std::istringstream in{std::string{text}};
  for (std::string part; std::getline(in, part, separator);) {
    if (separator != ' ' || !part.empty()) {
      parts.push_back(part);
    }
  }
  return parts;
}

char32_t hex(std::string_view digits) {
  std::uint32_t value = 0;
  std::from_chars(digits.data(), digits.data() + digits.size(), value, 16);
  return value;
}

// One case: the levels expected, "x" for characters the algorithm leaves out, and the order of
// the others from left to right.
struct Case {
  std::u32string text;
  TextDirection direction{};
  std::optional<bool> rtl;
  std::vector<std::string> levels;
  std::vector<std::string> order;
};

class BidiConformance : public ::testing::Test {
 protected:
  void check(const Case& expected, const std::string& where) {
    std::string utf8;
    for (const char32_t c : expected.text) {
      plum::appendUtf8(utf8, c);
    }
    const auto run = font_.shape(utf8, "-liga,-calt", {}, {expected.direction});
    ++count_;
    if (expected.rtl) {
      EXPECT_EQ(run->rtl, *expected.rtl) << where;
    }
    std::string levels;
    std::string wanted;
    for (std::size_t i = 0; i < expected.levels.size(); ++i) {
      const bool leftOut = expected.levels[i] == "x";
      wanted += (leftOut ? "x" : expected.levels[i]) + " ";
      levels += (leftOut ? "x" : std::to_string(run->levels.empty() ? 0 : run->levels[i])) + " ";
    }
    EXPECT_EQ(levels, wanted) << where;
    // The glyphs stand in that order. A mark may share the glyph of its letter.
    std::vector<std::string> places(expected.text.size());
    for (std::size_t i = 0; i < expected.order.size(); ++i) {
      places[std::stoul(expected.order[i])] = expected.order[i];
    }
    std::string shown;
    std::map<std::string, bool> present;
    for (const plum::ShapedGlyph& glyph : run->glyphs) {
      const auto character = static_cast<std::size_t>(std::ranges::lower_bound(run->boundaries, glyph.cluster) - run->boundaries.begin());
      if (!places[character].empty() && !present[places[character]]) {
        present[places[character]] = true;
        shown += places[character] + " ";
      }
    }
    std::string order;
    for (const std::string& character : expected.order) {
      order += present.contains(character) ? character + " " : "";
    }
    EXPECT_EQ(shown, order) << where;
  }

  // <characters>;<0 left to right, 1 right to left, 2 by the text>;<the paragraph's level>;<levels>;<order>
  void checkCharacterTest(const std::filesystem::path& path) {
    std::ifstream file{path};
    ASSERT_TRUE(file) << path;
    std::size_t number = 0;
    for (std::string line; std::getline(file, line) && !HasFailure();) {
      ++number;
      if (line.empty() || line.starts_with('#')) {
        continue;
      }
      const std::vector<std::string> fields = split(line, ';');
      ASSERT_GE(fields.size(), 4U) << line;
      Case expected{.text = {},
                    .direction = fields[1] == "0"   ? TextDirection::LeftToRight
                                 : fields[1] == "1" ? TextDirection::RightToLeft
                                                    : TextDirection::Auto,
                    .rtl = fields[2] == "1",
                    .levels = split(fields[3], ' '),
                    .order = fields.size() > 4 ? split(fields[4], ' ') : std::vector<std::string>{}};
      for (const std::string& character : split(fields[0], ' ')) {
        expected.text += hex(character);
      }
      check(expected, path.filename().string() + ":" + std::to_string(number) + ": " + line);
    }
  }

  // Cases of bidi classes: @Levels and @Reorder lines are for the cases behind them.
  void checkClassTest(const std::filesystem::path& path) {
    static const std::map<std::string, char32_t> kExamples{
        {"L", U'a'}, {"R", 0x05D0}, {"AL", 0x0627}, {"EN", U'1'}, {"ES", U'+'}, {"ET", U'#'}, {"AN", 0x0661}, {"CS", U','}, {"NSM", 0x0300}, {"BN", 0x200B}, {"B", 0x2029}, {"S", U'\t'}, {"WS", U' '}, {"ON", U'!'}, {"LRE", 0x202A}, {"LRO", 0x202D}, {"RLE", 0x202B}, {"RLO", 0x202E}, {"PDF", 0x202C}, {"LRI", 0x2066}, {"RLI", 0x2067}, {"FSI", 0x2068}, {"PDI", 0x2069}};
    std::ifstream file{path};
    ASSERT_TRUE(file) << path;
    std::size_t number = 0;
    Case expected;
    for (std::string line; std::getline(file, line) && !HasFailure();) {
      ++number;
      if (line.starts_with("@Levels:")) {
        expected.levels = split(line.substr(line.find('\t') + 1), ' ');
      } else if (line.starts_with("@Reorder:")) {
        expected.order = split(line.substr(line.find('\t') + 1), ' ');
      } else if (!line.empty() && !line.starts_with('#') && !line.starts_with('@')) {
        const std::size_t semicolon = line.find(';');
        expected.text.clear();
        for (const std::string& name : split(line.substr(0, semicolon), ' ')) {
          expected.text += kExamples.at(name);
        }
        const std::uint32_t directions = hex(line.substr(semicolon + 2));
        for (const auto& [bit, direction] : std::array{std::pair{1U, TextDirection::Auto}, std::pair{2U, TextDirection::LeftToRight}, std::pair{4U, TextDirection::RightToLeft}}) {
          if ((directions & bit) != 0) {
            expected.direction = direction;
            check(expected, path.filename().string() + ":" + std::to_string(number) + ": " + line);
          }
        }
      }
    }
  }

  static const char* wholeTests() { return std::getenv("PLUM_BIDI_TEST_DATA"); }

  plum::SlugFont font_{plum::FontFace{kFonts / "Inter-Regular.ttf"}};
  std::size_t count_{0};
};

TEST_F(BidiConformance, AnExtractOfUnicodesTest) {
  checkCharacterTest(PLUM_TEST_UNICODE_DIR "/BidiCharacterTest.txt");
  EXPECT_GT(count_, 700U);
}

TEST_F(BidiConformance, AllOfUnicodesTests) {
  if (wholeTests() == nullptr) {
    GTEST_SKIP() << "tools/bidi-data.sh test runs it";
  }
  const std::filesystem::path data{wholeTests()};
  checkCharacterTest(data / "BidiCharacterTest.txt");
  EXPECT_GT(count_, 90000U);
  checkClassTest(data / "BidiTest.txt");
  EXPECT_GT(count_, 800000U);
}

// --- Controls in what people read and edit ---

constexpr std::string_view kRli = "\xE2\x81\xA7";
constexpr std::string_view kLri = "\xE2\x81\xA6";
constexpr std::string_view kPdi = "\xE2\x81\xA9";
constexpr std::string_view kRlo = "\xE2\x80\xAE";
constexpr std::string_view kPdf = "\xE2\x80\xAC";
constexpr std::string_view kRlm = "\xE2\x80\x8F";
constexpr std::string_view kShalom = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D";  // 4 letters, 8 bytes
constexpr std::string_view kArabic = "\xD8\xB3\xD9\x84\xD8\xA7\xD9\x85";  // joined letters

std::string join(std::initializer_list<std::string_view> parts) {
  std::string text;
  for (const std::string_view part : parts) {
    text += part;
  }
  return text;
}

class BidiControls : public ::testing::Test {
 protected:
  BidiControls() {
    font_.setFallbacks({std::make_shared<plum::SlugFont>(plum::FontFace{kFonts / "NotoSansHebrew-Regular.ttf"}),
                        std::make_shared<plum::SlugFont>(plum::FontFace{kFonts / "NotoSansArabic-Regular.ttf"})});
  }

  // The visible letters from left to right.
  std::string shown(std::string_view text, TextDirection direction = TextDirection::Auto) {
    const auto run = font_.shape(text, {}, {}, {direction});
    std::string letters;
    for (const plum::ShapedGlyph& glyph : run->glyphs) {
      if (glyph.advance > 0.0F) {
        const auto character = std::ranges::lower_bound(run->boundaries, glyph.cluster);
        letters += text.substr(*character, *(character + 1) - *character);
      }
    }
    return letters;
  }

  plum::SlugFont font_{plum::FontFace{kFonts / "Inter-Regular.ttf"}};
};

TEST_F(BidiControls, OrderWhatTheyEnclose) {
  EXPECT_EQ(shown(join({"a ", kRlo, "bcd", kPdf, " e"})), "a dcb e");
  // A name with its number at the end: isolated, the number stays with its text.
  EXPECT_EQ(shown(join({"a ", kRli, "b 1!", kPdi, " c"})), "a !b 1 c");
  EXPECT_EQ(shown(join({"a!", kRlm})), "a!");
}

TEST_F(BidiControls, TakeNoRoomInAnyFont) {
  for (const std::string_view word : {std::string_view{"fi"}, kShalom, kArabic}) {
    const float width = font_.shape(word)->width;
    for (const std::string_view control : {kRli, kLri, kPdi, kRlo, kPdf, kRlm}) {
      // Around the word and inside of it: joined letters stay joined.
      EXPECT_FLOAT_EQ(font_.shape(join({control, word}))->width, width);
      EXPECT_FLOAT_EQ(font_.shape(join({word, control}))->width, width);
    }
    const std::size_t middle = word.size() / 2;
    const std::string inside = join({word.substr(0, middle), kRlm, word.substr(middle)});
    const auto run = font_.shape(inside, {}, {}, {TextDirection::RightToLeft});
    EXPECT_FLOAT_EQ(run->advanceAt(middle), 0.0F);
    EXPECT_FLOAT_EQ(run->width, word == "fi" ? font_.shape("f")->width + font_.shape("i")->width : width);
  }
}

TEST_F(BidiControls, WrappedLinesKeepWhatWasOpenedBefore) {
  const std::string text = join({"one ", kRli, "two! three! four!", kPdi, " five"});
  const auto paragraph = font_.shape(text);
  for (float width = 40.0F; width < 220.0F; width += 9.0F) {
    for (const plum::TextLine& line : plum::wrapLines(font_, text, 20.0F, width)) {
      const std::string_view visible = plum::withoutTrailingSpaces(std::string_view{text}.substr(line.start, line.end - line.start));
      const auto run = font_.shape(visible, {}, {}, line.order());
      for (std::size_t i = 0; i + 1 < run->boundaries.size(); ++i) {
        const auto whole = std::ranges::lower_bound(paragraph->boundaries, line.start + run->boundaries[i]) - paragraph->boundaries.begin();
        const auto c = static_cast<unsigned char>(visible[run->boundaries[i]]);
        if (c < 0x80) {
          EXPECT_EQ(run->levels.empty() ? 0 : run->levels[i], paragraph->levels[static_cast<std::size_t>(whole)])
              << "at " << width << ": " << visible << ", byte " << run->boundaries[i];
        }
      }
    }
  }
}

TEST_F(BidiControls, LeftToRightTextHasNoLevels) {
  EXPECT_TRUE(font_.shape("one, two (3) é 日本 ไทย")->levels.empty());
  EXPECT_TRUE(font_.shape(join({"a", kLri, kPdi, "b"}))->levels.empty());
  EXPECT_FALSE(font_.shape(join({"a", kLri, "b", kPdi, "c"}))->levels.empty());
}

// --- Editing around them ---

TEST(BidiControlsInAnEditor, EachPressMovesByOneVisibleCharacter) {
  const std::string text = join({"a", kRli, kShalom, kPdi, "b"});
  plum::TextEditor editor{text};
  const std::size_t word = 1 + kRli.size();
  editor.moveHome(false);
  editor.moveRight(false, false);
  EXPECT_EQ(editor.caret(), 1U) << "behind the a, before the control";
  editor.moveRight(false, false);
  EXPECT_EQ(editor.caret(), word + 2) << "behind the first letter";
  editor.moveLeft(false, false);
  EXPECT_EQ(editor.caret(), word) << "inside: what is typed here runs right to left";
  editor.moveLeft(false, false);
  EXPECT_EQ(editor.caret(), 0U);
  editor.moveEnd(false);
  editor.moveLeft(false, false);
  EXPECT_EQ(editor.caret(), text.size() - 1);
  editor.moveLeft(false, true);
  EXPECT_EQ(editor.selectedText(), join({kShalom.substr(6), kPdi}));
}

TEST(BidiControlsInAnEditor, ErasingKeepsTheControlsThatStillHoldSomething) {
  // What stands behind the word must not turn around with its last letter gone.
  plum::TextEditor editor{join({"a", kRli, kShalom, kPdi, "b"})};
  editor.moveLeft(false, false);
  EXPECT_TRUE(editor.backspace());
  EXPECT_EQ(editor.text(), join({"a", kRli, kShalom.substr(0, 6), kPdi, "b"}));
  EXPECT_EQ(editor.caret(), editor.text().size() - 1);
  EXPECT_TRUE(editor.backspace());
  EXPECT_TRUE(editor.backspace());
  EXPECT_TRUE(editor.backspace());
  EXPECT_EQ(editor.text(), "ab") << "a pair around nothing goes with the last letter";
  EXPECT_EQ(editor.caret(), 1U);
  EXPECT_TRUE(editor.backspace());
  EXPECT_EQ(editor.text(), "b") << "each press erased one visible character";
  editor.undo();
  EXPECT_EQ(editor.text(), join({"a", kRli, kShalom, kPdi, "b"}));

  editor.setText(join({"a", kRlo, "b", kPdf, "c"}));
  editor.moveTo(1, false);
  EXPECT_TRUE(editor.deleteForward());
  EXPECT_EQ(editor.text(), "ac");
  EXPECT_EQ(editor.caret(), 1U);

  // Inside the pair it stays: what is typed next belongs there.
  editor.setText(join({"a", kRli, "b", kPdi, "c"}));
  editor.moveTo(1 + kRli.size() + 1, false);
  EXPECT_TRUE(editor.backspace());
  EXPECT_EQ(editor.text(), join({"a", kRli, kPdi, "c"}));
  EXPECT_TRUE(editor.insert(kShalom));
  EXPECT_EQ(editor.text(), join({"a", kRli, kShalom, kPdi, "c"}));
}

TEST(BidiControlsInAnEditor, AFieldThatLooksEmptyCanBeEmptied) {
  plum::TextEditor editor{std::string{kRlm}};
  EXPECT_TRUE(editor.backspace());
  EXPECT_EQ(editor.text(), "");
  EXPECT_FALSE(editor.backspace());
  editor.setText(join({kRlm, "a"}));
  editor.moveLeft(false, false);
  EXPECT_FALSE(editor.backspace()) << "nothing one sees stands before the caret";
  EXPECT_EQ(editor.text(), join({kRlm, "a"}));
}

}  // namespace
