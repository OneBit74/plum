#include "engine/render/draw_list.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <tuple>

#include "engine/core/profiling.hpp"
#include "engine/render/affine2d.hpp"

namespace engine {
namespace {

std::uint32_t toByte(float value) {
  return static_cast<std::uint32_t>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
}

// Corner order for every quad: top-left, top-right, bottom-right, bottom-left (on screen,
// before rotation). Rotation turns around the center; the transform applies last.
std::array<glm::vec2, 4> placeCorners(glm::vec2 center, glm::vec2 size, float rotation,
                                      const glm::mat3& transform) {
  const glm::vec2 half = size * 0.5F;
  const float c = std::cos(rotation);
  const float s = std::sin(rotation);
  std::array<glm::vec2, 4> corners{{{-half.x, -half.y},
                                    {half.x, -half.y},
                                    {half.x, half.y},
                                    {-half.x, half.y}}};
  for (glm::vec2& corner : corners) {
    const glm::vec2 rotated{(corner.x * c) - (corner.y * s), (corner.x * s) + (corner.y * c)};
    corner = transformPoint(transform, center + rotated);
  }
  return corners;
}

void appendBox(const Box& box, std::vector<BoxVertex>& out) {
  // One window pixel of margin, in box units, so the antialiased edge has room outside.
  const float scale = minScale(box.transform);
  const float blur = std::max(box.blur, 0.0F);
  const float margin = (scale > 1e-6F ? 1.0F / scale : 0.0F) + (1.5F * blur);  // 3 sigma of the blur
  const glm::vec2 half = glm::abs(box.size) * 0.5F;
  const auto corners = placeCorners(box.center, (half + margin) * 2.0F, box.rotation, box.transform);
  const std::array<glm::vec2, 4> signs{{{-1.0F, -1.0F}, {1.0F, -1.0F}, {1.0F, 1.0F}, {-1.0F, 1.0F}}};
  const glm::vec4 radii = fitCornerRadii(box.size, box.cornerRadii);
  const glm::vec4 shape{half, blur > 0.0F ? 0.0F : std::max(box.borderWidth, 0.0F), blur};
  const std::uint32_t border = packPremultiplied(box.borderColor);
  for (std::size_t i = 0; i < 4; ++i) {
    const glm::vec4 color = box.cornerColors ? (*box.cornerColors)[i] : box.color;
    out.push_back({.x = corners[i].x, .y = corners[i].y, .local = signs[i] * (half + margin), .radii = radii,
                   .shape = shape, .abgr = packPremultiplied(color), .borderAbgr = border});
  }
}

void appendImage(const Image& image, std::vector<ImageVertex>& out) {
  const std::uint32_t abgr = packPremultiplied(image.tint);
  const auto corners = placeCorners(image.center, image.size, image.rotation, image.transform);
  const glm::vec4& uv = image.uv;
  const std::array<glm::vec2, 4> texcoords{{{uv.x, uv.y}, {uv.z, uv.y}, {uv.z, uv.w}, {uv.x, uv.w}}};
  for (std::size_t i = 0; i < 4; ++i) {
    out.push_back({corners[i].x, corners[i].y, texcoords[i].x, texcoords[i].y, abgr});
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

// The clip data of the quad just appended: the rect and, with a shape, each corner in the
// shape's coordinates (affine, so interpolating them is exact).
template <typename Vertex>
void clipLastQuad(std::vector<Vertex>& vertices, const std::optional<ClipRect>& clip,
                  const std::optional<ClipShape>& shape) {
  if (!clip && !shape) {
    return;
  }
  VertexClip data;
  if (clip) {
    data.rect = {clip->min, clip->max};
  }
  if (shape) {
    data.local.z = shape->halfSize.x;
    data.local.w = shape->halfSize.y;
    data.radii = shape->radii;
  }
  for (std::size_t i = vertices.size() - 4; i < vertices.size(); ++i) {
    Vertex& v = vertices[i];
    v.clip = data;
    if (shape) {
      const glm::vec3 local = shape->toLocal * glm::vec3{v.x, v.y, 1.0F};
      v.clip.local.x = local.x;
      v.clip.local.y = local.y;
    }
  }
}

// Whether the quad just appended to `vertices` lies entirely outside `clip`; such a quad
// would draw nothing (the scissor removes it), so it is dropped before sorting.
template <typename Vertex>
bool lastQuadOutside(const std::vector<Vertex>& vertices, const std::optional<ClipRect>& clip) {
  if (!clip) {
    return false;
  }
  glm::vec2 lo{vertices[vertices.size() - 4].x, vertices[vertices.size() - 4].y};
  glm::vec2 hi = lo;
  for (std::size_t i = vertices.size() - 3; i < vertices.size(); ++i) {
    lo = glm::min(lo, glm::vec2{vertices[i].x, vertices[i].y});
    hi = glm::max(hi, glm::vec2{vertices[i].x, vertices[i].y});
  }
  return hi.x <= clip->min.x || hi.y <= clip->min.y || lo.x >= clip->max.x || lo.y >= clip->max.y;
}

template <typename Vertex>
bool dropIfOutside(std::vector<Vertex>& vertices, const std::optional<ClipRect>& clip) {
  if (!lastQuadOutside(vertices, clip)) {
    return false;
  }
  vertices.resize(vertices.size() - 4);
  return true;
}

// Where an opaque, unrotated box without blur hides what is behind it: its rect without the
// rounded corners' reach and a pixel of antialiased edge, within its clip.
std::optional<ClipRect> opaqueArea(const Box& box) {
  const auto solid = [](const glm::vec4& c) { return c.a >= 1.0F; };
  bool opaque = solid(box.color) && box.blur <= 0.0F && box.rotation == 0.0F &&
                (box.borderWidth <= 0.0F || solid(box.borderColor)) && box.transform[0][1] == 0.0F &&
                box.transform[1][0] == 0.0F && box.transform[0][0] > 0.0F && box.transform[1][1] > 0.0F;
  if (box.cornerColors) {
    for (const glm::vec4& c : *box.cornerColors) {
      opaque = opaque && solid(c);
    }
  }
  if (!opaque) {
    return std::nullopt;
  }
  const glm::vec4 radii = fitCornerRadii(box.size, box.cornerRadii);
  const float inset = std::max({radii.x, radii.y, radii.z, radii.w});
  const glm::vec2 half = glm::abs(box.size) * 0.5F;
  const glm::vec2 lo = transformPoint(box.transform, box.center - half + glm::vec2{inset});
  const glm::vec2 hi = transformPoint(box.transform, box.center + half - glm::vec2{inset});
  ClipRect area{lo + glm::vec2{1.0F}, hi - glm::vec2{1.0F}};
  if (box.clipShape) {
    return std::nullopt;  // rounded or rotated clips cut into the area
  }
  if (box.clip) {
    area = intersect(area, *box.clip);
  }
  if (area.empty()) {
    return std::nullopt;
  }
  return area;
}

// FNV-1a over 8-byte words (the tail byte by byte): every bit of the data changes the
// hash, about eight times faster than byte-wise FNV.
std::uint64_t hashBytes(std::uint64_t hash, const void* data, std::size_t size) {
  const auto* bytes = static_cast<const unsigned char*>(data);
  std::size_t i = 0;
  for (; i + 8 <= size; i += 8) {
    std::uint64_t word = 0;
    std::memcpy(&word, bytes + i, 8);
    hash = (hash ^ word) * 1099511628211ULL;
    hash ^= hash >> 29U;  // carry high bits down: the multiply only moves bits up
  }
  for (; i < size; ++i) {
    hash = (hash ^ bytes[i]) * 1099511628211ULL;
  }
  return hash;
}

template <typename T>
std::uint64_t hashValue(std::uint64_t hash, const T& value) {
  return hashBytes(hash, &value, sizeof value);
}

// The clip part of a quad's pixels, hashed once per quad instead of in every vertex (the
// per-vertex clip data follows from the positions, the rect and the shape).
std::uint64_t clipHash(const std::optional<ClipRect>& clip, const std::optional<ClipShape>& shape) {
  std::uint64_t hash = 0;
  if (clip) {
    hash = hashValue(hash + 1, *clip);
  }
  if (shape) {
    hash = hashValue(hash + 2, *shape);
  }
  return hash;
}

// A quad's vertices without their clip data (see clipHash()).
template <typename Vertex>
std::uint64_t hashQuad(std::uint64_t hash, const Vertex* vertices) {
  for (int i = 0; i < 4; ++i) {
    hash = hashBytes(hash, &vertices[i], offsetof(Vertex, clip));
  }
  return hash;
}

template <typename Vertex>
ClipRect quadBounds(const Vertex* v) {
  glm::vec2 lo{v[0].x, v[0].y};
  glm::vec2 hi = lo;
  for (int i = 1; i < 4; ++i) {
    lo = glm::min(lo, glm::vec2{v[i].x, v[i].y});
    hi = glm::max(hi, glm::vec2{v[i].x, v[i].y});
  }
  return {lo, hi};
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
  if (dropIfOutside(pendingBoxes_, box.clip)) {
    return;
  }
  clipLastQuad(pendingBoxes_, box.clip, box.clipShape);
  items_.push_back({box.layer, box.stack, box.z, box.material, QuadKind::Box, quad, box.clip,
                    clipHash(box.clip, box.clipShape), 0, opaqueArea(box)});
}

void DrawList::addImage(const Image& image, MaterialId material) {
  const auto quad = static_cast<std::uint32_t>(pendingImages_.size() / 4);
  appendImage(image, pendingImages_);
  if (dropIfOutside(pendingImages_, image.clip)) {
    return;
  }
  clipLastQuad(pendingImages_, image.clip, image.clipShape);
  items_.push_back({image.layer, image.stack, image.z, material, QuadKind::Image, quad, image.clip,
                    clipHash(image.clip, image.clipShape), image.image});
}

void DrawList::addGlyphs(std::span<const GlyphQuad> glyphs, const glm::vec4& color,
                         std::uint8_t layer, float z, MaterialId material,
                         const glm::mat3& transform, std::optional<ClipRect> clip,
                         std::uint16_t stack, std::optional<ClipShape> clipShape) {
  const std::uint32_t abgr = packPremultiplied(color);
  const std::uint64_t clipped = clipHash(clip, clipShape);
  for (const GlyphQuad& glyph : glyphs) {
    const auto quad = static_cast<std::uint32_t>(pendingGlyphs_.size() / 4);
    appendGlyph(glyph, abgr, transform, pendingGlyphs_);
    if (dropIfOutside(pendingGlyphs_, clip)) {
      continue;
    }
    clipLastQuad(pendingGlyphs_, clip, clipShape);
    items_.push_back({layer, stack, z, material, QuadKind::Glyph, quad, clip, clipped});
  }
}

void DrawList::clear() {
  items_.clear();
  footprints_.clear();
  pendingBoxes_.clear();
  pendingGlyphs_.clear();
  pendingImages_.clear();
  boxVertices_.clear();
  glyphVertices_.clear();
  imageVertices_.clear();
  batches_.clear();
}

void DrawList::build() {
  boxVertices_.clear();
  glyphVertices_.clear();
  imageVertices_.clear();
  batches_.clear();
  footprints_.clear();

  {
    ENGINE_ZONE_SCOPED_N("DrawList sort");
    std::ranges::stable_sort(items_, [](const Item& a, const Item& b) {
      return std::tie(a.layer, a.stack, a.z, a.material) < std::tie(b.layer, b.stack, b.z, b.material);
    });
  }
  ENGINE_ZONE_SCOPED_N("DrawList vertices and footprints");

  for (const Item& item : items_) {
    std::uint32_t quad = 0;
    // The footprint: a hash of what decides the quad's pixels, and where they can be.
    std::uint64_t hash = 14695981039346656037ULL;
    hash = hashValue(hash, item.kind);
    hash = hashValue(hash, item.layer);
    hash = hashValue(hash, item.stack);
    hash = hashValue(hash, item.material);
    hash = hashValue(hash, item.image);
    ClipRect bounds;
    switch (item.kind) {
      case QuadKind::Box:
        quad = static_cast<std::uint32_t>(boxVertices_.size() / 4);
        copyQuad(pendingBoxes_, item.quad, boxVertices_);
        hash = hashQuad(hash, &boxVertices_[std::size_t{quad} * 4]);
        bounds = quadBounds(&boxVertices_[std::size_t{quad} * 4]);
        break;
      case QuadKind::Glyph:
        quad = static_cast<std::uint32_t>(glyphVertices_.size() / 4);
        copyQuad(pendingGlyphs_, item.quad, glyphVertices_);
        hash = hashQuad(hash, &glyphVertices_[std::size_t{quad} * 4]);
        bounds = quadBounds(&glyphVertices_[std::size_t{quad} * 4]);
        break;
      case QuadKind::Image:
        quad = static_cast<std::uint32_t>(imageVertices_.size() / 4);
        copyQuad(pendingImages_, item.quad, imageVertices_);
        hash = hashQuad(hash, &imageVertices_[std::size_t{quad} * 4]);
        bounds = quadBounds(&imageVertices_[std::size_t{quad} * 4]);
        break;
    }
    hash = hashValue(hash, item.clipHash);
    if (item.clip) {
      bounds = intersect(bounds, *item.clip);
    }
    footprints_.push_back({.hash = hash, .bounds = bounds, .opaque = item.opaque});
    const ClipRect quadBox = bounds;

    const bool startsBatch = batches_.empty() || batches_.back().kind != item.kind ||
                             batches_.back().layer != item.layer ||
                             batches_.back().material != item.material ||
                             batches_.back().quadCount == kMaxQuadsPerBatch;
    if (startsBatch) {
      batches_.push_back({.kind = item.kind, .layer = item.layer, .material = item.material,
                          .firstQuad = quad, .bounds = quadBox});
    }
    DrawBatch& batch = batches_.back();
    batch.bounds = {glm::min(batch.bounds.min, quadBox.min), glm::max(batch.bounds.max, quadBox.max)};
    ++batch.quadCount;
  }
}

}  // namespace engine
