// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>
#include <vector>

#include "plum/render/path.hpp"

namespace {

using plum::FlatSubpath;
using plum::Path;
using plum::PathSegment;
using plum::QuadCurve;

// Cox-de Boor evaluation of a B-spline, independent of Path::bspline's Bezier extraction.
float basis(const std::vector<float>& knots, int i, int degree, float u) {
  if (degree == 0) {
    return knots[i] <= u && u < knots[i + 1] ? 1.0F : 0.0F;
  }
  float value = 0.0F;
  const float left = knots[i + degree] - knots[i];
  if (left > 0.0F) {
    value += (u - knots[i]) / left * basis(knots, i, degree - 1, u);
  }
  const float right = knots[i + degree + 1] - knots[i + 1];
  if (right > 0.0F) {
    value += (knots[i + degree + 1] - u) / right * basis(knots, i + 1, degree - 1, u);
  }
  return value;
}

glm::vec2 deBoor(const std::vector<glm::vec2>& points, const std::vector<float>& knots, int degree, float u) {
  glm::vec2 sum{0.0F};
  for (std::size_t i = 0; i < points.size(); ++i) {
    sum += basis(knots, static_cast<int>(i), degree, u) * points[i];
  }
  return sum;
}

glm::vec2 cubicPoint(const PathSegment& s, float t) {
  const float u = 1.0F - t;
  return (u * u * u * s.p[0]) + (3.0F * u * u * t * s.p[1]) + (3.0F * u * t * t * s.p[2]) + (t * t * t * s.p[3]);
}

glm::vec2 cubicTangent(const PathSegment& s, float t) {
  const float u = 1.0F - t;
  return glm::normalize((3.0F * u * u * (s.p[1] - s.p[0])) + (6.0F * u * t * (s.p[2] - s.p[1])) +
                        (3.0F * t * t * (s.p[3] - s.p[2])));
}

void expectNear(glm::vec2 a, glm::vec2 b, float tolerance = 1e-3F) {
  EXPECT_NEAR(a.x, b.x, tolerance);
  EXPECT_NEAR(a.y, b.y, tolerance);
}

TEST(PathTest, SegmentsContinueFromTheCursorAndCloseWithALine) {
  Path path;
  path.moveTo({0, 0}).lineTo({10, 0}).quadTo({15, 5}, {10, 10}).close();
  ASSERT_EQ(path.subpaths().size(), 1U);
  const auto& segments = path.subpaths()[0].segments;
  ASSERT_EQ(segments.size(), 3U);
  EXPECT_EQ(segments[1].start(), glm::vec2(10, 0));
  EXPECT_EQ(segments[2].kind, PathSegment::Kind::Line);
  EXPECT_EQ(segments[2].end(), glm::vec2(0, 0));
  EXPECT_TRUE(path.subpaths()[0].closed);

  path.lineTo({0, 20});  // after close: a new subpath from the old start
  ASSERT_EQ(path.subpaths().size(), 2U);
  EXPECT_EQ(path.subpaths()[1].segments[0].start(), glm::vec2(0, 0));
}

TEST(PathTest, MoveToAloneAddsNoSubpath) {
  Path path;
  path.moveTo({1, 1}).moveTo({2, 2});
  EXPECT_TRUE(path.empty());
}

TEST(PathTest, ClampedCubicBSplineMatchesDeBoorAndHitsItsEnds) {
  const std::vector<glm::vec2> points{{0, 0}, {10, 30}, {30, -10}, {50, 20}, {60, 0}, {80, 40}};
  Path path;
  path.bspline(points, 3);
  ASSERT_EQ(path.subpaths().size(), 1U);
  const auto& segments = path.subpaths()[0].segments;
  ASSERT_EQ(segments.size(), 3U);  // n - degree spans
  expectNear(segments.front().start(), points.front());
  expectNear(segments.back().end(), points.back());

  const std::vector<float> knots{0, 0, 0, 0, 1, 2, 3, 3, 3, 3};
  for (std::size_t span = 0; span < segments.size(); ++span) {
    for (const float t : {0.0F, 0.3F, 0.7F}) {
      expectNear(cubicPoint(segments[span], t), deBoor(points, knots, 3, static_cast<float>(span) + t));
    }
    if (span > 0) {  // C1 across the joins
      expectNear(cubicTangent(segments[span - 1], 1.0F), cubicTangent(segments[span], 0.0F));
    }
  }
}

TEST(PathTest, ClosedBSplineIsASmoothLoop) {
  const std::vector<glm::vec2> points{{0, 0}, {40, 0}, {40, 40}, {0, 40}};
  Path path;
  path.bspline(points, 3, true);
  const auto& subpath = path.subpaths()[0];
  EXPECT_TRUE(subpath.closed);
  ASSERT_EQ(subpath.segments.size(), 4U);  // one span per control point
  expectNear(subpath.segments.back().end(), subpath.segments.front().start());
  expectNear(cubicTangent(subpath.segments.back(), 1.0F), cubicTangent(subpath.segments.front(), 0.0F));
  // Uniform cubic B-spline: the first span starts at (p0 + 4 p1 + p2) / 6.
  expectNear(subpath.segments.front().start(), (points[0] + (4.0F * points[1]) + points[2]) / 6.0F);
}

TEST(PathTest, DegreeOneBSplineIsThePolylineAndDegreeDropsForFewPoints) {
  const std::vector<glm::vec2> points{{0, 0}, {10, 0}, {10, 10}};
  Path polyline;
  polyline.bspline(points, 1);
  ASSERT_EQ(polyline.subpaths()[0].segments.size(), 2U);
  EXPECT_EQ(polyline.subpaths()[0].segments[1].kind, PathSegment::Kind::Line);
  expectNear(polyline.subpaths()[0].segments[0].end(), points[1]);

  Path quadratic;
  quadratic.bspline(points, 3);  // three points: degree 2, one quadratic through the ends
  ASSERT_EQ(quadratic.subpaths()[0].segments.size(), 1U);
  EXPECT_EQ(quadratic.subpaths()[0].segments[0].kind, PathSegment::Kind::Quadratic);
}

TEST(PathTest, FlattenMarksCornersOnlyWhereTangentsBreak) {
  Path path;
  path.moveTo({0, 0}).lineTo({10, 0}).lineTo({20, 0}).lineTo({20, 10});
  const auto flat = plum::flattenPath(path);
  ASSERT_EQ(flat.size(), 1U);
  ASSERT_EQ(flat[0].pieces.size(), 3U);
  EXPECT_TRUE(flat[0].pieces[0].corner);   // open start: a cap
  EXPECT_FALSE(flat[0].pieces[1].corner);  // straight on
  EXPECT_TRUE(flat[0].pieces[2].corner);   // 90 degrees
  EXPECT_FLOAT_EQ(flat[0].length, 30.0F);
  EXPECT_FLOAT_EQ(flat[0].pieces[2].start, 20.0F);
  expectNear(flat[0].pieces[0].curve.p1, {5, 0});  // lines: control point in the middle
}

TEST(PathTest, FlattenedCircleIsSmoothTurnLimitedAndHasItsLength) {
  Path path;
  path.addCircle({50, 50}, 40);
  const auto flat = plum::flattenPath(path, 0.01F);
  ASSERT_EQ(flat.size(), 1U);
  EXPECT_TRUE(flat[0].closed);
  EXPECT_NEAR(flat[0].length, 2.0F * std::numbers::pi_v<float> * 40.0F, 0.1F);
  for (const auto& piece : flat[0].pieces) {
    EXPECT_FALSE(piece.corner);
    const glm::vec2 a = glm::normalize(piece.curve.p1 - piece.curve.p0);
    const glm::vec2 b = glm::normalize(piece.curve.p2 - piece.curve.p1);
    EXPECT_LE(std::acos(std::clamp(glm::dot(a, b), -1.0F, 1.0F)), plum::kMaxPieceTurn + 1e-3F);
    for (const float t : {0.25F, 0.5F, 0.75F}) {
      EXPECT_NEAR(glm::length(plum::quadraticPoint(piece.curve, t) - glm::vec2{50, 50}), 40.0F, 0.05F);
    }
  }
}

TEST(PathTest, SamplePathWalksByLengthAndWrapsClosedSubpaths) {
  Path line;
  line.moveTo({0, 0}).lineTo({100, 0}).lineTo({100, 50});
  const FlatSubpath flat = plum::flattenPath(line)[0];
  const auto mid = plum::samplePath(flat, 30.0F);
  expectNear(mid.position, {30, 0});
  expectNear(mid.tangent, {1, 0});
  const auto down = plum::samplePath(flat, 120.0F);
  expectNear(down.position, {100, 20});
  expectNear(down.tangent, {0, 1});
  expectNear(plum::samplePath(flat, 500.0F).position, {100, 50});  // clamped

  Path circle;
  circle.addCircle({0, 0}, 10);
  const FlatSubpath loop = plum::flattenPath(circle, 0.001F)[0];
  expectNear(plum::samplePath(loop, loop.length * 1.25F).position, plum::samplePath(loop, loop.length * 0.25F).position);
  expectNear(plum::samplePath(loop, loop.length * 0.25F).position, {0, 10}, 0.01F);  // clockwise on screen
}

TEST(PathTest, ParameterAtInvertsLength) {
  const QuadCurve q{{0, 0}, {50, 80}, {100, 0}};
  const float total = plum::quadraticLength(q);
  for (const float fraction : {0.1F, 0.5F, 0.9F}) {
    const float t = plum::quadraticParameterAt(q, total * fraction);
    EXPECT_NEAR(plum::quadraticLength(q, t), total * fraction, total * 1e-4F);
  }
}

TEST(PathTest, QuadraticDistanceMatchesBruteForce) {
  std::mt19937 random{7};
  std::uniform_real_distribution<float> coordinate{-50.0F, 50.0F};
  const auto point = [&] { return glm::vec2{coordinate(random), coordinate(random)}; };
  for (int curve = 0; curve < 50; ++curve) {
    const QuadCurve q{point(), point(), point()};
    for (int sample = 0; sample < 20; ++sample) {
      const glm::vec2 p = point();
      float best = 1e30F;
      for (int i = 0; i <= 4000; ++i) {
        best = std::min(best, glm::length(plum::quadraticPoint(q, static_cast<float>(i) / 4000.0F) - p));
      }
      const auto found = plum::quadraticDistance(p, q);
      EXPECT_NEAR(found.distance, best, 0.02F);
      EXPECT_NEAR(glm::length(plum::quadraticPoint(q, found.t) - p), found.distance, 0.02F);
    }
  }
  // Straight curves (control point on the chord) take the line branch.
  const auto straight = plum::quadraticDistance({5, 3}, QuadCurve{{0, 0}, {5, 0}, {10, 0}});
  EXPECT_FLOAT_EQ(straight.distance, 3.0F);
  EXPECT_FLOAT_EQ(straight.t, 0.5F);
}

// Hand-drawn lines are made of these: the closed form alone was off by many pixels for some
// points (specks in the stroke). Every bend from straight to clearly curved.
TEST(PathTest, NearlyStraightQuadraticsHaveExactDistances) {
  std::mt19937 random(1);  // only few points were wrong: many random ones, the same every run
  const auto uniform = [&random](float lo, float hi) {
    return lo + ((hi - lo) * static_cast<float>(random()) / static_cast<float>(std::mt19937::max()));
  };
  const auto direction = [&uniform] {
    const float angle = uniform(0.0F, 2.0F * std::numbers::pi_v<float>);
    return glm::vec2{std::cos(angle), std::sin(angle)};
  };
  float worst = 0.0F;
  for (int i = 0; i < 100'000; ++i) {
    const float length = uniform(2.0F, 42.0F);
    const float bend = std::pow(10.0F, uniform(-4.0F, -0.5F));  // |p0 - 2 p1 + p2| / length
    const glm::vec2 end = length * direction();
    const QuadCurve q{{0, 0}, (end - (length * bend * direction())) * 0.5F, end};
    const float t = uniform(0.0F, 1.0F);
    const glm::vec2 tangent = glm::normalize(plum::quadraticDerivative(q, t));
    // Beside the curve, well within the radius of its bend: the point at `t` is the nearest.
    const float offset = uniform(-1.0F, 1.0F) * std::min(20.0F, 0.1F * length / bend);
    const glm::vec2 p = plum::quadraticPoint(q, t) + (offset * glm::vec2{-tangent.y, tangent.x});
    worst = std::max(worst, std::abs(plum::quadraticDistance(p, q).distance - std::abs(offset)));
  }
  EXPECT_LT(worst, 0.05F);  // pixels
}

TEST(PathTest, RoundedRectIsClosedAndControlBoundsCoverIt) {
  Path path;
  path.addRoundedRect({10, 20}, {110, 70}, 100.0F);  // radius fitted to 25
  const auto [lo, hi] = path.controlBounds();
  expectNear(lo, {10, 20});
  expectNear(hi, {110, 70});
  const auto flat = plum::flattenPath(path)[0];
  EXPECT_TRUE(flat.closed);
  EXPECT_NEAR(flat.length, (2.0F * 50.0F) + (std::numbers::pi_v<float> * 50.0F), 0.2F);  // a stadium
}

}  // namespace
