// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "plum/text/slug_font_data.hpp"

namespace plum {

/// One glyph to draw: a screen-space rectangle (pixels, y down) and the em-space
/// coordinates (y up) at its corners, already dilated so edge pixels get rasterized.
struct GlyphQuad {
  glm::vec2 screenMin{};  // top-left
  glm::vec2 screenMax{};  // bottom-right
  glm::vec2 emMin{};      // em coords at the bottom-left corner
  glm::vec2 emMax{};      // em coords at the top-right corner
  const SlugGlyph* glyph{};
  std::uint8_t font{};  // chain index: 0 = the laid-out font, n = its fallback n - 1
};

/// Pixels each glyph quad grows by on every side. Slug's reference vertex shader dilates
/// along the projected normal; for unrotated, unscaled 2D text a fixed margin is enough.
inline constexpr float kGlyphDilationPixels = 1.0F;

/// Size of a block of text, in pixels, as layoutText() would place it.
struct TextMetrics {
  float width{};       // widest line's advance
  float height{};      // lines * line height
  float ascent{};      // first baseline below the top
  float lineHeight{};  // (ascender - descender + line gap) * size
};

/// Measures UTF-8 text exactly as layoutText() places it (shaped, line by line).
[[nodiscard]] TextMetrics measureText(SlugFont& font, std::string_view utf8, float pixelsPerEm,
                                      std::string_view features = {});

/// Lays out UTF-8 text starting at `origin` (pen position on the first baseline, pixels,
/// y down). Each line ('\n' starts the next, one line height lower) is shaped by
/// HarfBuzz: kerning, ligatures, mark positioning and complex scripts; characters the font
/// lacks show .notdef. Builds the glyphs it needs. Glyphs without an outline only advance
/// the pen. `minScale`: smallest scale the quads will be drawn with afterwards (see
/// minScale() in affine2d.hpp); the dilation grows to stay at least kGlyphDilationPixels
/// on screen. `features`: OpenType features (see SlugFont::shape).
[[nodiscard]] std::vector<GlyphQuad> layoutText(SlugFont& font, std::string_view utf8,
                                                glm::vec2 origin, float pixelsPerEm,
                                                float minScale = 1.0F,
                                                std::string_view features = {});

}  // namespace plum
