// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <cmath>
#include <random>
#include <vector>

#include "plum/render/affine2d.hpp"
#include "plum/render/path_fill.hpp"
#include "slug_reference.hpp"

namespace {

using namespace plum;

// Coverage of a fill at a point in path units, through the Slug reference (hard edges).
float coverageAt(PathFills& fills, const Path& path, glm::vec2 point) {
  const auto quad = fills.quadFor(path, glm::mat3{1.0F});
  if (!quad) {
    return 0.0F;
  }
  // Path units to em: the quad's screen and em rectangles (em y up).
  const glm::vec2 f = (point - quad->screenMin) / (quad->screenMax - quad->screenMin);
  const glm::vec2 em{glm::mix(quad->emMin.x, quad->emMax.x, f.x), glm::mix(quad->emMax.y, quad->emMin.y, f.y)};
  return slug_reference::render(fills.data(), *quad->glyph, em, glm::vec2{1e5F});
}

TEST(PathFillTest, OutlineIsNormalizedWithYUpAndClosesOpenSubpaths) {
  Path path;
  path.moveTo({10, 20}).lineTo({110, 20}).lineTo({110, 70});  // open: closed by a line
  const FillOutline fill = fillOutline(path);
  EXPECT_EQ(fill.center, glm::vec2(60, 45));
  EXPECT_FLOAT_EQ(fill.scale, 1.0F / 50.0F);
  ASSERT_EQ(fill.outline.contours.size(), 1U);
  const auto& contour = fill.outline.contours[0];
  ASSERT_EQ(contour.size(), 3U);
  EXPECT_EQ(contour[0].p0, glm::vec2(-1.0F, 0.5F));  // top-left: y up
  EXPECT_EQ(contour[2].p2, contour[0].p0);
  EXPECT_EQ(fillOutline(Path{}).scale, 0.0F);
}

TEST(PathFillTest, FillsCoverTheInsideWithNonzeroWinding) {
  PathFills fills;
  Path circle;
  circle.addCircle({50, 50}, 40);
  EXPECT_FLOAT_EQ(coverageAt(fills, circle, {50, 50}), 1.0F);
  EXPECT_FLOAT_EQ(coverageAt(fills, circle, {50, 89}), 1.0F);
  EXPECT_FLOAT_EQ(coverageAt(fills, circle, {12, 12}), 0.0F);  // inside the bounds, outside the circle

  // Same direction: the overlap stays filled. Opposite direction: a hole.
  Path same;
  same.addRoundedRect({0, 0}, {100, 100}, 0).addRoundedRect({25, 25}, {75, 75}, 0);
  EXPECT_FLOAT_EQ(coverageAt(fills, same, {50, 50}), 1.0F);
  Path hole;
  hole.addRoundedRect({0, 0}, {100, 100}, 0);
  hole.moveTo({25, 25}).lineTo({25, 75}).lineTo({75, 75}).lineTo({75, 25}).close();
  EXPECT_FLOAT_EQ(coverageAt(fills, hole, {50, 50}), 0.0F);
  EXPECT_FLOAT_EQ(coverageAt(fills, hole, {10, 50}), 1.0F);
}

TEST(PathFillTest, EqualShapesShareAGlyphWhereverTheyAre) {
  PathFills fills;
  Path a;
  a.moveTo({0, 0}).lineTo({30, 0}).lineTo({0, 20}).close();
  Path b;
  b.moveTo({100, 50}).lineTo({130, 50}).lineTo({100, 70}).close();
  const auto qa = fills.quadFor(a, glm::mat3{1.0F});
  const auto qb = fills.quadFor(b, glm::mat3{1.0F});
  ASSERT_TRUE(qa && qb);
  EXPECT_EQ(qa->darkening, 0.0F);  // stem darkening is for small text only
  EXPECT_EQ(qa->glyph, qb->glyph);
  EXPECT_EQ(fills.size(), 1U);
  // The quads cover their own shape, a pixel larger (bounds are half floats).
  EXPECT_NEAR(qb->screenMin.x, 99.0F, 0.01F);
  EXPECT_NEAR(qb->screenMax.y, 71.0F, 0.01F);
  // Drawn twice as large, the dilation stays one window pixel.
  const auto scaled = fills.quadFor(a, affine2D({0, 0}, 0.0F, {2, 2}));
  ASSERT_TRUE(scaled);
  EXPECT_NEAR(scaled->screenMin.x, -0.5F, 0.01F);
}

TEST(PathFillTest, DataOfFillsNoLongerDrawnIsDropped) {
  PathFills fills;
  std::mt19937 random{3};
  std::uniform_real_distribution<float> coordinate{0.0F, 100.0F};
  Path kept;
  kept.addCircle({50, 50}, 30);
  fills.beginFrame();
  for (int i = 0; i < 1500; ++i) {  // shapes of one frame, never drawn again
    Path shape;
    shape.moveTo({coordinate(random), coordinate(random)});
    for (int k = 0; k < 8; ++k) {
      shape.lineTo({coordinate(random), coordinate(random)});
    }
    shape.close();
    (void)fills.quadFor(shape, glm::mat3{1.0F});
  }
  (void)fills.quadFor(kept, glm::mat3{1.0F});
  const std::uint64_t generation = fills.generation();
  ASSERT_GT(fills.data().curveRows + fills.data().bandRows, 4U);

  fills.beginFrame();  // the last frame drew all of them: kept
  EXPECT_EQ(fills.generation(), generation);
  (void)fills.quadFor(kept, glm::mat3{1.0F});
  fills.beginFrame();  // only the circle was drawn: rebuilt with it alone
  EXPECT_NE(fills.generation(), generation);
  EXPECT_EQ(fills.size(), 1U);
  EXPECT_FLOAT_EQ(coverageAt(fills, kept, {50, 50}), 1.0F);
}

}  // namespace
