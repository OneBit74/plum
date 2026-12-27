// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <span>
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
  std::uint8_t font{};  // SlugFont::glyphFont: 0 = the laid-out font, then its fallbacks, then the ranges
  std::uint32_t cluster{};  // byte offset in the text of the first character it came from
  float darkening{};    // stem darkening (see stemDarkening()); 0: the exact coverage
};

/// Pixels each glyph quad grows by on every side. Slug's reference vertex shader dilates
/// along the projected normal; for unrotated, unscaled 2D text a fixed margin is enough.
inline constexpr float kGlyphDilationPixels = 1.0F;

/// How small text is fitted to the physical pixel rows, vertically only: each baseline goes
/// to a pixel edge and glyphs are stretched a little around it, so that the x-height is a
/// whole number of pixels too. Advances stay, so widths, carets and selections do not depend
/// on it. The default changes nothing.
struct VerticalFit {
  float stretch{1.0F};         // glyph heights above and below the baseline times this
  float pixelsPerUnit{0.0F};   // physical pixels per layout unit; 0: baselines stay where they are
  float originY{0.0F};         // where the layout's y = 0 is in the window (layout units)
};

/// Physical pixels per em up to which text is fitted fully; from there the stretch fades and
/// at kFitEndSize text is left as it is.
inline constexpr float kFitFullSize = 20.0F;
inline constexpr float kFitEndSize = 28.0F;
/// The most a glyph's height changes, up or down (reached by tiny text only, whose
/// x-height then is not whole).
inline constexpr float kMaxFitStretch = 0.1F;

/// The fit for text of `pixelsPerEm` (layout units) that only moves on its way to the window,
/// by `originY`. None for large text and for fonts without an x-height.
[[nodiscard]] VerticalFit fitVertically(const FontMetrics& metrics, float pixelsPerEm, float pixelsPerUnit,
                                        float originY);

/// Physical pixels per em up to which stems are darkened fully, and where that has faded out.
inline constexpr float kDarkeningFullSize = 13.0F;
inline constexpr float kDarkeningEndSize = 18.0F;
/// The full amount: a half-covered pixel gets a quarter of it on top of its 0.5.
inline constexpr float kMaxDarkening = 0.4F;

/// Stem darkening for a physical size: `d` in coverage + d * coverage * (1 - coverage), the
/// text shader's last step. Thin stems of small text cover their pixels only partly and look
/// washed out; full and empty pixels stay as they are.
[[nodiscard]] float stemDarkening(float physicalPixelsPerEm);

/// For black and for white text; colors between take their lightness's share. Tuned by eye with
/// Inter at 10 to 40 px, 1x and 2x, in the light and the dark theme.
inline constexpr float kLinearWeightDark = 0.6F;
inline constexpr float kLinearWeightLight = -0.4F;

/// What text of `color` (straight sRGB) takes on top of stemDarkening() where the renderer
/// blends light: light text on a dark ground comes out bolder that way and dark text on a light
/// one thinner than designs expect, so light text loses some coverage and dark text gains some.
/// The ground is not known: it is taken to be of the opposite lightness.
[[nodiscard]] float linearBlendingWeight(const glm::vec4& color);

/// Size of a block of text, in pixels, as layoutText() would place it.
struct TextMetrics {
  float width{};       // widest line's advance
  float height{};      // lines * line height
  float ascent{};      // first baseline below the top
  float lineHeight{};  // (ascender - descender + line gap) * size
};

/// The metrics of the lines of a text in `font` with parts in other fonts: all its lines are as
/// high as the highest of them needs, so the lines of one text are evenly spaced.
[[nodiscard]] FontMetrics lineMetrics(const SlugFont& font, std::span<const FontRange> fonts);

/// Measures UTF-8 text exactly as layoutText() places it (shaped, line by line). `fonts`: parts
/// in other fonts (see SlugFont::shape), in bytes of `utf8`. `direction`: of its paragraphs.
[[nodiscard]] TextMetrics measureText(SlugFont& font, std::string_view utf8, float pixelsPerEm,
                                      std::string_view features = {}, std::span<const FontRange> fonts = {},
                                      TextDirection direction = TextDirection::Auto);

/// Lays out UTF-8 text starting at `origin` (pen position on the first baseline, pixels,
/// y down). Each line ('\n' starts the next, one line height lower) is shaped by
/// HarfBuzz: kerning, ligatures, mark positioning and complex scripts; characters the font
/// lacks show .notdef. Builds the glyphs it needs. Glyphs without an outline only advance
/// the pen. `minScale`: smallest scale the quads will be drawn with afterwards (see
/// minScale() in affine2d.hpp); the dilation grows to stay at least kGlyphDilationPixels
/// on screen. `features`: OpenType features (see SlugFont::shape). `fit`: see VerticalFit;
/// fallback glyphs take the laid-out font's, so a line keeps its proportions.
/// `order`: the direction of its paragraphs, or of a single line how it is ordered in the
/// paragraph it was wrapped from (TextLine::order()).
[[nodiscard]] std::vector<GlyphQuad> layoutText(SlugFont& font, std::string_view utf8,
                                                glm::vec2 origin, float pixelsPerEm,
                                                float minScale = 1.0F,
                                                std::string_view features = {},
                                                const VerticalFit& fit = {},
                                                std::span<const FontRange> fonts = {},
                                                LineOrder order = {});

}  // namespace plum
