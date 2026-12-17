#include <algorithm>
#include <array>
#include <cmath>

#include "engine/render/affine2d.hpp"
#include "stroke_geometry.hpp"

namespace engine {
namespace {

constexpr float kBevelMinAngle = 0.1745F;  // 10 degrees: smaller corners bevel invisibly

float cross(glm::vec2 a, glm::vec2 b) { return (a.x * b.y) - (a.y * b.x); }
glm::vec2 perp(glm::vec2 v) { return {-v.y, v.x}; }

glm::vec2 normalizeOr(glm::vec2 v, glm::vec2 fallback) {
  const float length = glm::length(v);
  return length > 1e-12F ? v / length : fallback;
}

glm::vec2 tangentAt(const QuadCurve& q, int at) {
  const glm::vec2 chord = normalizeOr(q.p2 - q.p0, {1.0F, 0.0F});
  return at == 0 ? normalizeOr(q.p1 - q.p0, chord) : normalizeOr(q.p2 - q.p1, chord);
}

// Larger singular value of the transform's linear part: how much it stretches at most.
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

// The shape of one end of a piece, in path coordinates (made local when written).
struct EndShape {
  float mode{0.0F};     // 0 round, 1 squared off (measured from the tangent line)
  glm::vec4 cut{0.0F};  // keep dot(p, xy) <= z; w kind
  glm::vec4 limit{0.0F};
  float reach{0.0F};    // how far the end's shape may reach from the curve
};

glm::vec4 halfPlane(glm::vec2 normal, glm::vec2 through, float offset, float kind) {
  return {normal, glm::dot(through, normal) + offset, kind};
}

// The end of a piece at a joint J between the incoming tangent tIn and the outgoing tOut.
// Both pieces split the shared area along the bisector (a hard cut, so every pixel goes
// to exactly one piece); corners add the join's shape.
EndShape jointEnd(glm::vec2 tIn, glm::vec2 tOut, glm::vec2 joint, float halfWidth, bool corner,
                  const Stroke& stroke, bool incoming) {
  glm::vec2 split = tIn + tOut;
  split = glm::length(split) > 1e-3F ? glm::normalize(split) : tIn;
  EndShape end;
  end.cut = halfPlane(incoming ? split : -split, joint, 0.0F, 1.0F);
  end.reach = halfWidth;
  if (!corner || stroke.join == LineJoin::Round) {
    return end;  // the pieces' round ends meet in a round join
  }
  end.mode = 1.0F;
  const float angle = std::atan2(std::abs(cross(tIn, tOut)), glm::dot(tIn, tOut));
  const float cosHalf = std::cos(angle * 0.5F);
  const float miterRatio = 1.0F / std::max(cosHalf, 1e-4F);
  const bool bevel = stroke.join == LineJoin::Bevel ? angle > kBevelMinAngle : miterRatio > stroke.miterLimit;
  if (!bevel) {
    end.reach = halfWidth * miterRatio;  // the miter tip
    return end;
  }
  // The bevel line joins the two outer corners; its normal is the outer bisector.
  const float turn = cross(tIn, tOut) >= 0.0F ? 1.0F : -1.0F;
  const glm::vec2 outer = normalizeOr((-turn * perp(tIn)) + (-turn * perp(tOut)), tIn);
  end.limit = halfPlane(outer, joint, halfWidth * cosHalf, 2.0F);
  return end;
}

EndShape capEnd(glm::vec2 outward, glm::vec2 point, float halfWidth, LineCap cap) {
  EndShape end;
  end.reach = halfWidth;
  switch (cap) {
    case LineCap::Round:
      break;
    case LineCap::Butt:
      end.mode = 1.0F;
      end.cut = halfPlane(outward, point, 0.0F, 2.0F);
      break;
    case LineCap::Square:
      end.mode = 1.0F;
      end.cut = halfPlane(outward, point, halfWidth, 2.0F);
      end.reach = halfWidth * 1.4143F;
      break;
  }
  return end;
}

// The dash pattern as four lengths (all 0: solid).
glm::vec4 dashPattern(const std::vector<float>& dashes) {
  std::vector<float> values = dashes;
  if (values.size() % 2 == 1) {
    values.insert(values.end(), dashes.begin(), dashes.end());
  }
  if (values.empty() || values.size() > 4) {
    return glm::vec4{0.0F};
  }
  float sum = 0.0F;
  for (const float value : values) {
    if (!(value >= 0.0F) || !std::isfinite(value)) {
      return glm::vec4{0.0F};
    }
    sum += value;
  }
  if (sum <= 0.0F) {
    return glm::vec4{0.0F};
  }
  values.resize(4, 0.0F);
  return {values[0], values[1], values[2], values[3]};
}

// The subpath's pieces split where width or color stops fall inside them, so each piece
// interpolates between its ends exactly.
std::vector<PathPiece> splitAtStops(const FlatSubpath& subpath, const Stroke& stroke) {
  std::vector<float> cuts;
  if (stroke.colors.size() > 1) {
    for (const ColorStop& stop : stroke.colors) {
      cuts.push_back(stop.offset * subpath.length);
    }
  }
  if (stroke.widths.size() > 1) {
    for (const WidthStop& stop : stroke.widths) {
      cuts.push_back(stop.offset * subpath.length);
    }
  }
  std::ranges::sort(cuts);
  std::vector<PathPiece> pieces;
  for (const PathPiece& original : subpath.pieces) {
    PathPiece rest = original;
    for (const float at : cuts) {
      const float into = at - rest.start;
      if (into <= 1e-3F || into >= rest.length - 1e-3F) {
        continue;
      }
      const float t = quadraticParameterAt(rest.curve, into);
      const auto [head, tail] = splitQuadratic(rest.curve, t);
      pieces.push_back({.curve = head, .start = rest.start, .length = into, .corner = rest.corner});
      rest = {.curve = tail, .start = at, .length = rest.length - into, .corner = false};
    }
    pieces.push_back(rest);
  }
  return pieces;
}

}  // namespace

glm::vec4 colorAt(const std::vector<ColorStop>& stops, float offset, glm::vec4 fallback) {
  if (stops.empty()) {
    return fallback;
  }
  if (offset <= stops.front().offset) {
    return stops.front().color;
  }
  for (std::size_t i = 1; i < stops.size(); ++i) {
    if (offset <= stops[i].offset) {
      const float span = stops[i].offset - stops[i - 1].offset;
      const float f = span > 0.0F ? (offset - stops[i - 1].offset) / span : 1.0F;
      return glm::mix(stops[i - 1].color, stops[i].color, f);
    }
  }
  return stops.back().color;
}

float widthAt(const std::vector<WidthStop>& stops, float offset, float fallback) {
  if (stops.empty()) {
    return fallback;
  }
  if (offset <= stops.front().offset) {
    return stops.front().width;
  }
  for (std::size_t i = 1; i < stops.size(); ++i) {
    if (offset <= stops[i].offset) {
      const float span = stops[i].offset - stops[i - 1].offset;
      const float f = span > 0.0F ? (offset - stops[i - 1].offset) / span : 1.0F;
      return glm::mix(stops[i - 1].width, stops[i].width, f);
    }
  }
  return stops.back().width;
}

void appendStrokeQuads(const Path& path, const Stroke& stroke, const glm::mat3& transform,
                       std::vector<CurveVertex>& out) {
  const float stretch = maxScale(transform);
  const float shrink = minScale(transform);
  if (stretch <= 1e-6F || shrink <= 1e-6F) {
    return;
  }
  const float pixel = 1.0F / shrink;  // path units per window pixel, at least
  const glm::vec4 dashes = dashPattern(stroke.dashes);
  const float dashCap = static_cast<float>(stroke.cap);  // Butt 0, Round 1, Square 2

  for (const FlatSubpath& subpath : flattenPath(path, 0.1F / stretch)) {
    const std::vector<PathPiece> pieces = splitAtStops(subpath, stroke);
    const std::size_t count = pieces.size();
    const auto halfWidthAt = [&](float distance) {
      const float offset = subpath.length > 0.0F ? distance / subpath.length : 0.0F;
      return std::max(widthAt(stroke.widths, offset, stroke.width), 0.0F) * 0.5F;
    };
    const auto colorAtLength = [&](float distance) {
      return colorAt(stroke.colors, subpath.length > 0.0F ? distance / subpath.length : 0.0F, stroke.color);
    };
    for (std::size_t i = 0; i < count; ++i) {
      const PathPiece& piece = pieces[i];
      const QuadCurve& q = piece.curve;
      const float startLength = piece.start;
      const float endLength = piece.start + piece.length;
      const float w0 = halfWidthAt(startLength);
      const float w1 = halfWidthAt(endLength);
      if (std::max(w0, w1) <= 0.0F) {
        continue;
      }
      const glm::vec2 t0 = tangentAt(q, 0);
      const glm::vec2 t1 = tangentAt(q, 1);

      EndShape start;
      if (i > 0 || subpath.closed) {
        const PathPiece& previous = pieces[(i + count - 1) % count];
        start = jointEnd(tangentAt(previous.curve, 1), t0, q.p0, w0, piece.corner, stroke, false);
      } else {
        start = capEnd(-t0, q.p0, w0, stroke.cap);
      }
      EndShape end;
      if (i + 1 < count || subpath.closed) {
        const PathPiece& next = pieces[(i + 1) % count];
        end = jointEnd(t1, tangentAt(next.curve, 0), q.p2, w1, next.corner, stroke, true);
      } else {
        end = capEnd(t1, q.p2, w1, stroke.cap);
      }

      // A rectangle along the chord around the control points, grown by the reach of the
      // width and the ends plus a pixel for antialiasing.
      const glm::vec2 b = q.p1 - q.p0;
      const glm::vec2 c = q.p2 - q.p0;
      const glm::vec2 u = normalizeOr(c, t0);
      const glm::vec2 v = perp(u);
      glm::vec2 lo{std::min({0.0F, glm::dot(b, u), glm::dot(c, u)}), std::min({0.0F, glm::dot(b, v), glm::dot(c, v)})};
      glm::vec2 hi{std::max({0.0F, glm::dot(b, u), glm::dot(c, u)}), std::max({0.0F, glm::dot(b, v), glm::dot(c, v)})};
      const float grow = std::max({start.reach, end.reach, w0, w1}) + pixel;
      lo -= grow;
      hi += grow;
      const std::array<glm::vec2, 4> corners{{(lo.x * u) + (lo.y * v), (hi.x * u) + (lo.y * v),
                                              (hi.x * u) + (hi.y * v), (lo.x * u) + (hi.y * v)}};

      const auto local = [&](glm::vec4 plane) {
        return plane.w > 0.0F ? glm::vec4{plane.x, plane.y, plane.z - glm::dot(q.p0, glm::vec2{plane}), plane.w}
                              : glm::vec4{0.0F};
      };
      CurveVertex vertex{
          .curve = {b, c},
          .widths = {w0, w1, start.mode + (2.0F * end.mode), dashCap},
          .startCut = local(start.cut),
          .endCut = local(end.cut),
          .startLimit = local(start.limit),
          .endLimit = local(end.limit),
          .arc = {startLength + stroke.dashOffset, 2.0F * glm::length(b), 2.0F * glm::length(q.p2 - q.p1), piece.length},
          .dashes = dashes,
          .startAbgr = packPremultiplied(colorAtLength(startLength)),
          .endAbgr = packPremultiplied(colorAtLength(endLength)),
      };
      for (const glm::vec2 corner : corners) {
        const glm::vec2 window = transformPoint(transform, q.p0 + corner);
        vertex.x = window.x;
        vertex.y = window.y;
        vertex.local = corner;
        out.push_back(vertex);
      }
    }
  }
}

}  // namespace engine
