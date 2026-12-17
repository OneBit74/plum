#include "engine/render/path_fill.hpp"

#include <algorithm>
#include <cstring>
#include <limits>
#include <vector>

#include "engine/render/affine2d.hpp"

namespace engine {
namespace {

// Largest singular value of the transform's linear part.
float maxScale(const glm::mat3& m) {
  const float a = m[0][0];
  const float b = m[1][0];
  const float c = m[0][1];
  const float d = m[1][1];
  const float sumSquares = (a * a) + (b * b) + (c * c) + (d * d);
  const float det = (a * d) - (b * c);
  const float root = std::sqrt(std::max((sumSquares * sumSquares) - (4.0F * det * det), 0.0F));
  return std::sqrt(std::max((sumSquares + root) * 0.5F, 0.0F));
}

std::uint64_t hashOutline(const GlyphOutline& outline) {
  std::uint64_t hash = 14695981039346656037ULL;
  for (const auto& contour : outline.contours) {
    for (const QuadCurve& curve : contour) {
      std::uint64_t words[3];
      std::memcpy(words, &curve, sizeof words);
      for (const std::uint64_t word : words) {
        hash = (hash ^ word) * 1099511628211ULL;
        hash ^= hash >> 29U;
      }
    }
    hash = (hash ^ 0x9e3779b97f4a7c15ULL) * 1099511628211ULL;  // contour break
  }
  return hash;
}

bool sameOutline(const GlyphOutline& a, const GlyphOutline& b) {
  if (a.contours.size() != b.contours.size()) {
    return false;
  }
  for (std::size_t i = 0; i < a.contours.size(); ++i) {
    if (a.contours[i].size() != b.contours[i].size() ||
        std::memcmp(a.contours[i].data(), b.contours[i].data(), a.contours[i].size() * sizeof(QuadCurve)) != 0) {
      return false;
    }
  }
  return true;
}

std::size_t curveCount(const GlyphOutline& outline) {
  std::size_t count = 0;
  for (const auto& contour : outline.contours) {
    count += contour.size();
  }
  return count;
}

}  // namespace

FillOutline fillOutline(const Path& path, float tolerance) {
  FillOutline result;
  const std::vector<FlatSubpath> flat = flattenPath(path, tolerance);
  glm::vec2 lo{std::numeric_limits<float>::max()};
  glm::vec2 hi{std::numeric_limits<float>::lowest()};
  for (const FlatSubpath& subpath : flat) {
    for (const PathPiece& piece : subpath.pieces) {
      for (const glm::vec2 p : {piece.curve.p0, piece.curve.p1, piece.curve.p2}) {
        lo = glm::min(lo, p);
        hi = glm::max(hi, p);
      }
    }
  }
  const float half = std::max(hi.x - lo.x, hi.y - lo.y) * 0.5F;
  if (flat.empty() || !(half > 0.0F)) {
    return result;
  }
  result.center = (lo + hi) * 0.5F;
  result.scale = 1.0F / half;
  const auto map = [&](glm::vec2 p) {
    return glm::vec2{(p.x - result.center.x) * result.scale, (result.center.y - p.y) * result.scale};
  };
  for (const FlatSubpath& subpath : flat) {
    std::vector<QuadCurve>& contour = result.outline.contours.emplace_back();
    for (const PathPiece& piece : subpath.pieces) {
      contour.push_back({map(piece.curve.p0), map(piece.curve.p1), map(piece.curve.p2)});
    }
    // Filling closes open subpaths with a line.
    const glm::vec2 end = contour.back().p2;
    const glm::vec2 start = contour.front().p0;
    if (end != start) {
      contour.push_back({end, (end + start) * 0.5F, start});
    }
  }
  return result;
}

std::optional<GlyphQuad> PathFills::quadFor(const Path& path, const glm::mat3& transform) {
  const float stretch = maxScale(transform);
  const float shrink = minScale(transform);
  if (stretch <= 1e-6F || shrink <= 1e-6F) {
    return std::nullopt;
  }
  FillOutline fill = fillOutline(path, 0.1F / stretch);
  if (fill.scale <= 0.0F) {
    return std::nullopt;
  }
  const std::uint64_t hash = hashOutline(fill.outline);
  const SlugGlyph* glyph = nullptr;
  for (auto [it, end] = entries_.equal_range(hash); it != end; ++it) {
    if (sameOutline(it->second.outline, fill.outline)) {
      it->second.lastUsed = frame_;
      glyph = it->second.glyph;
      break;
    }
  }
  if (glyph == nullptr) {
    glyph = &set_.add(fill.outline);
    const std::size_t curves = curveCount(fill.outline);
    entries_.emplace(hash, Entry{.outline = std::move(fill.outline), .glyph = glyph, .lastUsed = frame_, .curves = curves});
  }
  if (glyph->empty) {
    return std::nullopt;
  }
  // One window pixel of dilation around the outline's bounds, for antialiasing.
  const float dilation = fill.scale / shrink;
  const glm::vec4& b = glyph->bounds;
  GlyphQuad quad{.emMin = {b.x - dilation, b.y - dilation}, .emMax = {b.z + dilation, b.w + dilation}, .glyph = glyph};
  quad.screenMin = {fill.center.x + (quad.emMin.x / fill.scale), fill.center.y - (quad.emMax.y / fill.scale)};
  quad.screenMax = {fill.center.x + (quad.emMax.x / fill.scale), fill.center.y - (quad.emMin.y / fill.scale)};
  return quad;
}

void PathFills::beginFrame() {
  ++frame_;
  // Fills drawn in the last frame stay; when the others hold most of the data and it has
  // grown past a few rows, rebuild from the drawn ones (moving or morphing shapes add a
  // glyph per frame).
  std::size_t live = 0;
  std::size_t total = 0;
  for (const auto& [hash, entry] : entries_) {
    total += entry.curves;
    if (entry.lastUsed + 1 >= frame_) {
      live += entry.curves;
    }
  }
  const SlugFontData& data = set_.data();
  if (data.curveRows + data.bandRows <= 4 || live * 2 > total) {
    return;
  }
  std::unordered_multimap<std::uint64_t, Entry> kept;
  set_.clear();
  for (auto& [hash, entry] : entries_) {
    if (entry.lastUsed + 1 >= frame_) {
      entry.glyph = &set_.add(entry.outline);
      kept.emplace(hash, std::move(entry));
    }
  }
  entries_ = std::move(kept);
}

}  // namespace engine
