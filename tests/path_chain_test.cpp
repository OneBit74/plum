// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <vector>

#include "plum/render/path_chain.hpp"

namespace {

using namespace plum;

void expectNear(glm::vec2 a, glm::vec2 b, float tolerance = 1e-3F) {
  EXPECT_NEAR(a.x, b.x, tolerance);
  EXPECT_NEAR(a.y, b.y, tolerance);
}

Path line(glm::vec2 from, glm::vec2 to) {
  Path path;
  path.moveTo(from).lineTo(to);
  return path;
}

TEST(PlaceAlongPathTest, SpacesItemsEvenlyAlongTheTangent) {
  const auto items = placeAlongPath(line({0, 10}, {100, 10}), {.spacing = 10});
  ASSERT_EQ(items.size(), 11U);
  expectNear(items[3].position, {30, 10});
  EXPECT_FLOAT_EQ(items[3].rotation, 0.0F);
  EXPECT_EQ(items[3].index, 3);
  const auto down = placeAlongPath(line({0, 0}, {0, 50}), {.spacing = 10});
  EXPECT_NEAR(down[0].rotation, std::numbers::pi_v<float> / 2.0F, 1e-5F);  // clockwise on screen
}

TEST(PlaceAlongPathTest, OffsetMovesItemsAndIndicesStayWithThem) {
  const auto shifted = placeAlongPath(line({0, 0}, {100, 0}), {.spacing = 10, .offset = 3});
  expectNear(shifted[0].position, {3, 0});
  EXPECT_EQ(shifted[0].index, 0);
  const auto further = placeAlongPath(line({0, 0}, {100, 0}), {.spacing = 10, .offset = 13});
  expectNear(further[0].position, {3, 0});
  EXPECT_EQ(further[0].index, -1);  // the item at 13 is index 0; the one before it -1
  EXPECT_EQ(further[1].index, 0);
}

TEST(PlaceAlongPathTest, ChordLinksTouchAndStayInsideOpenSubpaths) {
  const auto links = placeAlongPath(line({0, 0}, {100, 0}), {.spacing = 30, .chord = true});
  ASSERT_EQ(links.size(), 3U);  // a fourth would end at 120
  expectNear(links[0].position, {15, 0});

  Path circle;
  circle.addCircle({0, 0}, 50);
  const auto ring = placeAlongPath(circle, {.spacing = 10, .chord = true});
  const float circumference = 2.0F * std::numbers::pi_v<float> * 50.0F;
  ASSERT_EQ(ring.size(), static_cast<std::size_t>(std::lround(circumference / 10.0F)));
  const float step = circumference / static_cast<float>(ring.size());
  const float half = step / 50.0F * 0.5F;  // half the angle a link spans
  // (addCircle's four cubics stray from the circle by up to 0.027% of the radius.)
  for (const PathPlacement& link : ring) {
    EXPECT_NEAR(glm::length(link.position), 50.0F * std::cos(half), 0.03F);  // on the chord
    EXPECT_NEAR(glm::dot(link.direction, glm::normalize(link.position)), 0.0F, 5e-3F);
  }
}

TEST(PlaceAlongPathTest, ClosedSubpathsFitAWholeNumberOrKeepTheSpacing) {
  Path square;
  square.addRoundedRect({0, 0}, {100, 100}, 0);
  EXPECT_EQ(placeAlongPath(square, {.spacing = 33}).size(), 12U);  // 400 / 33 rounds to 12
  const auto exact = placeAlongPath(square, {.spacing = 33, .fitClosed = false});
  ASSERT_EQ(exact.size(), 12U);  // 0 .. 363; 396 would sit on the start
  EXPECT_FLOAT_EQ(exact[1].distance, 33.0F);
}

TEST(ImageStripTest, StraightStripSplitsWhereCopiesEnd) {
  const auto quads = imageStripQuads(line({0, 50}, {100, 50}), 10.0F, 25.0F, 0.0F, 100.0F);
  ASSERT_EQ(quads.size(), 4U);
  expectNear(quads[0].corners[0], {0, 45});  // the image's top on the left of travel: up
  expectNear(quads[0].corners[2], {25, 55});
  expectNear(quads[0].uv[0], {0, 0});
  expectNear(quads[0].uv[2], {1, 1});
  expectNear(quads[3].uv[1], {1, 0});

  const auto shifted = imageStripQuads(line({0, 50}, {100, 50}), 10.0F, 25.0F, 5.0F, 100.0F);
  ASSERT_EQ(shifted.size(), 5U);  // boundaries at 5, 30, 55, 80
  EXPECT_NEAR(shifted[0].uv[0].x, 0.8F, 1e-4F);
  EXPECT_NEAR(shifted[0].uv[1].x, 1.0F, 1e-4F);
  EXPECT_NEAR(shifted[1].uv[0].x, 0.0F, 1e-4F);

  const auto stretched = imageStripQuads(line({0, 0}, {100, 0}), 10.0F, -1.0F, 0.0F, 30.0F);
  ASSERT_EQ(stretched.size(), 4U);  // one copy, in steps of at most 30
  EXPECT_NEAR(stretched.back().uv[1].x, 1.0F, 1e-4F);
}

TEST(ImageStripTest, CornersAreMiteredAndTheStripStaysClosed) {
  Path path;
  path.moveTo({0, 0}).lineTo({50, 0}).lineTo({50, 50});
  const auto quads = imageStripQuads(path, 10.0F, -1.0F, 0.0F, 100.0F);
  ASSERT_EQ(quads.size(), 2U);
  expectNear(quads[0].corners[1], quads[1].corners[0]);
  expectNear(quads[0].corners[2], quads[1].corners[3]);
  expectNear(quads[0].corners[1], {55, -5});  // outer miter corner
  expectNear(quads[0].corners[2], {45, 5});   // inner

  Path circle;
  circle.addCircle({0, 0}, 40);
  const auto ring = imageStripQuads(circle, 6.0F, 20.0F, 0.0F);
  for (std::size_t i = 0; i < ring.size(); ++i) {
    const StripQuad& next = ring[(i + 1) % ring.size()];
    expectNear(ring[i].corners[1], next.corners[0], 1e-2F);
    EXPECT_NEAR(glm::length(ring[i].corners[0]), 43.0F, 0.05F);  // top outside: clockwise travel
  }
}

}  // namespace
