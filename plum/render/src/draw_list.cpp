// SPDX-License-Identifier: MPL-2.0
#include "plum/core/ids.hpp"
#include "draw_list.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <tuple>

#include "plum/core/profiling.hpp"
#include "plum/render/affine2d.hpp"
#include "stroke_geometry.hpp"

namespace plum {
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

void appendBox(const Box& box, ColorBlending blending, std::vector<BoxVertex>& out) {
  // One window pixel of margin, in box units, so the antialiased edge has room outside.
  const float scale = minScale(box.transform);
  const float blur = std::max(box.blur, 0.0F);
  const float margin = (scale > 1e-6F ? 1.0F / scale : 0.0F) + (1.5F * blur);  // 3 sigma of the blur
  const glm::vec2 half = glm::abs(box.size) * 0.5F;
  const auto corners = placeCorners(box.center, (half + margin) * 2.0F, box.rotation, box.transform);
  const std::array<glm::vec2, 4> signs{{{-1.0F, -1.0F}, {1.0F, -1.0F}, {1.0F, 1.0F}, {-1.0F, 1.0F}}};
  const glm::vec4 radii = fitCornerRadii(box.size, box.cornerRadii);
  const glm::vec4 shape{half, blur > 0.0F ? 0.0F : std::max(box.borderWidth, 0.0F), blur};
  const std::uint32_t border = packPremultiplied(box.borderColor, blending);
  for (std::size_t i = 0; i < 4; ++i) {
    const glm::vec4 color = box.cornerColors ? (*box.cornerColors)[i] : box.color;
    out.push_back({.x = corners[i].x, .y = corners[i].y, .local = signs[i] * (half + margin), .radii = radii, .shape = shape, .abgr = packPremultiplied(color, blending), .borderAbgr = border});
  }
}

void appendMaterial(const MaterialBox& box, glm::vec4 uvRect, std::vector<MaterialVertex>& out) {
  // As boxes: a pixel of margin for the antialiased edge.
  const float scale = minScale(box.transform);
  const float margin = scale > 1e-6F ? 1.0F / scale : 0.0F;
  const glm::vec2 half = glm::abs(box.size) * 0.5F;
  const auto corners = placeCorners(box.center, (half + margin) * 2.0F, box.rotation, box.transform);
  const std::array<glm::vec2, 4> signs{{{-1.0F, -1.0F}, {1.0F, -1.0F}, {1.0F, 1.0F}, {-1.0F, 1.0F}}};
  const glm::vec4 color = box.color;
  const std::uint32_t abgr =
      (toByte(color.a) << 24U) | (toByte(color.b) << 16U) | (toByte(color.g) << 8U) | toByte(color.r);
  const CornerRadii radii = fitCornerRadii(box.size, box.cornerRadii);
  const glm::vec4 shape{half, std::fmod(box.time, kMaterialTimePeriod), 0.0F};
  for (std::size_t i = 0; i < 4; ++i) {
    out.push_back({.x = corners[i].x, .y = corners[i].y, .local = signs[i] * (half + margin), .radii = radii, .shape = shape, .parameters = box.parameters, .image = uvRect, .abgr = abgr});
  }
}

// One axis of a nine-slice image: its four lines, measured from the center and in [0, 1] of
// the source region.
struct SliceLines {
  std::array<float, 4> place;
  std::array<float, 4> source;
};

struct SliceGrid {
  SliceLines x;
  SliceLines y;
  float shrink{1.0F};  // the factor its borders are drawn with
};

SliceGrid sliceGrid(const Image& image) {
  // The size of the drawn part of the image, in the units of the slices.
  const glm::vec2 region = glm::abs(image.sourceSize * glm::vec2{image.uv.z - image.uv.x, image.uv.w - image.uv.y});
  const glm::vec2 room = glm::abs(image.size);
  glm::vec2 low = glm::max(glm::vec2{image.slices.x, image.slices.y}, glm::vec2{0.0F});
  glm::vec2 high = glm::max(glm::vec2{image.slices.z, image.slices.w}, glm::vec2{0.0F});
  float shrink = 1.0F;
  for (glm::length_t axis = 0; axis < 2; ++axis) {
    // Not more than the source has, and not more than fits: one factor for both axes, so
    // corners keep their proportions.
    if (const float sum = low[axis] + high[axis]; sum > region[axis]) {
      low[axis] *= region[axis] / sum;
      high[axis] *= region[axis] / sum;
    }
    if (const float sum = low[axis] + high[axis]; sum > room[axis]) {
      shrink = std::min(shrink, room[axis] / sum);
    }
  }
  const auto lines = [&](glm::length_t axis) -> SliceLines {
    const float half = image.size[axis] * 0.5F;
    const float unit = half < 0.0F ? -shrink : shrink;  // a negative size mirrors
    // Where the borders meet, both lines are the same: the middle has no quads.
    const float first = -half + (low[axis] * unit);
    const bool full = (low[axis] + high[axis]) * shrink >= room[axis];
    const float perUnit = region[axis] > 0.0F ? 1.0F / region[axis] : 0.0F;
    return {.place = {-half, first, full ? first : half - (high[axis] * unit), half},
            .source = {0.0F, low[axis] * perUnit, 1.0F - (high[axis] * perUnit), 1.0F}};
  };
  return {.x = lines(0), .y = lines(1), .shrink = shrink};
}

// One axis of an image that repeats along it or the other.
struct AxisTiling {
  SliceLines lines;
  float ownScale{};     // the screen's pixels per pixel of the image, in the size a copy has by itself
  float screenScale{};  // the screen's pixels per unit of the place
  float copy{};         // how long a copy is by itself
  // The place of the image's center on the screen, for an image that is not turned: copies with
  // whole pixels at whole pixels are drawn as they are.
  std::optional<float> center{};
  // Set by planCopies(): `count` copies as long as `tile`; the first starts at `lead` from the
  // start of the middle, before it (negative) where it is cut off.
  int count{1};
  float tile{};
  float lead{0.0F};
  bool stretched{true};

  [[nodiscard]] float room() const { return std::abs(lines.place[2] - lines.place[1]); }
  [[nodiscard]] float direction() const { return lines.place[2] < lines.place[1] ? -1.0F : 1.0F; }  // a negative size mirrors
  // Pixels of the image per pixel of the screen: above 1 where it is drawn smaller.
  [[nodiscard]] float minification() const { return tile > 0.0F && ownScale > 0.0F ? copy / (tile * ownScale) : 1.0F; }
};

bool isWhole(float value) { return std::abs(value - std::round(value)) < 0.01F; }

void planCopies(AxisTiling& axis, ImageRepeat repeat) {
  const float room = axis.room();
  const float copies = axis.copy > 0.0F ? room / axis.copy : 0.0F;
  axis.tile = room;
  if (repeat == ImageRepeat::Stretch || copies <= 0.0F || copies > static_cast<float>(kMaxRepeatsPerAxis - 2)) {
    return;
  }
  axis.stretched = false;
  if (repeat == ImageRepeat::Round) {
    axis.count = std::max(static_cast<int>(std::lround(copies)), 1);
    axis.tile = room / static_cast<float>(axis.count);
    return;
  }
  // One copy in the middle, at a whole pixel, and as many as reach the ends on both sides.
  axis.tile = axis.copy;
  const float middle = std::floor((room - axis.tile) * 0.5F);
  const float before = std::ceil(std::max(middle, 0.0F) / axis.tile);
  axis.lead = middle - (before * axis.tile);
  axis.count = static_cast<int>(std::ceil(((room - axis.lead) / axis.tile) - 1e-3F));
}

// How many pixels of the image a copy leaves out at each end. Filtering there would mix in what lies
// beside the copy in the image, not the next copy: a line between them. Half a pixel is enough at the image's
// size and above. Below it two mip levels are mixed; a pixel of the coarser is two of the finer, so
// up to twice as much is left out, by how much the coarser one counts (a trace of 1 % may stay).
float pixelsLeftOut(float minification) {
  const float level = std::log2(std::max(minification, 1.0F));
  const float finer = std::floor(level);
  const float coarserCounts = level - finer;
  constexpr float kTrace = 0.01F;
  const float share = coarserCounts > 0.0F ? std::clamp(1.0F - (2.0F * kTrace / coarserCounts), 0.5F, 1.0F) : 0.5F;
  return std::exp2(finer) * share;
}

// The columns (or rows) of the image: its border, the copies of its middle, its other border. Returns
// where the middle's begin and how many there are. `minification`: the larger one of both axes, which
// decides on the mip levels.
std::pair<std::size_t, std::size_t> cutIntoSpans(const AxisTiling& axis, float minification, std::vector<ImageSpan>& out) {
  const SliceLines& lines = axis.lines;
  out.clear();
  const auto stretch = [&](std::size_t i) {
    if (lines.place[i] != lines.place[i + 1]) {
      out.push_back({lines.place[i], lines.place[i + 1], lines.source[i], lines.source[i + 1]});
    }
  };
  stretch(0);
  const std::size_t first = out.size();
  if (axis.stretched) {
    stretch(1);
  } else {
    const float start = lines.place[1];
    const float room = axis.room();
    const float pixels = axis.copy * axis.screenScale / axis.ownScale;  // of the image, per copy
    // Every pixel of the image is one of the screen: nothing is mixed.
    const bool exact = minification < 1.001F && std::abs((axis.tile * axis.screenScale) - pixels) < 0.01F && axis.center &&
                       isWhole(*axis.center + ((start + (axis.lead * axis.direction())) * axis.screenScale));
    const float inset = exact ? 0.0F : std::min(pixelsLeftOut(minification) / pixels, 0.5F);
    const auto sourceAt = [&](float t) { return glm::mix(lines.source[1], lines.source[2], inset + (std::clamp(t, 0.0F, 1.0F) * (1.0F - (2.0F * inset)))); };
    // Copies meet in the same number, and the last one ends where the border begins.
    const auto placeAt = [&](int i) {
      return i == 0 ? start : i == axis.count ? lines.place[2]
                                              : start + (axis.direction() * (axis.lead + (static_cast<float>(i) * axis.tile)));
    };
    for (int i = 0; i < axis.count; ++i) {
      const float at = axis.lead + (static_cast<float>(i) * axis.tile);
      if (placeAt(i) != placeAt(i + 1)) {
        out.push_back({placeAt(i), placeAt(i + 1), sourceAt(-at / axis.tile), sourceAt((room - at) / axis.tile)});
      }
    }
  }
  const std::size_t tiles = out.size() - first;
  stretch(2);
  return {first, tiles};
}

void appendGlyph(const GlyphQuad& quad, std::uint32_t abgr, const glm::mat3& transform,
                 std::vector<GlyphVertex>& out) {
  const SlugGlyph& g = *quad.glyph;
  const glm::vec4 glyphData{g.bandLocX, g.bandLocY, g.bandMaxX, g.bandMaxY};
  // Em coordinates stay with their corners, so the shader sees the outline transformed.
  auto vertex = [&](float x, float y, float emX, float emY) {
    const glm::vec2 p = transformPoint(transform, {x, y});
    out.push_back({p.x, p.y, emX, emY, g.bandTransform, glyphData, abgr, quad.darkening});
  };
  vertex(quad.screenMin.x, quad.screenMin.y, quad.emMin.x, quad.emMax.y);
  vertex(quad.screenMax.x, quad.screenMin.y, quad.emMax.x, quad.emMax.y);
  vertex(quad.screenMax.x, quad.screenMax.y, quad.emMax.x, quad.emMin.y);
  vertex(quad.screenMin.x, quad.screenMax.y, quad.emMin.x, quad.emMin.y);
}

// Where an opaque, unrotated box without blur hides what is behind it: its rect without the
// rounded corners' reach and a pixel of antialiased edge, within its clip (none when the clip
// has a shape, which may cut into it).
std::optional<ClipRect> opaqueArea(const Box& box, const std::optional<ClipRect>& clip, bool exactClip) {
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
  if (!exactClip) {
    return std::nullopt;  // rounded or rotated clips cut into the area
  }
  if (clip) {
    area = intersect(area, *clip);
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

// A quad's vertices without their clip index (rows change with unrelated clips; the
// clip's own hash goes into the footprint instead).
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

template <typename Vertex>
ClipRect lastQuadBounds(const std::vector<Vertex>& vertices) {
  return quadBounds(&vertices[vertices.size() - 4]);
}

bool outside(const ClipRect& quad, const ClipRect& clip) {
  return quad.max.x <= clip.min.x || quad.max.y <= clip.min.y || quad.min.x >= clip.max.x || quad.min.y >= clip.max.y;
}

// The window-to-shape map as the shader reads it: two rows of (x, y, 1) coefficients.
std::pair<glm::vec3, glm::vec3> mapRows(const glm::mat3& m) { return {{m[0][0], m[1][0], m[2][0]}, {m[0][1], m[1][1], m[2][1]}}; }

}  // namespace

std::optional<ClipRect> DrawList::clipBounds(ClipId clip) const {
  if (clip == kNoClipId || indexOf(clip) >= clips_.size()) {
    return std::nullopt;
  }
  return clips_[indexOf(clip)].bounds;
}

ClipId DrawList::addClip(const Clip& clip) {
  Clip key = clip;
  key.parent = indexOf(clip.parent) < clips_.size() ? clip.parent : kNoClipId;
  const ClipId parent = key.parent;
  const std::uint64_t keyHash = hashValue(hashValue(hashValue(0, key.rect), key.parent), key.shape.value_or(ClipShape{}));
  if (const auto found = clipIds_.find(keyHash); found != clipIds_.end() && clips_[indexOf(found->second)].clip == key) {
    return found->second;
  }
  ClipInfo info{.clip = key, .bounds = clip.rect};
  std::uint64_t hash = hashValue(14695981039346656037ULL, clip.rect);
  if (clip.shape) {
    hash = hashValue(hash + 1, *clip.shape);
    info.exact = false;
  }
  // Depth: the shaders follow at most kMaxClipDepth levels; beyond, the chain is cut (the
  // rect, already cut to every parent's, still holds the outer levels' rectangles).
  int depth = 1;
  ClipId shaderParent = parent;
  if (parent != kNoClipId) {
    const ClipInfo& up = clips_[indexOf(parent)];
    info.bounds = intersect(info.bounds, up.bounds);
    hash = hashValue(hash, up.hash);
    info.exact = info.exact && up.exact;
    for (ClipId p = parent; p != kNoClipId; p = clips_[indexOf(p)].clip.parent) {
      ++depth;
    }
    if (depth > kMaxClipDepth) {
      shaderParent = kNoClipId;
    }
  }
  info.hash = hash;
  const auto id = static_cast<ClipId>(clips_.size());
  clips_.push_back(info);
  clipIds_[keyHash] = id;
  const auto [row0, row1] = clip.shape ? mapRows(clip.shape->toLocal) : std::pair{glm::vec3{0.0F}, glm::vec3{0.0F}};
  clipTexels_.push_back({info.bounds.min, info.bounds.max});
  clipTexels_.push_back({row0, static_cast<float>(indexOf(shaderParent))});
  clipTexels_.push_back({row1, clip.shape ? 1.0F : 0.0F});
  clipTexels_.push_back(clip.shape ? glm::vec4{clip.shape->halfSize, 0.0F, 0.0F} : glm::vec4{0.0F});
  clipTexels_.push_back(clip.shape ? clip.shape->radii : glm::vec4{0.0F});
  return id;
}

ClipId DrawList::clipFor(const std::optional<ClipRect>& rect, ClipId parent) {
  if (indexOf(parent) >= clips_.size()) {
    parent = kNoClipId;
  }
  if (!rect) {
    return parent;
  }
  if (parent != kNoClipId && intersect(*rect, clips_[indexOf(parent)].bounds) == clips_[indexOf(parent)].bounds) {
    return parent;  // the parent lies inside the rect: it adds nothing
  }
  // Runs of draws share their clip (the rows of one list): remember the last one.
  if (lastClip_ != kNoClipId && lastClipRect_ == *rect && lastClipParent_ == parent) {
    return lastClip_;
  }
  lastClip_ = addClip({.rect = *rect, .parent = parent});
  lastClipRect_ = *rect;
  lastClipParent_ = parent;
  return lastClip_;
}

template <typename Vertex>
bool DrawList::placeInClip(std::vector<Vertex>& vertices, ClipId clip) {
  if (clip != kNoClipId && outside(lastQuadBounds(vertices), clips_[indexOf(clip)].bounds)) {
    vertices.resize(vertices.size() - 4);  // it would draw nothing
    return false;
  }
  for (std::size_t i = vertices.size() - 4; i < vertices.size(); ++i) {
    vertices[i].clip = static_cast<float>(indexOf(clip));
  }
  return true;
}

std::uint32_t packPremultiplied(const glm::vec4& color, ColorBlending blending) {
  const float alpha = std::clamp(color.a, 0.0F, 1.0F);
  if (blending == ColorBlending::Linear && alpha > 0.0F && alpha < 1.0F) {
    const auto light = [&](float value) {
      return toByte(linearToSrgb(srgbToLinear(std::clamp(value, 0.0F, 1.0F)) * alpha));
    };
    return (toByte(alpha) << 24U) | (light(color.b) << 16U) | (light(color.g) << 8U) | light(color.r);
  }
  return (toByte(alpha) << 24U) | (toByte(color.b * alpha) << 16U) |
         (toByte(color.g * alpha) << 8U) | toByte(color.r * alpha);
}

void DrawList::addBox(const Box& box) {
  const auto quad = static_cast<std::uint32_t>(pendingBoxes_.size() / 4);
  const ClipId clip = clipFor(box.clip, box.clipId);
  const bool linearGradient = box.cornerColors && blending_ == ColorBlending::Linear;
  appendBox(box, linearGradient ? ColorBlending::Srgb : blending_, pendingBoxes_);
  if (!placeInClip(pendingBoxes_, clip)) {
    return;
  }
  if (linearGradient) {
    for (std::size_t i = pendingBoxes_.size() - 4; i < pendingBoxes_.size(); ++i) {
      pendingBoxes_[i].clip = -1.0F - pendingBoxes_[i].clip;
    }
  }
  const bool exact = clip == kNoClipId || clips_[indexOf(clip)].exact;
  items_.push_back({box.layer, box.stack, box.z, kSolidColorMaterial, QuadKind::Box, quad, clip, ImageId{},
                    opaqueArea(box, clipBounds(clip), exact)});
}

template <typename AddQuad>
void DrawList::addTiles(const Image& image, const ImagePixels& pixels, const AddQuad& add) {
  const SliceGrid grid = sliceGrid(image);
  const glm::vec2 region = glm::abs(glm::vec2{image.uv.z - image.uv.x, image.uv.w - image.uv.y});
  const glm::vec2 units = image.sourceSize * region;
  const glm::vec2 own = (pixels.size == glm::vec2{0.0F} ? image.sourceSize : pixels.size) * region;
  const float c = std::cos(image.rotation);
  const float s = std::sin(image.rotation);
  const glm::mat2 linear = glm::mat2{image.transform} * glm::mat2{c, s, -s, c};
  const bool upright = linear[0][1] == 0.0F && linear[1][0] == 0.0F;
  const glm::vec2 center = transformPoint(image.transform, image.center) * pixels.scale;
  std::array<AxisTiling, 2> axes;
  for (glm::length_t axis = 0; axis < 2; ++axis) {
    const SliceLines& lines = axis == 0 ? grid.x : grid.y;
    const float scale = glm::length(linear[axis]) * pixels.scale;
    AxisTiling& tiling = axes.at(static_cast<std::size_t>(axis));
    tiling = {.lines = lines, .screenScale = scale, .copy = (lines.source[2] - lines.source[1]) * units[axis] * grid.shrink};
    tiling.ownScale = own[axis] > 0.0F ? scale * units[axis] * grid.shrink / own[axis] : 0.0F;
    if (upright) {
      tiling.center = center[axis] * (linear[axis][axis] < 0.0F ? -1.0F : 1.0F);
    }
    planCopies(tiling, axis == 0 ? image.repeatX : image.repeatY);
  }
  if (std::min(axes[0].ownScale, axes[1].ownScale) <= 0.0F) {
    return;  // scaled to nothing
  }
  const float minification = std::max(axes[0].minification(), axes[1].minification());
  // The first copy and how many, across and down.
  const std::array middle{cutIntoSpans(axes[0], minification, spanScratch_[0]), cutIntoSpans(axes[1], minification, spanScratch_[1])};
  const auto& [columns, rows] = spanScratch_;
  const auto place = [&](float x, float y) {
    return transformPoint(image.transform, image.center + glm::vec2{(x * c) - (y * s), (x * s) + (y * c)});
  };
  const auto [firstColumn, tilesAcross] = middle[0];
  const auto [firstRow, tilesDown] = middle[1];
  const bool stretchMiddle = tilesAcross * tilesDown > static_cast<std::size_t>(kMaxRepeatedTiles);
  if (stretchMiddle) {
    const float left = grid.x.place[1];
    const float right = grid.x.place[2];
    const float top = grid.y.place[1];
    const float bottom = grid.y.place[2];
    add({place(left, top), place(right, top), place(right, bottom), place(left, bottom)},
        {grid.x.source[1], grid.y.source[1]}, {grid.x.source[2], grid.y.source[2]});
  }
  // Neighbors share their corners exactly, as with nine quads: `pointScratch_` holds those of the
  // line above and the line below the row, from left to right.
  const std::size_t width = columns.size() + 1;
  const auto addLine = [&](float y) {
    for (std::size_t i = 0; i < width; ++i) {
      pointScratch_.push_back(place(i < columns.size() ? columns[i].from : columns.back().to, y));
    }
  };
  pointScratch_.clear();
  if (columns.empty() || rows.empty()) {
    return;
  }
  addLine(rows.front().from);
  for (std::size_t row = 0; row < rows.size(); ++row) {
    addLine(rows[row].to);
    const bool inMiddle = row >= firstRow && row < firstRow + tilesDown;
    for (std::size_t column = 0; column < columns.size(); ++column) {
      if (stretchMiddle && inMiddle && column >= firstColumn && column < firstColumn + tilesAcross) {
        continue;
      }
      add({pointScratch_[column], pointScratch_[column + 1], pointScratch_[width + column + 1], pointScratch_[width + column]},
          {columns[column].sourceFrom, rows[row].sourceFrom}, {columns[column].sourceTo, rows[row].sourceTo});
    }
    pointScratch_.erase(pointScratch_.begin(), pointScratch_.begin() + static_cast<std::ptrdiff_t>(width));
  }
}

void DrawList::addImage(const Image& image, MaterialId material, glm::vec4 uvRect, const ImagePixels& pixels) {
  const ClipId clip = clipFor(image.clip, image.clipId);
  const std::uint32_t abgr = packPremultiplied(image.tint, blending_);
  const glm::vec2 origin{uvRect.x, uvRect.y};
  const glm::vec2 extent = glm::vec2{uvRect.z, uvRect.w} - origin;
  const glm::vec2 uvMin = origin + (glm::vec2{image.uv.x, image.uv.y} * extent);
  const glm::vec2 uvMax = origin + (glm::vec2{image.uv.z, image.uv.w} * extent);
  const auto add = [&](const std::array<glm::vec2, 4>& corners, glm::vec2 from, glm::vec2 to) {
    const auto quad = static_cast<std::uint32_t>(pendingImages_.size() / 4);
    const std::array<glm::vec2, 4> texcoords{{{from.x, from.y}, {to.x, from.y}, {to.x, to.y}, {from.x, to.y}}};
    for (std::size_t i = 0; i < 4; ++i) {
      pendingImages_.push_back({corners[i].x, corners[i].y, texcoords[i].x, texcoords[i].y, abgr});
    }
    if (placeInClip(pendingImages_, clip)) {
      items_.push_back({image.layer, image.stack, image.z, material, QuadKind::Image, quad, clip, image.image});
    }
  };
  if ((image.repeatX != ImageRepeat::Stretch || image.repeatY != ImageRepeat::Stretch) &&
      glm::all(glm::greaterThan(image.sourceSize, glm::vec2{0.0F}))) {
    addTiles(image, pixels, [&](const std::array<glm::vec2, 4>& corners, glm::vec2 from, glm::vec2 to) {
      add(corners, glm::mix(uvMin, uvMax, from), glm::mix(uvMin, uvMax, to));
    });
    return;
  }
  const bool sliced = glm::any(glm::greaterThan(image.slices, glm::vec4{0.0F})) &&
                      glm::all(glm::greaterThan(image.sourceSize, glm::vec2{0.0F}));
  if (!sliced) {
    add(placeCorners(image.center, image.size, image.rotation, image.transform), uvMin, uvMax);
    return;
  }
  // Neighboring quads share their corners exactly, so no seam shows between them, however
  // the image is turned.
  const SliceGrid grid = sliceGrid(image);
  std::array<std::array<glm::vec2, 4>, 4> points;  // [row][column]
  const float c = std::cos(image.rotation);
  const float s = std::sin(image.rotation);
  for (std::size_t row = 0; row < 4; ++row) {
    for (std::size_t column = 0; column < 4; ++column) {
      const glm::vec2 p{grid.x.place[column], grid.y.place[row]};
      const glm::vec2 rotated{(p.x * c) - (p.y * s), (p.x * s) + (p.y * c)};
      points[row][column] = transformPoint(image.transform, image.center + rotated);
    }
  }
  const auto texcoord = [&](std::size_t column, std::size_t row) {
    return glm::mix(uvMin, uvMax, glm::vec2{grid.x.source[column], grid.y.source[row]});
  };
  for (std::size_t row = 0; row < 3; ++row) {
    for (std::size_t column = 0; column < 3; ++column) {
      if (grid.x.place[column] == grid.x.place[column + 1] || grid.y.place[row] == grid.y.place[row + 1]) {
        continue;
      }
      add({points[row][column], points[row][column + 1], points[row + 1][column + 1], points[row + 1][column]},
          texcoord(column, row), texcoord(column + 1, row + 1));
    }
  }
}

void DrawList::addGlyphs(std::span<const GlyphQuad> glyphs, const glm::vec4& color,
                         std::uint8_t layer, float z, MaterialId material,
                         const glm::mat3& transform, std::optional<ClipRect> clip,
                         std::uint16_t stack, ClipId clipId) {
  const std::uint32_t abgr = packPremultiplied(color, blending_);
  const ClipId inside = glyphs.empty() ? kNoClipId : clipFor(clip, clipId);
  for (const GlyphQuad& glyph : glyphs) {
    const auto quad = static_cast<std::uint32_t>(pendingGlyphs_.size() / 4);
    appendGlyph(glyph, abgr, transform, pendingGlyphs_);
    if (!placeInClip(pendingGlyphs_, inside)) {
      continue;
    }
    items_.push_back({layer, stack, z, material, QuadKind::Glyph, quad, inside});
  }
}

void DrawList::addStroke(const PathDraw& draw) {
  if (draw.path == nullptr || !draw.stroke) {
    return;
  }
  const ClipId clip = clipFor(draw.clip, draw.clipId);
  strokeScratch_.clear();
  appendStrokeQuads(*draw.path, *draw.stroke, draw.transform, strokeScratch_, blending_);
  for (std::size_t first = 0; first < strokeScratch_.size(); first += 4) {
    const auto quad = static_cast<std::uint32_t>(pendingCurves_.size() / 4);
    pendingCurves_.insert(pendingCurves_.end(), strokeScratch_.begin() + static_cast<std::ptrdiff_t>(first),
                          strokeScratch_.begin() + static_cast<std::ptrdiff_t>(first + 4));
    if (placeInClip(pendingCurves_, clip)) {
      items_.push_back({draw.layer, draw.stack, draw.z, kSolidColorMaterial, QuadKind::Curve, quad, clip});
    }
  }
}

void DrawList::addImageStrip(std::span<const StripQuad> quads, const PathImage& draw, glm::vec4 uvRect,
                             MaterialId material) {
  const ClipId clip = clipFor(draw.clip, draw.clipId);
  const std::uint32_t abgr = packPremultiplied(draw.tint, blending_);
  const glm::vec2 origin{uvRect.x, uvRect.y};
  const glm::vec2 extent = glm::vec2{uvRect.z, uvRect.w} - origin;
  for (const StripQuad& strip : quads) {
    const auto quad = static_cast<std::uint32_t>(pendingImages_.size() / 4);
    for (std::size_t i = 0; i < 4; ++i) {
      const glm::vec2 p = transformPoint(draw.transform, strip.corners[i]);
      const glm::vec2 uv = origin + (strip.uv[i] * extent);
      pendingImages_.push_back({p.x, p.y, uv.x, uv.y, abgr});
    }
    if (placeInClip(pendingImages_, clip)) {
      items_.push_back({draw.layer, draw.stack, draw.z, material, QuadKind::Image, quad, clip, draw.image});
    }
  }
}

void DrawList::addMaterial(const MaterialBox& box, MaterialId texture, glm::vec4 uvRect) {
  const ClipId clip = clipFor(box.clip, box.clipId);
  const auto quad = static_cast<std::uint32_t>(pendingMaterials_.size() / 4);
  appendMaterial(box, uvRect, pendingMaterials_);
  if (placeInClip(pendingMaterials_, clip)) {
    materialUses_.push_back({.shader = box.material, .texture = texture, .image = box.image});
    items_.push_back({box.layer, box.stack, box.z, kSolidColorMaterial, QuadKind::Material, quad, clip});
  }
}

void DrawList::clear() {
  clips_.assign(1, ClipInfo{});  // row 0: no clip
  clipTexels_.assign(kClipTexels, glm::vec4{0.0F});
  clipIds_.clear();
  lastClip_ = kNoClipId;
  items_.clear();
  footprints_.clear();
  pendingBoxes_.clear();
  pendingGlyphs_.clear();
  pendingImages_.clear();
  pendingCurves_.clear();
  pendingMaterials_.clear();
  materialUses_.clear();
  boxVertices_.clear();
  glyphVertices_.clear();
  imageVertices_.clear();
  curveVertices_.clear();
  materialVertices_.clear();
  batches_.clear();
}

void DrawList::build(const ContentVersions& versions) {
  boxVertices_.clear();
  glyphVertices_.clear();
  imageVertices_.clear();
  curveVertices_.clear();
  materialVertices_.clear();
  batches_.clear();
  footprints_.clear();

  {
    PLUM_ZONE_SCOPED_N("DrawList sort");
    std::ranges::stable_sort(items_, [](const Item& a, const Item& b) {
      return std::tie(a.layer, a.stack, a.z, a.material) < std::tie(b.layer, b.stack, b.z, b.material);
    });
  }
  PLUM_ZONE_SCOPED_N("DrawList vertices and footprints");

  for (const Item& item : items_) {
    std::uint32_t quad = 0;
    // The footprint: a hash of what decides the quad's pixels, and where they can be.
    std::uint64_t hash = 14695981039346656037ULL;
    hash = hashValue(hash, item.kind);
    hash = hashValue(hash, item.layer);
    hash = hashValue(hash, item.stack);
    hash = hashValue(hash, item.material);
    hash = hashValue(hash, item.image);
    if (!versions.empty() && item.kind == QuadKind::Image) {
      if (const auto version = versions.find(item.image); version != versions.end()) {
        hash = hashValue(hash, version->second);
      }
    }
    ClipRect bounds;
    MaterialId material = item.material;
    MaterialHandle shader{};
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
      case QuadKind::Curve:
        quad = static_cast<std::uint32_t>(curveVertices_.size() / 4);
        copyQuad(pendingCurves_, item.quad, curveVertices_);
        hash = hashQuad(hash, &curveVertices_[std::size_t{quad} * 4]);
        bounds = quadBounds(&curveVertices_[std::size_t{quad} * 4]);
        break;
      case QuadKind::Material: {
        const MaterialUse& use = materialUses_[item.quad];
        material = use.texture;
        shader = use.shader;
        quad = static_cast<std::uint32_t>(materialVertices_.size() / 4);
        copyQuad(pendingMaterials_, item.quad, materialVertices_);
        hash = hashValue(hash, use.shader.id);
        hash = hashValue(hash, use.image ? std::uint64_t{indexOf(*use.image)} + 1 : std::uint64_t{0});
        if (const auto version = use.image ? versions.find(*use.image) : versions.end(); version != versions.end()) {
          hash = hashValue(hash, version->second);
        }
        hash = hashQuad(hash, &materialVertices_[std::size_t{quad} * 4]);
        bounds = quadBounds(&materialVertices_[std::size_t{quad} * 4]);
        break;
      }
    }
    if (item.clip != kNoClipId) {
      const ClipInfo& clip = clips_[indexOf(item.clip)];
      hash = hashValue(hash, clip.hash);
      bounds = intersect(bounds, clip.bounds);
    }
    footprints_.push_back({.hash = hash, .bounds = bounds, .opaque = item.opaque});
    const ClipRect quadBox = bounds;

    const bool startsBatch = batches_.empty() || batches_.back().kind != item.kind ||
                             batches_.back().layer != item.layer ||
                             batches_.back().material != material || batches_.back().shader != shader ||
                             batches_.back().quadCount == kMaxQuadsPerBatch;
    if (startsBatch) {
      batches_.push_back({.kind = item.kind, .layer = item.layer, .material = material, .firstQuad = quad, .bounds = quadBox, .shader = shader});
    }
    DrawBatch& batch = batches_.back();
    batch.bounds = {glm::min(batch.bounds.min, quadBox.min), glm::max(batch.bounds.max, quadBox.max)};
    ++batch.quadCount;
  }
}

}  // namespace plum
