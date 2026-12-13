#pragma once

#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "engine/text/slug_font_data.hpp"

namespace engine {

/// One glyph to draw: a screen-space rectangle (pixels, y down) and the em-space
/// coordinates (y up) at its corners, already dilated so edge pixels get rasterized.
struct GlyphQuad {
  glm::vec2 screenMin{};  // top-left
  glm::vec2 screenMax{};  // bottom-right
  glm::vec2 emMin{};      // em coords at the bottom-left corner
  glm::vec2 emMax{};      // em coords at the top-right corner
  const SlugGlyph* glyph{};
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

/// Measures text with the same advances, line breaks and .notdef fallback as layoutText.
[[nodiscard]] TextMetrics measureText(const SlugFontData& font, std::u32string_view text,
                                      float pixelsPerEm);

/// Lays out text left to right starting at `origin` (pen position on the first baseline,
/// pixels, y down). '\n' starts a new line one line height lower. Code points that were
/// not built fall back to .notdef. Glyphs without an outline only advance the pen.
/// No kerning or shaping yet (that comes with HarfBuzz).
/// `minScale`: smallest scale the quads will be drawn with afterwards (see minScale() in
/// affine2d.hpp); the dilation grows to stay at least kGlyphDilationPixels on screen.
[[nodiscard]] std::vector<GlyphQuad> layoutText(const SlugFontData& font, std::u32string_view text,
                                                glm::vec2 origin, float pixelsPerEm,
                                                float minScale = 1.0F);

}  // namespace engine
