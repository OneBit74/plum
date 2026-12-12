#include "engine/render/draw_list.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <tuple>

#include "engine/render/affine2d.hpp"

namespace engine {
namespace {

std::uint32_t toByte(float value) {
  return static_cast<std::uint32_t>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
}

// Corner order for every quad: top-left, top-right, bottom-right, bottom-left (on screen).
void appendBox(const Box& box, std::vector<BoxVertex>& out) {
  const glm::vec2 half = box.size * 0.5F;
  const float c = std::cos(box.rotation);
  const float s = std::sin(box.rotation);
  const std::uint32_t abgr = packPremultiplied(box.color);

  const std::array<glm::vec2, 4> corners{{{-half.x, -half.y},
                                          {half.x, -half.y},
                                          {half.x, half.y},
                                          {-half.x, half.y}}};
  for (const glm::vec2& corner : corners) {
    const glm::vec2 rotated{(corner.x * c) - (corner.y * s), (corner.x * s) + (corner.y * c)};
    const glm::vec2 position = transformPoint(box.transform, box.center + rotated);
    out.push_back({position.x, position.y, abgr});
  }
}

void appendGlyph(const GlyphQuad& quad, std::uint32_t abgr, const glm::mat3& transform,
                 std::vector<GlyphVertex>& out) {
  const SlugGlyph& g = *quad.glyph;
  const glm::vec4 glyphData{g.bandLocX, g.bandLocY, g.bandMaxX, g.bandMaxY};
  // Em coordinates stay with their corners, so the shader sees the outline transformed.
  auto vertex = [&](float x, float y, float emX, float emY) {
    const glm::vec2 p = transformPoint(transform, {x, y});
    out.push_back({p.x, p.y, emX, emY, g.bandTransform, glyphData, abgr});
  };
  vertex(quad.screenMin.x, quad.screenMin.y, quad.emMin.x, quad.emMax.y);
  vertex(quad.screenMax.x, quad.screenMin.y, quad.emMax.x, quad.emMax.y);
  vertex(quad.screenMax.x, quad.screenMax.y, quad.emMax.x, quad.emMin.y);
  vertex(quad.screenMin.x, quad.screenMax.y, quad.emMin.x, quad.emMin.y);
}

template <typename Vertex>
void copyQuad(const std::vector<Vertex>& from, std::uint32_t quad, std::vector<Vertex>& to) {
  const auto first = from.begin() + (static_cast<std::ptrdiff_t>(quad) * 4);
  to.insert(to.end(), first, first + 4);
}

}  // namespace

std::uint32_t packPremultiplied(const glm::vec4& color) {
  const float alpha = std::clamp(color.a, 0.0F, 1.0F);
  return (toByte(alpha) << 24U) | (toByte(color.b * alpha) << 16U) |
         (toByte(color.g * alpha) << 8U) | toByte(color.r * alpha);
}

void DrawList::addBox(const Box& box) {
  const auto quad = static_cast<std::uint32_t>(pendingBoxes_.size() / 4);
  appendBox(box, pendingBoxes_);
  items_.push_back({box.layer, box.z, box.material, QuadKind::Box, quad});
}

void DrawList::addGlyphs(std::span<const GlyphQuad> glyphs, const glm::vec4& color,
                         std::uint8_t layer, float z, MaterialId material,
                         const glm::mat3& transform) {
  const std::uint32_t abgr = packPremultiplied(color);
  for (const GlyphQuad& glyph : glyphs) {
    const auto quad = static_cast<std::uint32_t>(pendingGlyphs_.size() / 4);
    appendGlyph(glyph, abgr, transform, pendingGlyphs_);
    items_.push_back({layer, z, material, QuadKind::Glyph, quad});
  }
}

void DrawList::clear() {
  items_.clear();
  pendingBoxes_.clear();
  pendingGlyphs_.clear();
  boxVertices_.clear();
  glyphVertices_.clear();
  batches_.clear();
}

void DrawList::build() {
  boxVertices_.clear();
  glyphVertices_.clear();
  batches_.clear();

  std::ranges::stable_sort(items_, [](const Item& a, const Item& b) {
    return std::tie(a.layer, a.z, a.material) < std::tie(b.layer, b.z, b.material);
  });

  for (const Item& item : items_) {
    const bool isBox = item.kind == QuadKind::Box;
    const auto quad =
        static_cast<std::uint32_t>(isBox ? boxVertices_.size() / 4 : glyphVertices_.size() / 4);
    if (isBox) {
      copyQuad(pendingBoxes_, item.quad, boxVertices_);
    } else {
      copyQuad(pendingGlyphs_, item.quad, glyphVertices_);
    }

    const bool startsBatch = batches_.empty() || batches_.back().kind != item.kind ||
                             batches_.back().layer != item.layer ||
                             batches_.back().material != item.material ||
                             batches_.back().quadCount == kMaxQuadsPerBatch;
    if (startsBatch) {
      batches_.push_back(
          {.kind = item.kind, .layer = item.layer, .material = item.material, .firstQuad = quad});
    }
    ++batches_.back().quadCount;
  }
}

}  // namespace engine
