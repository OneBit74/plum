// SPDX-License-Identifier: MPL-2.0
// Whether a point is on a path's fill or stroke, for the pointer.
#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>
#include <vector>

#include "path_math.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/render/path.hpp"
#include "plum/render/stroke.hpp"
#include "stroke_geometry.hpp"

namespace plum {
namespace {

// How often the segment crosses the ray from `at` to the right, downwards ones counted
// positive. A curve whose control points all lie on one side of `at` crosses like the line
// between its ends; the others are halved until that holds.
int crossings(std::span<const glm::vec2> points, glm::vec2 at, int depth) {
  glm::vec2 lo = points.front();
  glm::vec2 hi = points.front();
  for (const glm::vec2 p : points) {
    lo = glm::min(lo, p);
    hi = glm::max(hi, p);
  }
  if (at.y < lo.y || at.y > hi.y || at.x > hi.x) {
    return 0;
  }
  const glm::vec2 a = points.front();
  const glm::vec2 b = points.back();
  if (at.x < lo.x || points.size() == 2 || depth == 0) {
    const int through = static_cast<int>(b.y > at.y) - static_cast<int>(a.y > at.y);
    const bool right = at.x < lo.x || (through != 0 && a.x + ((at.y - a.y) / (b.y - a.y) * (b.x - a.x)) > at.x);
    return right ? through : 0;
  }
  // De Casteljau at the middle: the left edge of the triangle is the first half, the right
  // edge the second.
  glm::vec2 work[4]{};
  glm::vec2 first[4]{};
  glm::vec2 second[4]{};
  const std::size_t n = points.size();
  std::ranges::copy(points, static_cast<glm::vec2*>(work));
  for (std::size_t level = 0; level < n; ++level) {
    first[level] = work[0];
    second[n - 1 - level] = work[n - 1 - level];
    for (std::size_t i = 0; i + level + 1 < n; ++i) {
      work[i] = (work[i] + work[i + 1]) * 0.5F;
    }
  }
  return crossings({static_cast<const glm::vec2*>(first), n}, at, depth - 1) +
         crossings({static_cast<const glm::vec2*>(second), n}, at, depth - 1);
}

bool insideFill(const Path& path, glm::vec2 point) {
  constexpr int kHalvings = 20;  // then a curve is a line, whatever its size on a screen
  int winding = 0;
  for (const Subpath& subpath : path.subpaths()) {
    for (const PathSegment& segment : subpath.segments) {
      winding += crossings(segment.points(), point, kHalvings);
    }
    if (!subpath.segments.empty()) {
      const glm::vec2 closing[2]{subpath.segments.back().end(), subpath.segments.front().start()};
      winding += crossings(closing, point, 0);
    }
  }
  return winding != 0;
}

// Whether any segment's control points come within `reach` of the point.
bool comesNear(const Path& path, glm::vec2 point, float reach) {
  for (const Subpath& subpath : path.subpaths()) {
    for (const PathSegment& segment : subpath.segments) {
      glm::vec2 lo = segment.p[0];
      glm::vec2 hi = segment.p[0];
      for (const glm::vec2 p : segment.points()) {
        lo = glm::min(lo, p);
        hi = glm::max(hi, p);
      }
      if (point.x >= lo.x - reach && point.y >= lo.y - reach && point.x <= hi.x + reach && point.y <= hi.y + reach) {
        return true;
      }
    }
  }
  return false;
}

// What a join adds past the ends of the two pieces that meet in a corner; `off` is the point
// seen from there. The same shapes as jointEnd() in stroke.cpp gives the shader.
bool inJoin(glm::vec2 tIn, glm::vec2 tOut, glm::vec2 off, float halfWidth, const Stroke& stroke) {
  if (glm::dot(tIn, off) < 0.0F || glm::dot(tOut, off) > 0.0F) {
    return false;  // beside one of the pieces, not between their ends
  }
  if (stroke.join == LineJoin::Round) {
    return glm::length(off) <= halfWidth;
  }
  if (std::abs(cross(tIn, off)) > halfWidth || std::abs(cross(tOut, off)) > halfWidth) {
    return false;
  }
  const float turned = cross(tIn, tOut);
  const float angle = std::atan2(std::abs(turned), glm::dot(tIn, tOut));
  const float cosHalf = std::cos(angle * 0.5F);
  const bool bevel = stroke.join == LineJoin::Bevel ? angle > kBevelMinAngle
                                                    : 1.0F / std::max(cosHalf, 1e-4F) > stroke.miterLimit;
  if (!bevel) {
    return true;
  }
  const glm::vec2 across = tIn + tOut;  // its normal on the outer side
  const glm::vec2 outer = normalizeOr(turned >= 0.0F ? glm::vec2{across.y, -across.x} : glm::vec2{-across.y, across.x}, tIn);
  return glm::dot(outer, off) <= halfWidth * cosHalf;
}

// What a cap adds past an open end; `outward` points away from the stroke.
bool inCap(glm::vec2 outward, glm::vec2 off, float halfWidth, LineCap cap) {
  const float past = glm::dot(outward, off);
  switch (cap) {
    case LineCap::Round:
      return glm::length(off) <= halfWidth;
    case LineCap::Square:
      return past >= 0.0F && past <= halfWidth && std::abs(cross(outward, off)) <= halfWidth;
    case LineCap::Butt:
      break;
  }
  return false;
}

bool onStroke(const FlatSubpath& subpath, const Stroke& stroke, glm::vec2 point) {
  const auto halfWidthAt = [&](float distance) {
    return std::max(widthAt(stroke.widths, subpath.length > 0.0F ? distance / subpath.length : 0.0F, stroke.width), 0.0F) *
           0.5F;
  };
  const std::size_t count = subpath.pieces.size();
  for (std::size_t i = 0; i < count; ++i) {
    const PathPiece& piece = subpath.pieces[i];
    const QuadCurve& q = piece.curve;
    const CurveDistance nearest = quadraticDistance(point, q);
    const float along = stroke.widths.empty() ? 0.0F : quadraticLength(q, nearest.t);
    const glm::vec2 tStart = endTangent(q, 0);
    const glm::vec2 tEnd = endTangent(q, 1);
    // Past an end the piece's band goes on only where the next one does, in a smooth joint.
    const bool pastStart = nearest.t <= 0.0F && glm::dot(tStart, point - q.p0) < 0.0F;
    const bool pastEnd = nearest.t >= 1.0F && glm::dot(tEnd, point - q.p2) > 0.0F;
    const PathPiece* next = i + 1 < count ? &subpath.pieces[i + 1] : subpath.closed ? &subpath.pieces.front()
                                                                                    : nullptr;
    const bool openEnd = (pastStart && piece.corner) || (pastEnd && (next == nullptr || next->corner));
    if (!openEnd && nearest.distance <= halfWidthAt(piece.start + along)) {
      return true;
    }
    if (i == 0 && !subpath.closed && inCap(-tStart, point - q.p0, halfWidthAt(0.0F), stroke.cap)) {
      return true;
    }
    const float endWidth = halfWidthAt(piece.start + piece.length);
    if (next == nullptr ? inCap(tEnd, point - q.p2, endWidth, stroke.cap)
                        : next->corner && inJoin(tEnd, endTangent(next->curve, 0), point - q.p2, endWidth, stroke)) {
      return true;
    }
  }
  return false;
}

// Whether the curves come within `reach` window pixels of the point.
bool withinReach(const FlatSubpath& subpath, glm::vec2 point, float reach, const glm::mat2& toWindow) {
  return std::ranges::any_of(subpath.pieces, [&](const PathPiece& piece) {
    const QuadCurve& q = piece.curve;
    const QuadCurve seen{toWindow * (q.p0 - point), toWindow * (q.p1 - point), toWindow * (q.p2 - point)};
    return quadraticDistance(glm::vec2{0.0F}, seen).distance <= reach;
  });
}

}  // namespace

bool hitsPath(const Path& path, bool fill, const Stroke* stroke, glm::vec2 point, float grabWidth,
              const glm::mat3& transform) {
  // Most paths lie elsewhere: their bounds tell.
  const auto [lo, hi] = path.controlBounds();
  const auto within = [&](float reach) {
    return point.x >= lo.x - reach && point.y >= lo.y - reach && point.x <= hi.x + reach && point.y <= hi.y + reach;
  };
  if (path.empty()) {
    return false;
  }
  if (fill && within(0.0F) && insideFill(path, point)) {
    return true;
  }
  const float halfWidth = stroke != nullptr ? widestWidth(*stroke) * 0.5F : 0.0F;
  const float shrink = minScale(transform);
  if (halfWidth <= 0.0F || shrink <= 1e-6F) {
    return false;
  }
  const float grab = grabWidth * 0.5F;
  const float corners = std::max(stroke->join == LineJoin::Miter ? stroke->miterLimit : 1.0F, std::numbers::sqrt2_v<float>);
  const float reach = std::max(halfWidth * corners, grab / shrink);
  if (!within(reach) || !comesNear(path, point, reach)) {
    return false;
  }
  const std::vector<FlatSubpath> flat = flattenPath(path, 0.1F / maxScale(transform));
  return std::ranges::any_of(flat, [&](const FlatSubpath& subpath) {
    return onStroke(subpath, *stroke, point) || (grab > 0.0F && withinReach(subpath, point, grab, glm::mat2{transform}));
  });
}

}  // namespace plum
