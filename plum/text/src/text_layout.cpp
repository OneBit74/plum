// SPDX-License-Identifier: MPL-2.0
#include "plum/text/text_layout.hpp"

#include <algorithm>
#include <cmath>

namespace plum {
namespace {

// Calls `line(text, index)` for each line of `utf8` (split at '\n').
template <typename F>
void forEachLine(std::string_view utf8, F&& line) {
  std::size_t index = 0;
  std::size_t start = 0;
  for (;;) {
    const std::size_t end = utf8.find('\n', start);
    line(utf8.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start), index++);
    if (end == std::string_view::npos) {
      return;
    }
    start = end + 1;
  }
}

// 1 up to `full`, falling to 0 at `end`.
float fadeOut(float value, float full, float end) { return std::clamp((end - value) / (end - full), 0.0F, 1.0F); }

// The baseline at `y`, moved to the closest physical pixel edge of the window. Halfway goes
// down, also when rounding errors put it just above: "16 px at 1x" is such a case in Inter.
float fitBaseline(float y, const VerticalFit& fit) {
  if (fit.pixelsPerUnit <= 0.0F) {
    return y;
  }
  constexpr float kHalf = 0.5F + (1.0F / 64.0F);
  return (std::floor(((y + fit.originY) * fit.pixelsPerUnit) + kHalf) / fit.pixelsPerUnit) - fit.originY;
}

}  // namespace

VerticalFit fitVertically(const FontMetrics& metrics, float pixelsPerEm, float pixelsPerUnit, float originY) {
  const float physicalSize = pixelsPerEm * pixelsPerUnit;
  const float xHeight = metrics.xHeight * physicalSize;
  if (xHeight <= 0.0F || physicalSize >= kFitEndSize) {
    return {};
  }
  // Up from 0.4 on, not 0.5: a little taller reads better than a little flatter.
  const float whole = std::max(std::floor(xHeight + 0.6F), 1.0F);
  const float change = std::clamp((whole / xHeight) - 1.0F, -kMaxFitStretch, kMaxFitStretch);
  return {.stretch = 1.0F + (change * fadeOut(physicalSize, kFitFullSize, kFitEndSize)),
          .pixelsPerUnit = pixelsPerUnit,
          .originY = originY};
}

float stemDarkening(float physicalPixelsPerEm) {
  return kMaxDarkening * fadeOut(physicalPixelsPerEm, kDarkeningFullSize, kDarkeningEndSize);
}

float linearBlendingWeight(const glm::vec4& color) {
  const float lightness = std::clamp(glm::dot(glm::vec3{color}, glm::vec3{0.2126F, 0.7152F, 0.0722F}), 0.0F, 1.0F);
  return glm::mix(kLinearWeightDark, kLinearWeightLight, lightness);
}

FontMetrics lineMetrics(const SlugFont& font, std::span<const FontRange> fonts) {
  FontMetrics m = font.metrics();
  for (const FontRange& range : fonts) {
    if (range.font != nullptr) {
      const FontMetrics& other = range.font->metrics();
      m.ascender = std::max(m.ascender, other.ascender);
      m.descender = std::min(m.descender, other.descender);
      m.lineGap = std::max(m.lineGap, other.lineGap);
    }
  }
  return m;
}

TextMetrics measureText(SlugFont& font, std::string_view utf8, float pixelsPerEm,
                        std::string_view features, std::span<const FontRange> fonts, TextDirection direction) {
  const FontMetrics m = lineMetrics(font, fonts);
  TextMetrics metrics;
  metrics.lineHeight = (m.ascender - m.descender + m.lineGap) * pixelsPerEm;
  metrics.ascent = m.ascender * pixelsPerEm;
  std::size_t lines = 0;
  forEachLine(utf8, [&](std::string_view line, std::size_t) {
    const auto start = static_cast<std::size_t>(line.data() - utf8.data());
    metrics.width = std::max(metrics.width, font.shape(line, features, fontsWithin(fonts, start, start + line.size()), {direction})->width * pixelsPerEm);
    ++lines;
  });
  metrics.height = static_cast<float>(lines) * metrics.lineHeight;
  return metrics;
}

std::vector<GlyphQuad> layoutText(SlugFont& font, std::string_view utf8, glm::vec2 origin,
                                  float pixelsPerEm, float minScale, std::string_view features,
                                  const VerticalFit& fit, std::span<const FontRange> fonts, LineOrder order) {
  std::vector<GlyphQuad> quads;
  if (pixelsPerEm <= 0.0F || minScale <= 0.0F) {
    return quads;  // nothing visible (or a degenerate transform)
  }
  const FontMetrics m = lineMetrics(font, fonts);
  const float lineHeight = (m.ascender - m.descender + m.lineGap) * pixelsPerEm;
  const float heightPerEm = pixelsPerEm * fit.stretch;
  const float dilationEm = kGlyphDilationPixels / (pixelsPerEm * minScale);

  forEachLine(utf8, [&](std::string_view line, std::size_t index) {
    const auto lineStart = static_cast<std::uint32_t>(line.data() - utf8.data());
    const std::vector<FontRange> ranges = fontsWithin(fonts, lineStart, lineStart + line.size());
    const auto run = font.shape(line, features, ranges, order);
    glm::vec2 pen{origin.x, fitBaseline(origin.y + (static_cast<float>(index) * lineHeight), fit)};
    for (const ShapedGlyph& shaped : run->glyphs) {
      SlugFont* source = font.glyphFont(shaped.font, ranges);
      const SlugGlyph* glyph = source != nullptr ? source->data().findGlyph(shaped.glyph) : nullptr;
      if (glyph != nullptr && !glyph->empty) {
        const glm::vec4& b = glyph->bounds;
        // The glyph's em origin sits at the pen plus its shaping offset (y up).
        const glm::vec2 at{pen.x + (shaped.offset.x * pixelsPerEm), pen.y - (shaped.offset.y * heightPerEm)};
        GlyphQuad quad;
        quad.emMin = {b.x - dilationEm, b.y - dilationEm};
        quad.emMax = {b.z + dilationEm, b.w + dilationEm};
        // Screen y grows downwards while em y grows upwards.
        quad.screenMin = {at.x + (quad.emMin.x * pixelsPerEm), at.y - (quad.emMax.y * heightPerEm)};
        quad.screenMax = {at.x + (quad.emMax.x * pixelsPerEm), at.y - (quad.emMin.y * heightPerEm)};
        quad.glyph = glyph;
        quad.font = shaped.font;
        if (const std::size_t chain = 1 + std::min<std::size_t>(font.fallbacks().size(), 254); shaped.font >= chain) {
          // Counted in the whole text's ranges, not in this line's.
          quad.font = static_cast<std::uint8_t>(chain + static_cast<std::size_t>(std::ranges::find(fonts, source, &FontRange::font) - fonts.begin()));
        }
        quad.cluster = lineStart + shaped.cluster;
        quads.push_back(quad);
      }
      pen.x += shaped.advance * pixelsPerEm;
    }
  });
  return quads;
}

}  // namespace plum
