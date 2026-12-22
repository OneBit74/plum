#include "plum/render/path.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace plum {
namespace {

constexpr float kKappa = 0.5522847498F;  // cubic control distance for a quarter circle

float cross(glm::vec2 a, glm::vec2 b) { return (a.x * b.y) - (a.y * b.x); }

glm::vec2 normalizeOr(glm::vec2 v, glm::vec2 fallback) {
  const float length = glm::length(v);
  return length > 1e-12F ? v / length : fallback;
}

// The direction a quadratic leaves p0 (at = 0) or arrives at p2 (at = 1), robust to a
// control point on an end.
glm::vec2 endTangent(const QuadCurve& q, int at) {
  const glm::vec2 chord = q.p2 - q.p0;
  if (at == 0) {
    return normalizeOr(q.p1 - q.p0, normalizeOr(chord, {1.0F, 0.0F}));
  }
  return normalizeOr(q.p2 - q.p1, normalizeOr(chord, {1.0F, 0.0F}));
}

float angleBetween(glm::vec2 a, glm::vec2 b) { return std::atan2(std::abs(cross(a, b)), glm::dot(a, b)); }

// Appends `q` split in halves until each piece turns by at most kMaxPieceTurn.
void appendTurnLimited(const QuadCurve& q, int depth, std::vector<QuadCurve>& out) {
  if (depth < 8 && angleBetween(endTangent(q, 0), endTangent(q, 1)) > kMaxPieceTurn) {
    const auto [first, second] = splitQuadratic(q, 0.5F);
    appendTurnLimited(first, depth + 1, out);
    appendTurnLimited(second, depth + 1, out);
    return;
  }
  out.push_back(q);
}

}  // namespace

Subpath& Path::current() {
  if (!open_) {
    subpaths_.emplace_back();
    open_ = true;
  }
  return subpaths_.back();
}

Path& Path::moveTo(glm::vec2 p) {
  open_ = false;
  cursor_ = p;
  return *this;
}

Path& Path::lineTo(glm::vec2 p) {
  current().segments.push_back({.kind = PathSegment::Kind::Line, .p = {cursor_, p}});
  cursor_ = p;
  return *this;
}

Path& Path::quadTo(glm::vec2 control, glm::vec2 p) {
  current().segments.push_back({.kind = PathSegment::Kind::Quadratic, .p = {cursor_, control, p}});
  cursor_ = p;
  return *this;
}

Path& Path::cubicTo(glm::vec2 control1, glm::vec2 control2, glm::vec2 p) {
  current().segments.push_back({.kind = PathSegment::Kind::Cubic, .p = {cursor_, control1, control2, p}});
  cursor_ = p;
  return *this;
}

Path& Path::close() {
  if (!open_ || subpaths_.back().segments.empty()) {
    return *this;
  }
  Subpath& subpath = subpaths_.back();
  const glm::vec2 start = subpath.segments.front().start();
  if (glm::length(cursor_ - start) > 1e-4F) {
    subpath.segments.push_back({.kind = PathSegment::Kind::Line, .p = {cursor_, start}});
  } else if (!subpath.segments.empty()) {
    // Snap the end onto the start so the loop is exactly closed.
    PathSegment& last = subpath.segments.back();
    last.p[last.kind == PathSegment::Kind::Line ? 1 : last.kind == PathSegment::Kind::Quadratic ? 2 : 3] = start;
  }
  subpath.closed = true;
  open_ = false;
  cursor_ = start;
  return *this;
}

Path& Path::bspline(std::span<const glm::vec2> controlPoints, int degree, bool closed) {
  const auto n = static_cast<int>(controlPoints.size());
  if (n < 2) {
    return *this;
  }
  const int d = std::clamp(degree, 1, 3) > n - 1 ? n - 1 : std::clamp(degree, 1, 3);
  std::vector<glm::vec2> points(controlPoints.begin(), controlPoints.end());
  std::vector<float> knots;
  int firstSpan = d;
  int lastSpan = n - 1;  // spans [knots[i], knots[i + 1]) for i in [firstSpan, lastSpan]
  if (!closed) {
    // Clamped: the ends repeat d + 1 times, so the curve starts and ends on the end points.
    for (int i = 0; i <= d; ++i) {
      knots.push_back(0.0F);
    }
    for (int k = 1; k < n - d; ++k) {
      knots.push_back(static_cast<float>(k));
    }
    for (int i = 0; i <= d; ++i) {
      knots.push_back(static_cast<float>(n - d));
    }
  } else {
    // Periodic: the first d points repeat at the end, uniform knots, n spans.
    for (int j = 0; j < d; ++j) {
      points.push_back(controlPoints[static_cast<std::size_t>(j)]);
    }
    const int count = static_cast<int>(points.size()) + d + 1;
    for (int k = 0; k < count; ++k) {
      knots.push_back(static_cast<float>(k));
    }
    lastSpan = n + d - 1;
  }

  // The blossom of span i at d arguments (de Boor's algorithm with one argument per level).
  const auto blossom = [&](int span, const std::array<float, 3>& args) {
    std::array<glm::vec2, 4> work{};
    for (int j = 0; j <= d; ++j) {
      work[static_cast<std::size_t>(j)] = points[static_cast<std::size_t>(span - d + j)];
    }
    for (int r = 1; r <= d; ++r) {
      for (int j = d; j >= r; --j) {
        const int k = span - d + j;
        const float lo = knots[static_cast<std::size_t>(k)];
        const float hi = knots[static_cast<std::size_t>(k + d + 1 - r)];
        const float alpha = hi > lo ? (args[static_cast<std::size_t>(r - 1)] - lo) / (hi - lo) : 0.0F;
        work[static_cast<std::size_t>(j)] =
            ((1.0F - alpha) * work[static_cast<std::size_t>(j - 1)]) + (alpha * work[static_cast<std::size_t>(j)]);
      }
    }
    return work[static_cast<std::size_t>(d)];
  };

  bool started = false;
  for (int span = firstSpan; span <= lastSpan; ++span) {
    const float lo = knots[static_cast<std::size_t>(span)];
    const float hi = knots[static_cast<std::size_t>(span + 1)];
    if (hi <= lo) {
      continue;
    }
    // Bezier control point j of the span: the blossom at (lo x (d - j), hi x j).
    std::array<glm::vec2, 4> bezier{};
    for (int j = 0; j <= d; ++j) {
      std::array<float, 3> args{};
      for (int r = 0; r < d; ++r) {
        args[static_cast<std::size_t>(r)] = r < d - j ? lo : hi;
      }
      bezier[static_cast<std::size_t>(j)] = blossom(span, args);
    }
    if (!started) {
      moveTo(bezier[0]);
      started = true;
    }
    switch (d) {
      case 1: lineTo(bezier[1]); break;
      case 2: quadTo(bezier[1], bezier[2]); break;
      default: cubicTo(bezier[1], bezier[2], bezier[3]); break;
    }
  }
  if (closed) {
    close();
  } else {
    open_ = false;  // the spline is a subpath of its own
  }
  return *this;
}

Path& Path::addCircle(glm::vec2 center, float radius) {
  const float k = radius * kKappa;
  moveTo(center + glm::vec2{radius, 0.0F});
  cubicTo(center + glm::vec2{radius, k}, center + glm::vec2{k, radius}, center + glm::vec2{0.0F, radius});
  cubicTo(center + glm::vec2{-k, radius}, center + glm::vec2{-radius, k}, center + glm::vec2{-radius, 0.0F});
  cubicTo(center + glm::vec2{-radius, -k}, center + glm::vec2{-k, -radius}, center + glm::vec2{0.0F, -radius});
  cubicTo(center + glm::vec2{k, -radius}, center + glm::vec2{radius, -k}, center + glm::vec2{radius, 0.0F});
  return close();
}

Path& Path::addRoundedRect(glm::vec2 min, glm::vec2 max, float radius) {
  const glm::vec2 lo = glm::min(min, max);
  const glm::vec2 hi = glm::max(min, max);
  const float r = std::clamp(radius, 0.0F, std::min(hi.x - lo.x, hi.y - lo.y) * 0.5F);
  const float k = r * (1.0F - kKappa);
  moveTo({lo.x + r, lo.y});
  lineTo({hi.x - r, lo.y});
  if (r > 0.0F) {
    cubicTo({hi.x - k, lo.y}, {hi.x, lo.y + k}, {hi.x, lo.y + r});
  }
  lineTo({hi.x, hi.y - r});
  if (r > 0.0F) {
    cubicTo({hi.x, hi.y - k}, {hi.x - k, hi.y}, {hi.x - r, hi.y});
  }
  lineTo({lo.x + r, hi.y});
  if (r > 0.0F) {
    cubicTo({lo.x + k, hi.y}, {lo.x, hi.y - k}, {lo.x, hi.y - r});
  }
  lineTo({lo.x, lo.y + r});
  if (r > 0.0F) {
    cubicTo({lo.x, lo.y + k}, {lo.x + k, lo.y}, {lo.x + r, lo.y});
  }
  return close();
}

std::pair<glm::vec2, glm::vec2> Path::controlBounds() const {
  glm::vec2 lo{std::numeric_limits<float>::max()};
  glm::vec2 hi{std::numeric_limits<float>::lowest()};
  bool any = false;
  for (const Subpath& subpath : subpaths_) {
    for (const PathSegment& segment : subpath.segments) {
      const int count = segment.kind == PathSegment::Kind::Line ? 2 : segment.kind == PathSegment::Kind::Quadratic ? 3 : 4;
      for (int i = 0; i < count; ++i) {
        lo = glm::min(lo, segment.p[i]);
        hi = glm::max(hi, segment.p[i]);
        any = true;
      }
    }
  }
  return any ? std::pair{lo, hi} : std::pair{glm::vec2{0.0F}, glm::vec2{0.0F}};
}

std::vector<FlatSubpath> flattenPath(const Path& path, float tolerance) {
  tolerance = std::max(tolerance, 1e-4F);
  std::vector<FlatSubpath> result;
  for (const Subpath& subpath : path.subpaths()) {
    FlatSubpath flat;
    flat.closed = subpath.closed;
    std::vector<QuadCurve> curves;
    std::vector<QuadCurve> pieces;
    for (const PathSegment& segment : subpath.segments) {
      curves.clear();
      switch (segment.kind) {
        case PathSegment::Kind::Line:
          curves.push_back({segment.p[0], (segment.p[0] + segment.p[1]) * 0.5F, segment.p[1]});
          break;
        case PathSegment::Kind::Quadratic:
          curves.push_back({segment.p[0], segment.p[1], segment.p[2]});
          break;
        case PathSegment::Kind::Cubic:
          appendCubicAsQuadratics(segment.p[0], segment.p[1], segment.p[2], segment.p[3], tolerance, curves);
          break;
      }
      bool first = true;
      for (const QuadCurve& curve : curves) {
        pieces.clear();
        appendTurnLimited(curve, 0, pieces);
        for (const QuadCurve& piece : pieces) {
          const float length = quadraticLength(piece);
          if (length <= 1e-5F) {
            continue;  // nothing to draw; its neighbours meet anyway
          }
          // Corners are only possible where segments of the Path meet.
          bool corner = false;
          if (first && !flat.pieces.empty()) {
            corner = angleBetween(endTangent(flat.pieces.back().curve, 1), endTangent(piece, 0)) > kCornerAngle;
          }
          first = false;
          flat.pieces.push_back({.curve = piece, .start = flat.length, .length = length, .corner = corner});
          flat.length += length;
        }
      }
    }
    if (flat.pieces.empty()) {
      continue;
    }
    if (flat.closed) {
      flat.pieces.front().corner =
          angleBetween(endTangent(flat.pieces.back().curve, 1), endTangent(flat.pieces.front().curve, 0)) > kCornerAngle;
    } else {
      flat.pieces.front().corner = true;
    }
    result.push_back(std::move(flat));
  }
  return result;
}

PathSample samplePath(const FlatSubpath& subpath, float distance) {
  if (subpath.pieces.empty()) {
    return {};
  }
  if (subpath.closed && subpath.length > 0.0F) {
    distance = std::fmod(distance, subpath.length);
    if (distance < 0.0F) {
      distance += subpath.length;
    }
  }
  distance = std::clamp(distance, 0.0F, subpath.length);
  const auto it = std::ranges::upper_bound(subpath.pieces, distance, {}, &PathPiece::start);
  const PathPiece& piece = it == subpath.pieces.begin() ? subpath.pieces.front() : *std::prev(it);
  const float t = quadraticParameterAt(piece.curve, distance - piece.start);
  const glm::vec2 derivative = quadraticDerivative(piece.curve, t);
  return {quadraticPoint(piece.curve, t),
          normalizeOr(derivative, normalizeOr(piece.curve.p2 - piece.curve.p0, {1.0F, 0.0F}))};
}

glm::vec2 quadraticPoint(const QuadCurve& q, float t) {
  const float u = 1.0F - t;
  return (u * u * q.p0) + (2.0F * u * t * q.p1) + (t * t * q.p2);
}

glm::vec2 quadraticDerivative(const QuadCurve& q, float t) {
  return (2.0F * (1.0F - t) * (q.p1 - q.p0)) + (2.0F * t * (q.p2 - q.p1));
}

float quadraticLength(const QuadCurve& q, float t) {
  // 5-point Gauss-Legendre on [0, t].
  static constexpr std::array<float, 5> kNodes{-0.9061798459F, -0.5384693101F, 0.0F, 0.5384693101F, 0.9061798459F};
  static constexpr std::array<float, 5> kWeights{0.2369268851F, 0.4786286705F, 0.5688888889F, 0.4786286705F,
                                                 0.2369268851F};
  const float half = t * 0.5F;
  float sum = 0.0F;
  for (std::size_t i = 0; i < kNodes.size(); ++i) {
    sum += kWeights[i] * glm::length(quadraticDerivative(q, half * (kNodes[i] + 1.0F)));
  }
  return sum * half;
}

float quadraticParameterAt(const QuadCurve& q, float length) {
  const float total = quadraticLength(q);
  if (total <= 0.0F || length <= 0.0F) {
    return 0.0F;
  }
  if (length >= total) {
    return 1.0F;
  }
  // Newton steps kept inside a shrinking bracket (bisection when a step leaves it).
  float lo = 0.0F;
  float hi = 1.0F;
  float t = length / total;
  for (int i = 0; i < 12; ++i) {
    const float error = quadraticLength(q, t) - length;
    if (std::abs(error) < 1e-5F * total) {
      break;
    }
    (error > 0.0F ? hi : lo) = t;
    const float speed = glm::length(quadraticDerivative(q, t));
    const float next = speed > 1e-12F ? t - (error / speed) : -1.0F;
    t = next > lo && next < hi ? next : (lo + hi) * 0.5F;
  }
  return t;
}

std::pair<QuadCurve, QuadCurve> splitQuadratic(const QuadCurve& q, float t) {
  const glm::vec2 a = glm::mix(q.p0, q.p1, t);
  const glm::vec2 b = glm::mix(q.p1, q.p2, t);
  const glm::vec2 m = glm::mix(a, b, t);
  return {QuadCurve{q.p0, a, m}, QuadCurve{m, b, q.p2}};
}

CurveDistance quadraticDistance(glm::vec2 p, const QuadCurve& q) {
  // Keep in step with curveDistance() in shaders/fs_curve.sc: the nearest point solves a
  // cubic (Inigo Quilez's closed form). The cubic loses its precision as the curve
  // straightens (it divides by |b|^2), so gently bent curves take Newton steps from the
  // nearest point of their chord instead, which is exact for straight ones.
  const glm::vec2 a = q.p1 - q.p0;
  const glm::vec2 b = q.p0 - (2.0F * q.p1) + q.p2;
  const glm::vec2 chord = q.p2 - q.p0;
  const glm::vec2 d = q.p0 - p;
  const float chord2 = glm::dot(chord, chord);
  const float bb = glm::dot(b, b);
  if (bb <= 0.03F * chord2 || bb < 1e-12F) {
    float t = chord2 > 0.0F ? std::clamp(-glm::dot(d, chord) / chord2, 0.0F, 1.0F) : 0.0F;
    for (int i = 0; i < 3 && chord2 > 0.0F; ++i) {
      const glm::vec2 v = d + (((a * 2.0F) + (b * t)) * t);
      const glm::vec2 speed = (a + (b * t)) * 2.0F;
      const float speed2 = glm::dot(speed, speed);
      // Far on the inner side of the bend the slope can vanish: keep the steps bounded.
      const float slope = std::max(speed2 + (2.0F * glm::dot(v, b)), 0.25F * speed2);
      t = std::clamp(t - (glm::dot(v, speed) / slope), 0.0F, 1.0F);
    }
    return {glm::length(d + (((a * 2.0F) + (b * t)) * t)), t};
  }
  const glm::vec2 c = a * 2.0F;
  const float kk = 1.0F / bb;
  const float kx = kk * glm::dot(a, b);
  const float ky = kk * ((2.0F * glm::dot(a, a)) + glm::dot(d, b)) / 3.0F;
  const float kz = kk * glm::dot(d, a);
  const float pp = ky - (kx * kx);
  const float q3 = (kx * ((2.0F * kx * kx) - (3.0F * ky))) + kz;
  const float h = (q3 * q3) + (4.0F * pp * pp * pp);
  const auto at = [&](float t) {
    const glm::vec2 v = d + ((c + (b * t)) * t);
    return glm::dot(v, v);
  };
  if (h >= 0.0F) {
    const float root = std::sqrt(h);
    const glm::vec2 x = (glm::vec2{root, -root} - q3) * 0.5F;
    const glm::vec2 uv = glm::sign(x) * glm::pow(glm::abs(x), glm::vec2{1.0F / 3.0F});
    const float t = std::clamp(uv.x + uv.y - kx, 0.0F, 1.0F);
    return {std::sqrt(at(t)), t};
  }
  const float z = std::sqrt(-pp);
  const float v = std::acos(std::clamp(q3 / (pp * z * 2.0F), -1.0F, 1.0F)) / 3.0F;
  const float m = std::cos(v);
  const float n = std::sin(v) * 1.732050808F;
  const float t1 = std::clamp(((m + m) * z) - kx, 0.0F, 1.0F);
  const float t2 = std::clamp(((-n - m) * z) - kx, 0.0F, 1.0F);
  const float d1 = at(t1);
  const float d2 = at(t2);
  return d1 <= d2 ? CurveDistance{std::sqrt(d1), t1} : CurveDistance{std::sqrt(d2), t2};
}

}  // namespace plum
