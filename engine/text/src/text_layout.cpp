#include "engine/text/text_layout.hpp"

namespace engine {

std::vector<GlyphQuad> layoutText(const SlugFontData& font, std::u32string_view text,
                                  glm::vec2 origin, float pixelsPerEm, float minScale) {
  std::vector<GlyphQuad> quads;
  if (pixelsPerEm <= 0.0F || minScale <= 0.0F) {
    return quads;  // nothing visible (or a degenerate transform)
  }
  const FontMetrics& m = font.metrics;
  const float lineHeight = (m.ascender - m.descender + m.lineGap) * pixelsPerEm;
  const float dilationEm = kGlyphDilationPixels / (pixelsPerEm * minScale);
  const SlugGlyph* notdef = font.find(U'\0');

  glm::vec2 pen = origin;
  for (const char32_t c : text) {
    if (c == U'\n') {
      pen = {origin.x, pen.y + lineHeight};
      continue;
    }
    const SlugGlyph* glyph = font.find(c);
    if (glyph == nullptr) {
      glyph = notdef;
    }
    if (glyph == nullptr) {
      continue;
    }
    if (!glyph->empty) {
      const glm::vec4& b = glyph->bounds;
      GlyphQuad quad;
      quad.emMin = {b.x - dilationEm, b.y - dilationEm};
      quad.emMax = {b.z + dilationEm, b.w + dilationEm};
      // Screen y grows downwards while em y grows upwards.
      quad.screenMin = {pen.x + (quad.emMin.x * pixelsPerEm), pen.y - (quad.emMax.y * pixelsPerEm)};
      quad.screenMax = {pen.x + (quad.emMax.x * pixelsPerEm), pen.y - (quad.emMin.y * pixelsPerEm)};
      quad.glyph = glyph;
      quads.push_back(quad);
    }
    pen.x += glyph->advance * pixelsPerEm;
  }
  return quads;
}

}  // namespace engine
