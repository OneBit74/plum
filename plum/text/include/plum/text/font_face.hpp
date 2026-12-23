// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>

#include "plum/text/glyph_outline.hpp"

namespace plum {

/// Vertical metrics in em (font units / unitsPerEm), y up from the baseline.
struct FontMetrics {
  float unitsPerEm{};  // font units, not em
  float ascender{};
  float descender{};   // negative below the baseline
  float lineGap{};
  float capHeight{};   // from the OS/2 table; 0 if the font does not provide it
  float xHeight{};     // from the OS/2 table, else measured from "x"; 0 without either
};

/// An outline font loaded with FreeType (TrueType and CFF/OpenType). Unhinted, unscaled.
/// FreeType stays out of this header so users of the class do not depend on it.
class FontFace {
 public:
  /// Throws std::runtime_error if the file cannot be loaded.
  explicit FontFace(const std::filesystem::path& path);
  ~FontFace();

  FontFace(FontFace&&) noexcept;
  FontFace& operator=(FontFace&&) noexcept;
  FontFace(const FontFace&) = delete;
  FontFace& operator=(const FontFace&) = delete;

  [[nodiscard]] const FontMetrics& metrics() const;

  /// The font file's bytes (FreeType reads from them; so does the shaper).
  [[nodiscard]] std::span<const unsigned char> fileData() const;

  /// Glyph index for a Unicode code point; 0 (.notdef) if the font has no glyph for it.
  [[nodiscard]] std::uint32_t glyphIndex(char32_t codepoint) const;

  /// Outline with cubics converted to quadratics. Glyphs without an outline (spaces,
  /// bitmap-only glyphs) return no contours. Throws std::runtime_error on load errors.
  [[nodiscard]] GlyphOutline loadGlyph(std::uint32_t glyphIndex) const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace plum
