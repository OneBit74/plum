// SPDX-License-Identifier: MPL-2.0
#include "plum/text/text_layout.hpp"

#include <algorithm>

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

}  // namespace

TextMetrics measureText(SlugFont& font, std::string_view utf8, float pixelsPerEm,
                        std::string_view features) {
  const FontMetrics& m = font.metrics();
  TextMetrics metrics;
  metrics.lineHeight = (m.ascender - m.descender + m.lineGap) * pixelsPerEm;
  metrics.ascent = m.ascender * pixelsPerEm;
  std::size_t lines = 0;
  forEachLine(utf8, [&](std::string_view line, std::size_t) {
    metrics.width = std::max(metrics.width, font.shape(line, features)->width * pixelsPerEm);
    ++lines;
  });
  metrics.height = static_cast<float>(lines) * metrics.lineHeight;
  return metrics;
}

std::vector<GlyphQuad> layoutText(SlugFont& font, std::string_view utf8, glm::vec2 origin,
                                  float pixelsPerEm, float minScale, std::string_view features) {
  std::vector<GlyphQuad> quads;
  if (pixelsPerEm <= 0.0F || minScale <= 0.0F) {
    return quads;  // nothing visible (or a degenerate transform)
  }
  const FontMetrics& m = font.metrics();
  const float lineHeight = (m.ascender - m.descender + m.lineGap) * pixelsPerEm;
  const float dilationEm = kGlyphDilationPixels / (pixelsPerEm * minScale);

  forEachLine(utf8, [&](std::string_view line, std::size_t index) {
    const auto run = font.shape(line, features);
    glm::vec2 pen{origin.x, origin.y + (static_cast<float>(index) * lineHeight)};
    for (const ShapedGlyph& shaped : run->glyphs) {
      SlugFont* source = font.chainFont(shaped.font);
      const SlugGlyph* glyph = source != nullptr ? source->data().findGlyph(shaped.glyph) : nullptr;
      if (glyph != nullptr && !glyph->empty) {
        const glm::vec4& b = glyph->bounds;
        // The glyph's em origin sits at the pen plus its shaping offset (y up).
        const glm::vec2 at{pen.x + (shaped.offset.x * pixelsPerEm), pen.y - (shaped.offset.y * pixelsPerEm)};
        GlyphQuad quad;
        quad.emMin = {b.x - dilationEm, b.y - dilationEm};
        quad.emMax = {b.z + dilationEm, b.w + dilationEm};
        // Screen y grows downwards while em y grows upwards.
        quad.screenMin = {at.x + (quad.emMin.x * pixelsPerEm), at.y - (quad.emMax.y * pixelsPerEm)};
        quad.screenMax = {at.x + (quad.emMax.x * pixelsPerEm), at.y - (quad.emMin.y * pixelsPerEm)};
        quad.glyph = glyph;
        quad.font = shaped.font;
        quads.push_back(quad);
      }
      pen.x += shaped.advance * pixelsPerEm;
    }
  });
  return quads;
}

}  // namespace plum
