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

 private:
  hb_font_t* font_{nullptr};
  hb_buffer_t* buffer_{nullptr};
  float unitsPerEm_{1.0F};
};

}  // namespace plum
