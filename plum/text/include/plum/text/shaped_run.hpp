// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

namespace plum {

/// One positioned glyph of shaped text. Units are em; y is up.
struct ShapedGlyph {
  std::uint32_t glyph{};    // glyph index in the font (not a code point)
  std::uint32_t cluster{};  // byte offset of the first character this glyph came from
  float advance{};          // pen movement after the glyph
  glm::vec2 offset{0.0F};   // drawn at pen + offset
  std::uint8_t font{};      // 0: the shaped font; n: its fallback n - 1 (SlugFont::chainFont)
  bool rtl{false};          // from a right-to-left run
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
  float width{};                // em, sum of the advances
  bool rtl{false};              // paragraph direction: right to left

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
};

}  // namespace plum
