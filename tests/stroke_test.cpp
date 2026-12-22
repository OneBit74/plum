// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <vector>

#include "curve_reference.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/render/draw_list.hpp"

namespace {

using namespace plum;
namespace ref = plum::curve_reference;

constexpr int kSize = 120;
constexpr float kHalf = 128.0F / 255.0F;  // alpha 0.5 as the vertices carry it

ref::Image strokeImage(const Path& path, const Stroke& stroke, const glm::mat3& transform = glm::mat3{1.0F}) {
  DrawList list;
  list.addStroke({.path = &path, .stroke = stroke, .transform = transform});
  list.build();
  return ref::render(list, kSize, kSize);
}

float alphaAt(const ref::Image& image, float x, float y) {
  return image.at(static_cast<int>(x), static_cast<int>(y)).a;
}

float maxAlpha(const ref::Image& image) {
  float best = 0.0F;
  for (const glm::vec4& p : image.pixels) {
    best = std::max(best, p.a);
  }
  return best;
}

// Distance from p to the polyline through `points`.
float polylineDistance(glm::vec2 p, const std::vector<glm::vec2>& points) {
  float best = 1e30F;
  for (std::size_t i = 0; i + 1 < points.size(); ++i) {
    const glm::vec2 a = points[i];
    const glm::vec2 ab = points[i + 1] - a;
    const float t = std::clamp(glm::dot(p - a, ab) / glm::dot(ab, ab), 0.0F, 1.0F);
    best = std::min(best, glm::length(p - (a + (ab * t))));
  }
  return best;
}

TEST(StrokeTest, StraightLineCoversItsBandWithAntialiasedEdges) {
  Path path;
  path.moveTo({10, 50}).lineTo({90, 50});
  const auto image = strokeImage(path, {.width = 10});
  EXPECT_NEAR(alphaAt(image, 50, 50), 1.0F, 1e-4F);
  EXPECT_NEAR(alphaAt(image, 50, 54), 1.0F, 1e-4F);   // pixel 54..55: inside
  EXPECT_NEAR(alphaAt(image, 50, 55), 0.0F, 1e-4F);   // 55..56: outside
  EXPECT_NEAR(alphaAt(image, 50, 45), 1.0F, 1e-4F);
  EXPECT_NEAR(alphaAt(image, 50, 44), 0.0F, 1e-4F);
  EXPECT_NEAR(alphaAt(image, 89, 50), 1.0F, 1e-4F);   // butt end at x = 90
  EXPECT_NEAR(alphaAt(image, 90, 50), 0.0F, 1e-4F);
  EXPECT_NEAR(alphaAt(image, 10, 50), 1.0F, 1e-4F);
  EXPECT_NEAR(alphaAt(image, 9, 50), 0.0F, 1e-4F);
}

TEST(StrokeTest, HalfPixelEdgesGetHalfCoverageAndHairlinesTheirWidth) {
  Path path;
  path.moveTo({10, 50.5F}).lineTo({90, 50.5F});
  const auto wide = strokeImage(path, {.width = 5});  // 48..53
  EXPECT_NEAR(alphaAt(wide, 50, 48), 1.0F, 1e-4F);
  EXPECT_NEAR(alphaAt(wide, 50, 47), 0.0F, 1e-4F);
  const auto thin = strokeImage(path, {.width = 0.25F});
  EXPECT_NEAR(alphaAt(thin, 50, 50), 0.25F, 0.01F);
}

TEST(StrokeTest, CapsEndTheStrokeAtTheEndPointHalfAWidthPastItOrRound) {
  Path path;
  path.moveTo({20, 50}).lineTo({80, 50});
  const auto square = strokeImage(path, {.width = 20, .cap = LineCap::Square});
  EXPECT_NEAR(alphaAt(square, 89, 59), 1.0F, 1e-4F);  // the square's corner
  EXPECT_NEAR(alphaAt(square, 90, 50), 0.0F, 1e-4F);
  const auto round = strokeImage(path, {.width = 20, .cap = LineCap::Round});
  EXPECT_NEAR(alphaAt(round, 88, 50), 1.0F, 1e-4F);
  EXPECT_NEAR(alphaAt(round, 88, 58), 0.0F, 1e-4F);  // outside the half circle
  EXPECT_NEAR(alphaAt(round, 11, 50), 1.0F, 1e-4F);
}

class JoinTest : public ::testing::TestWithParam<LineJoin> {};

// A half transparent polyline with a sharp corner: no pixel gets more than one layer of
// the stroke (the pieces split the shared area), and the band is covered without gaps.
TEST_P(JoinTest, TranslucentCornersBlendOnce) {
  const std::vector<glm::vec2> points{{10, 100}, {60, 30}, {110, 100}};
  Path path;
  path.moveTo(points[0]).lineTo(points[1]).lineTo(points[2]);
  const Stroke stroke{.width = 16, .color = {1, 0, 0, 0.5F}, .join = GetParam()};
  const auto image = strokeImage(path, stroke);
  EXPECT_LE(maxAlpha(image), kHalf + 1e-4F);
  for (int y = 0; y < kSize; ++y) {
    for (int x = 0; x < kSize; ++x) {
      const glm::vec2 center{static_cast<float>(x) + 0.5F, static_cast<float>(y) + 0.5F};
      // Below the outer corner, which each join shapes differently (JoinsShapeTheOuterCorner).
      if (polylineDistance(center, points) < 7.0F && center.y > 27.0F && center.y < 90.0F) {
        ASSERT_NEAR(image.at(x, y).a, kHalf, 1e-4F) << x << ", " << y;
      }
    }
  }
}

INSTANTIATE_TEST_SUITE_P(Joins, JoinTest, ::testing::Values(LineJoin::Miter, LineJoin::Round, LineJoin::Bevel));

TEST(StrokeTest, JoinsShapeTheOuterCorner) {
  Path path;
  path.moveTo({10, 100}).lineTo({60, 30}).lineTo({110, 100});
  // The corner turns by about 109 degrees: the miter tip reaches w / cos(54.5) = 13.8 above.
  const glm::vec2 tip{60.0F, 30.0F - 10.0F};
  const auto miter = strokeImage(path, {.width = 16, .join = LineJoin::Miter});
  EXPECT_NEAR(alphaAt(miter, tip.x, tip.y), 1.0F, 1e-4F);
  const auto round = strokeImage(path, {.width = 16, .join = LineJoin::Round});
  EXPECT_NEAR(alphaAt(round, tip.x, tip.y), 0.0F, 1e-4F);
  EXPECT_NEAR(alphaAt(round, 60, 23), 1.0F, 1e-4F);  // within the round join (radius 8)
  const auto bevel = strokeImage(path, {.width = 16, .join = LineJoin::Bevel});
  EXPECT_NEAR(alphaAt(bevel, 60, 23), 0.0F, 1e-4F);  // the bevel line is 8 cos(54.5) = 4.6 above
  EXPECT_NEAR(alphaAt(bevel, 60, 26), 1.0F, 1e-4F);
  const auto limited = strokeImage(path, {.width = 16, .join = LineJoin::Miter, .miterLimit = 1.5F});
  EXPECT_NEAR(alphaAt(limited, 60, 23), 0.0F, 1e-4F);  // beyond the limit: beveled
}

// A smooth curve flattened into many pieces: half transparent, it is covered once.
TEST(StrokeTest, SmoothCurvesHaveNoSeamsBetweenPieces) {
  const std::vector<glm::vec2> control{{10, 100}, {20, 10}, {60, 110}, {100, 10}, {110, 60}};
  Path path;
  path.bspline(control, 3);
  const auto image = strokeImage(path, {.width = 12, .color = {0, 0, 1, 0.5F}, .cap = LineCap::Round});
  EXPECT_LE(maxAlpha(image), kHalf + 1e-4F);
  const auto flat = flattenPath(path, 0.01F)[0];
  for (float s = 0.0F; s <= flat.length; s += 0.5F) {
    const auto sample = flattenPath(path, 0.01F)[0];
    const PathSample at = samplePath(sample, s);
    const glm::vec2 normal{-at.tangent.y, at.tangent.x};
    for (const float offset : {-4.0F, 0.0F, 4.0F}) {
      const glm::vec2 p = at.position + (normal * offset);
      EXPECT_NEAR(alphaAt(image, p.x, p.y), kHalf, 1e-4F) << s;
    }
  }
}

TEST(StrokeTest, DashesFollowTheArcLengthAndTheirOffset) {
  Path path;
  path.moveTo({10, 50}).lineTo({110, 50});
  const auto dashed = strokeImage(path, {.width = 6, .dashes = {10, 10}});
  EXPECT_NEAR(alphaAt(dashed, 15, 50), 1.0F, 1e-4F);   // s = 5: dash
  EXPECT_NEAR(alphaAt(dashed, 25, 50), 0.0F, 1e-4F);   // s = 15: gap
  EXPECT_NEAR(alphaAt(dashed, 35, 50), 1.0F, 1e-4F);
  const auto shifted = strokeImage(path, {.width = 6, .dashes = {10, 10}, .dashOffset = 10});
  EXPECT_NEAR(alphaAt(shifted, 15, 50), 0.0F, 1e-4F);
  EXPECT_NEAR(alphaAt(shifted, 25, 50), 1.0F, 1e-4F);
  // Zero-length dashes with round caps: dots of the stroke's width every 10 units.
  const auto dots = strokeImage(path, {.width = 6, .cap = LineCap::Round, .dashes = {0, 10}});
  EXPECT_NEAR(alphaAt(dots, 20, 50), 1.0F, 0.05F);   // s = 10: a dot's center
  EXPECT_NEAR(alphaAt(dots, 25, 50), 0.0F, 1e-4F);
  EXPECT_NEAR(alphaAt(dots, 20, 51), 1.0F, 1e-4F);
  EXPECT_NEAR(alphaAt(dots, 20, 52), 0.5F + (3.0F - std::hypot(0.5F, 2.5F)), 1e-4F);  // the dot's rim
  // Odd counts repeat: {10} is dash 10, gap 10.
  const auto odd = strokeImage(path, {.width = 6, .dashes = {10}});
  EXPECT_NEAR(alphaAt(odd, 25, 50), 0.0F, 1e-4F);
}

TEST(StrokeTest, DashesContinueAroundCurvesAndCorners) {
  Path path;
  path.moveTo({10, 20}).lineTo({60, 20}).lineTo({60, 110});
  const auto image = strokeImage(path, {.width = 4, .dashes = {20, 10}});
  // s = 50 at the corner; the pattern restarts every 30: s 60..80 is a dash (y 30..50).
  EXPECT_NEAR(alphaAt(image, 60, 40), 1.0F, 1e-4F);
  EXPECT_NEAR(alphaAt(image, 60, 55), 0.0F, 1e-4F);  // s 85: gap
}

TEST(StrokeTest, WidthAndColorStopsVaryAlongTheSubpath) {
  Path path;
  path.moveTo({10, 60}).lineTo({110, 60});
  const Stroke stroke{.width = 1,
                      .colors = {{0.0F, {1, 0, 0, 1}}, {1.0F, {0, 0, 1, 1}}},
                      .widths = {{0.0F, 0.0F}, {0.5F, 20.0F}, {1.0F, 0.0F}}};
  const auto image = strokeImage(path, stroke);
  EXPECT_NEAR(alphaAt(image, 60, 68), 1.0F, 1e-3F);  // width 20 in the middle
  EXPECT_NEAR(alphaAt(image, 60, 69), 0.9F, 1e-3F);  // at x = 60.5 the width is 19.8
  EXPECT_NEAR(alphaAt(image, 60, 70), 0.0F, 1e-3F);
  EXPECT_NEAR(alphaAt(image, 35, 64), 1.0F, 1e-2F);  // width 10 a quarter along
  EXPECT_NEAR(alphaAt(image, 35, 66), 0.0F, 1e-3F);
  const glm::vec4 middle = image.at(60, 60);
  EXPECT_NEAR(middle.r, 0.5F, 0.01F);
  EXPECT_NEAR(middle.b, 0.5F, 0.01F);
}

TEST(StrokeTest, TransformScalesTheStrokeAndKeepsEdgesOnePixelWide) {
  Path path;
  path.moveTo({5, 25}).lineTo({45, 25});
  const auto image = strokeImage(path, {.width = 4}, affine2D({0, 0}, 0.0F, {2.0F, 2.0F}));
  EXPECT_NEAR(alphaAt(image, 50, 53), 1.0F, 1e-4F);  // 46..54 at twice the size
  EXPECT_NEAR(alphaAt(image, 50, 54), 0.0F, 1e-4F);
}

TEST(StrokeTest, QuadsOutsideTheClipAreDroppedAndBatchTogether) {
  Path path;
  path.moveTo({10, 10}).lineTo({100, 10}).lineTo({100, 100});
  DrawList list;
  list.addStroke({.path = &path, .stroke = Stroke{.width = 4}, .clip = ClipRect{{0, 0}, {50, 50}}});
  list.addStroke({.path = &path, .stroke = Stroke{.width = 4}, .z = 1});
  list.build();
  EXPECT_EQ(list.curveVertices().size(), 3U * 4U);  // the clipped stroke keeps its first piece
  ASSERT_EQ(list.batches().size(), 1U);
  EXPECT_EQ(list.batches()[0].kind, QuadKind::Curve);
  EXPECT_EQ(list.batches()[0].quadCount, 3U);
}

TEST(StrokeTest, StopsInterpolateAndHoldBeyondTheEnds) {
  const std::vector<ColorStop> colors{{0.25F, {1, 0, 0, 1}}, {0.75F, {0, 0, 1, 1}}};
  EXPECT_EQ(colorAt(colors, 0.0F, {}), glm::vec4(1, 0, 0, 1));
  EXPECT_EQ(colorAt(colors, 0.5F, {}), glm::vec4(0.5F, 0, 0.5F, 1));
  EXPECT_EQ(colorAt(colors, 1.0F, {}), glm::vec4(0, 0, 1, 1));
  EXPECT_EQ(colorAt({}, 0.5F, glm::vec4{0.25F}), glm::vec4{0.25F});
  EXPECT_FLOAT_EQ(widthAt({{0.0F, 2.0F}, {1.0F, 4.0F}}, 0.5F, 1.0F), 3.0F);
}

}  // namespace
