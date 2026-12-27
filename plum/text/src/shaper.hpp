// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "plum/text/shaped_run.hpp"

struct hb_font_t;
struct hb_buffer_t;

namespace plum {

/// HarfBuzz behind a small interface (internal to plum_text, so HarfBuzz stays out of
/// public headers). Reads the font from `fontData`, which must outlive the shaper.
class Shaper {
 public:
  explicit Shaper(std::span<const unsigned char> fontData);
  ~Shaper();
  Shaper(const Shaper&) = delete;
  Shaper& operator=(const Shaper&) = delete;

  /// Shapes one line (no line breaks) with the font's default features (kerning,
  /// standard ligatures, mark positioning). Script, language and direction are guessed
  /// from the text.
  /// `features`: comma-separated HarfBuzz feature strings ("tnum", "-liga", "ss01=1");
  /// unparsable entries are ignored.
  [[nodiscard]] ShapedRun shape(std::string_view utf8, std::string_view features = {});

  /// Shapes the bytes [offset, offset + length) of `utf8` (the rest is context) and
  /// appends the glyphs, tagged with `font`; clusters are offsets into the whole `utf8`.
  void shapeItem(std::string_view utf8, std::size_t offset, std::size_t length,
                 std::string_view features, std::uint8_t font, bool rtl,
                 std::vector<ShapedGlyph>& out);

  /// Whether a code point is a combining mark (it belongs with the character before it).
  [[nodiscard]] static bool isMark(char32_t codepoint);

  /// Bidi embedding levels for one paragraph (the implicit part of the Unicode Bidirectional
  /// Algorithm, UAX #9: with Auto the direction from the first strong character, weak types
  /// W1-W3 and W7 (marks, European and Arabic digits), neutrals N1/N2, implicit levels
  /// I1/I2, trailing whitespace L1). No explicit embeddings or isolates (RLE, LRI...); the
  /// separators of W4-W6 count as neutrals. Even levels are left to right, odd right to
  /// left. `rtlParagraph` receives the paragraph direction.
  [[nodiscard]] static std::vector<std::uint8_t> bidiLevels(std::u32string_view text, TextDirection direction,
                                                            bool& rtlParagraph);
  /// Gives the spaces at the end of a line the paragraph's level (L1), so that they stand at
  /// its end.
  static void resetTrailingSpaces(std::u32string_view line, bool rtlParagraph, std::span<std::uint8_t> levels);

 private:
  hb_font_t* font_{nullptr};
  hb_buffer_t* buffer_{nullptr};
  float unitsPerEm_{1.0F};
};

}  // namespace plum
