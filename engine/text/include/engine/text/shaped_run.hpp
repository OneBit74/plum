#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

namespace engine {

/// One positioned glyph of shaped text. Units are em; y is up.
struct ShapedGlyph {
  std::uint32_t glyph{};    // glyph index in the font (not a code point)
  std::uint32_t cluster{};  // byte offset of the first character this glyph came from
  float advance{};          // pen movement after the glyph
  glm::vec2 offset{0.0F};   // drawn at pen + offset
  std::uint8_t font{};      // 0: the shaped font; n: its fallback n - 1 (SlugFont::chainFont)
};

/// A line of text shaped by HarfBuzz (kerning, ligatures, marks, complex scripts): glyphs
/// in visual order plus a caret position for every character boundary, so editing code
/// can map between byte offsets and x. Inside a cluster that covers several characters
/// (a ligature such as "fi") the carets are spread evenly over the cluster's width.
/// Carets assume left-to-right text.
struct ShapedRun {
  std::vector<ShapedGlyph> glyphs;
  std::vector<std::uint32_t> boundaries;  // byte offsets of character starts, then the size
  std::vector<float> carets;              // em, one per boundary
  float width{};                          // em, sum of the advances

  /// Caret x (em) before the character at `byteOffset` (offsets inside a character count
  /// as its start; past the end gives `width`).
  [[nodiscard]] float caretAt(std::size_t byteOffset) const;
  /// The character boundary whose caret is nearest to `x` (em).
  [[nodiscard]] std::size_t offsetAt(float x) const;

  /// Fills `boundaries` and `carets` from `glyphs` for the shaped `text`.
  void computeCarets(std::string_view text);
};

}  // namespace engine
