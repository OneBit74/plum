// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <limits>
#include <span>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "plum/text/glyph_outline.hpp"

namespace plum {

/// One segment of a Path: a line, a quadratic or a cubic Bezier from p[0]. Lines use p[0]
/// and p[1], quadratics p[0..2], cubics p[0..3].
struct PathSegment {
  enum class Kind : std::uint8_t { Line, Quadratic, Cubic };
  Kind kind{Kind::Line};
  glm::vec2 p[4]{};

  [[nodiscard]] glm::vec2 start() const { return p[0]; }
  [[nodiscard]] glm::vec2 end() const { return p[kind == Kind::Line ? 1 : kind == Kind::Quadratic ? 2 : 3]; }
  /// The points in use, from start() to end().
  [[nodiscard]] std::span<const glm::vec2> points() const {
    return std::span{p}.first(kind == Kind::Line ? 2U : kind == Kind::Quadratic ? 3U
                                                                                : 4U);
  }
  friend bool operator==(const PathSegment&, const PathSegment&) = default;
};

/// A connected run of segments, each starting where the one before it ends. A closed
/// subpath also joins its end to its start (with a line if they differ).
struct Subpath {
  std::vector<PathSegment> segments;
  bool closed{false};
  friend bool operator==(const Subpath&, const Subpath&) = default;
};

/// Geometry of curves and outlines in logical pixels (y down, like everything outside the
/// renderer): lines, quadratic and cubic Beziers and B-splines, in subpaths that may be
/// closed. Stroke it, fill it (IRenderer::drawPath) or place things along it
/// (flattenPath, samplePath). A value type; the renderer does not keep it.
class Path {
 public:
  /// Starts a new subpath at `p`.
  Path& moveTo(glm::vec2 p);
  /// These continue the current subpath (from (0, 0) if there is none yet).
  Path& lineTo(glm::vec2 p);
  Path& quadTo(glm::vec2 control, glm::vec2 p);
  Path& cubicTo(glm::vec2 control1, glm::vec2 control2, glm::vec2 p);
  /// Closes the current subpath (a line back to its start if needed); the next segment
  /// starts a new subpath at the same start point.
  Path& close();

  /// Adds a B-spline of `degree` (1 to 3; fewer control points lower it) as its own
  /// subpath, converted exactly to Bezier segments. Open splines use a clamped uniform knot
  /// vector, so the curve starts at the first control point and ends at the last; closed
  /// ones are periodic (uniform), a smooth loop near the control polygon. Degree 1 is the
  /// polyline through the points. Fewer than two points add nothing.
  Path& bspline(std::span<const glm::vec2> controlPoints, int degree = 3, bool closed = false);

  /// A circle as a closed subpath of four cubics, clockwise on screen.
  Path& addCircle(glm::vec2 center, float radius);
  /// A rectangle with rounded corners (radii fitted like Box::cornerRadii) as a closed
  /// subpath, clockwise on screen from the top-left corner.
  Path& addRoundedRect(glm::vec2 min, glm::vec2 max, float radius);

  [[nodiscard]] const std::vector<Subpath>& subpaths() const { return subpaths_; }
  [[nodiscard]] bool empty() const { return subpaths_.empty(); }
  /// Bounds of all control points (the curves lie inside); empty paths give (0, 0)-(0, 0).
  /// Kept up while the path is made: asking costs nothing.
  [[nodiscard]] std::pair<glm::vec2, glm::vec2> controlBounds() const {
    return empty() ? std::pair{glm::vec2{0.0F}, glm::vec2{0.0F}} : std::pair{lo_, hi_};
  }

  friend bool operator==(const Path& a, const Path& b) {
    return a.subpaths_ == b.subpaths_ && a.cursor_ == b.cursor_ && a.open_ == b.open_;
  }

 private:
  Subpath& current();
  Path& add(const PathSegment& segment);
  std::vector<Subpath> subpaths_;
  glm::vec2 lo_{std::numeric_limits<float>::max()};
  glm::vec2 hi_{std::numeric_limits<float>::lowest()};
  glm::vec2 cursor_{0.0F};
  bool open_{false};  // whether segments continue subpaths_.back()
};

/// One piece of a flattened subpath: a quadratic Bezier (straight lines have their
/// control point in the middle) with its place along the subpath.
struct PathPiece {
  QuadCurve curve;
  float start{};   // arc length of the subpath before curve.p0
  float length{};  // arc length of the piece
  /// Whether p0 lies on a corner: two segments of the Path meet there with tangents more
  /// than kCornerAngle apart (joins apply), or an open subpath starts there (caps apply).
  bool corner{false};
};

/// A subpath as quadratic pieces: cubics are approximated within the tolerance, and every
/// piece turns by at most kMaxPieceTurn (so a piece has one nearest point for every pixel
/// near it). Degenerate segments (zero length) are dropped.
struct FlatSubpath {
  std::vector<PathPiece> pieces;
  bool closed{false};
  float length{};
};

/// Tangent breaks below this many radians count as smooth (no join).
inline constexpr float kCornerAngle = 0.035F;  // 2 degrees
/// The most a flattened piece turns, in radians.
inline constexpr float kMaxPieceTurn = 0.7854F;  // 45 degrees

/// `tolerance`: the largest distance (path units) a piece may deviate from a cubic.
[[nodiscard]] std::vector<FlatSubpath> flattenPath(const Path& path, float tolerance = 0.05F);

/// A point on a subpath with its unit tangent (direction of travel).
struct PathSample {
  glm::vec2 position{0.0F};
  glm::vec2 tangent{1.0F, 0.0F};
};

/// The point `distance` along the subpath (clamped to [0, length]; closed subpaths wrap).
[[nodiscard]] PathSample samplePath(const FlatSubpath& subpath, float distance);

// Quadratic Bezier helpers (CPU; the curve shader computes the same).
[[nodiscard]] glm::vec2 quadraticPoint(const QuadCurve& q, float t);
[[nodiscard]] glm::vec2 quadraticDerivative(const QuadCurve& q, float t);
/// Arc length from t = 0 to `t` (Gauss-Legendre, exact enough for pieces that turn little).
[[nodiscard]] float quadraticLength(const QuadCurve& q, float t = 1.0F);
/// The parameter where the arc length from p0 reaches `length` (clamped to [0, 1]).
[[nodiscard]] float quadraticParameterAt(const QuadCurve& q, float length);
/// The two halves of `q` split at `t`.
[[nodiscard]] std::pair<QuadCurve, QuadCurve> splitQuadratic(const QuadCurve& q, float t);

/// Distance from `p` to the quadratic and the parameter of the nearest point (in [0, 1]).
struct CurveDistance {
  float distance{};
  float t{};
};
[[nodiscard]] CurveDistance quadraticDistance(glm::vec2 p, const QuadCurve& q);

}  // namespace plum
