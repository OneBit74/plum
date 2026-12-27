// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "plum/text/word_list.hpp"

namespace plum {

class SlugFont;

/// Another font for the bytes [begin, end) of a text. The font is not kept alive.
struct FontRange {
  std::uint32_t begin{};
  std::uint32_t end{};
  SlugFont* font{};
};

/// The parts of `fonts` in the bytes [start, end) of the text, counted from `start`.
[[nodiscard]] std::vector<FontRange> fontsWithin(std::span<const FontRange> fonts, std::size_t start, std::size_t end);

/// The direction of a paragraph (a text up to its next '\n'): the side its lines start on, and
/// the order of its left-to-right and right-to-left parts. Auto: that of its first letter with
/// one, left to right without any.
enum class TextDirection : std::uint8_t {
  Auto,
  LeftToRight,
  RightToLeft,
};

/// How the characters of one line are ordered for display.
struct LineOrder {
  TextDirection direction{TextDirection::Auto};
  /// For a line of a wrapped paragraph: the bidi levels of its characters in the paragraph
  /// (TextLine::levels), as many or more. `direction` is the paragraph's then, not Auto. Empty: the
  /// line is ordered as a paragraph of its own.
  std::span<const std::uint8_t> levels{};
};

/// One positioned glyph of shaped text. Units are em; y is up.
struct ShapedGlyph {
  std::uint32_t glyph{};    // glyph index in the font (not a code point)
  std::uint32_t cluster{};  // byte offset of the first character this glyph came from
  float advance{};          // pen movement after the glyph
  glm::vec2 offset{0.0F};   // drawn at pen + offset
  std::uint8_t font{};      // 0: the shaped font, else a fallback or a range's (SlugFont::glyphFont)
  bool rtl{false};          // from a right-to-left run
};

/// A part of a shaped line that is not broken by wrapping: a word with the spaces behind it,
/// a Chinese or Japanese character with the punctuation that belongs to it...
struct ShapedPiece {
  std::uint32_t end{};  // byte offset behind it: where the next piece starts
  float width{};        // em, all of it
  float body{};         // em, without the spaces at its end, which may hang over a line's end
  float hyphen{};       // em, added when a line ends at the soft hyphen (U+00AD) it ends with
};

/// A line of text shaped by HarfBuzz (kerning, ligatures, marks, complex scripts) and
/// ordered for display by the bidi algorithm (right-to-left runs, numbers inside them):
/// glyphs in visual order, plus per character its caret, width and left edge, so editing
/// code can map between byte offsets and x. Inside a cluster that covers several
/// characters (a ligature such as "fi") they share the cluster's width evenly.
struct ShapedRun {
  std::vector<ShapedGlyph> glyphs;        // visual order, left to right
  std::vector<std::uint32_t> boundaries;  // byte offsets of character starts, then the size
  std::vector<float> carets;    // em, per boundary: the character's leading edge (left in
                                // left-to-right runs, right in right-to-left ones); the last
                                // one is the last character's trailing edge
  std::vector<float> advances;  // em, per boundary: the character's width (0 for the end)
  std::vector<float> lefts;     // em, per boundary: the character's left edge
  std::vector<ShapedPiece> pieces;  // in text order; lines break between them (Unicode's
                                    // line breaking rules, UAX #14)
  std::vector<bool> characterStarts;  // per boundary: not inside what readers see as one
                                      // character (accents, emoji sequences)
  float widestPiece{};          // em, the narrowest width that splits no piece
  float width{};                // em, sum of the advances
  bool rtl{false};              // paragraph direction: right to left
  std::vector<std::uint8_t> levels;  // per character: its bidi level (odd: right to left);
                                     // empty when all are 0, as in left-to-right text

  /// Caret x (em) before the character at `byteOffset` (offsets inside a character count
  /// as its start; past the end gives the end caret).
  [[nodiscard]] float caretAt(std::size_t byteOffset) const;
  /// Width (em) of the character starting at `byteOffset` (0 at the end).
  [[nodiscard]] float advanceAt(std::size_t byteOffset) const;
  /// The character boundary whose caret is nearest to `x` (em).
  [[nodiscard]] std::size_t offsetAt(float x) const;
  /// Visual x ranges (em, left to right, merged) covered by the characters of the byte
  /// range [from, to): one range in plain text, several across direction changes.
  [[nodiscard]] std::vector<glm::vec2> spans(std::size_t from, std::size_t to) const;

  /// Fills boundaries, carets, advances and lefts from `glyphs` for the shaped `text`.
  void computeCarets(std::string_view text);
  /// Then: fills pieces, characterStarts and widestPiece. `hyphen`: a hyphen's width (em).
  /// `words`: for text without spaces between words, which breaks between those of the lists.
  void computePieces(std::string_view text, float hyphen, const WordLists& words = {});
};

/// `line` without the spaces at its end that a line may break behind (also the wide one of
/// Chinese and Japanese, U+3000, but no no-break spaces).
[[nodiscard]] std::string_view withoutTrailingSpaces(std::string_view line);

}  // namespace plum
