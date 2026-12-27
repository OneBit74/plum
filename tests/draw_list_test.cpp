// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <set>
#include <utility>
#include <vector>

#include "plum/core/ids.hpp"
#include "plum/render/affine2d.hpp"
#include "draw_list.hpp"

namespace {

using plum::Box;
using plum::DrawList;
using plum::QuadKind;

Box boxAt(float x, std::uint8_t layer = 0, float z = 0.0F) {
  return Box{.center = {x, 0.0F}, .size = {2.0F, 2.0F}, .layer = layer, .z = z};
}
plum::Image imageAt(float x, std::uint8_t layer = 0, float z = 0.0F) {
  return {.center = {x, 0.0F}, .size = {2.0F, 2.0F}, .layer = layer, .z = z};
}

// The x of each quad's first vertex identifies the box (boxAt puts it at center.x - 1,
// and the quad has a 1 px antialiasing margin).
std::vector<float> boxOrder(const DrawList& list) {
  std::vector<float> order;
  const auto vertices = list.boxVertices();
  for (std::size_t i = 0; i < vertices.size(); i += 4) {
    order.push_back(vertices[i].x + 2.0F);
  }
  return order;
}

plum::GlyphQuad glyphQuadAt(float x, const plum::SlugGlyph& glyph) {
  return {.screenMin = {x, 0.0F}, .screenMax = {x + 1.0F, 1.0F}, .emMin = {0.0F, 0.0F},
          .emMax = {1.0F, 1.0F}, .glyph = &glyph};
}

TEST(PackPremultipliedTest, MultipliesColorByAlphaAndPacksAbgr) {
  EXPECT_EQ(plum::packPremultiplied({1.0F, 0.0F, 0.0F, 1.0F}), 0xff0000ffU);
  EXPECT_EQ(plum::packPremultiplied({1.0F, 1.0F, 1.0F, 0.5F}), 0x80808080U);
  EXPECT_EQ(plum::packPremultiplied({0.0F, 0.0F, 1.0F, 0.0F}), 0x00000000U);
}

TEST(PackPremultipliedTest, ClampsOutOfRangeValues) {
  EXPECT_EQ(plum::packPremultiplied({2.0F, -1.0F, 0.0F, 3.0F}), 0xff0000ffU);
}

TEST(PackPremultipliedTest, ForLinearBlendingAlphaMultipliesLight) {
  constexpr auto kLinear = plum::ColorBlending::Linear;
  // Opaque and invisible colors: the same bytes.
  for (const glm::vec4 color : {glm::vec4{0.2F, 0.5F, 0.9F, 1.0F}, glm::vec4{1.0F}, glm::vec4{0.3F, 0.6F, 0.1F, 0.0F}}) {
    EXPECT_EQ(plum::packPremultiplied(color, kLinear), plum::packPremultiplied(color));
  }
  // Half the light of white is the sRGB value 188 (0xbc), not 128.
  EXPECT_EQ(plum::packPremultiplied({1.0F, 1.0F, 0.0F, 0.5F}, kLinear), 0x8000bcbcU);
  for (const float value : {0.0F, 0.02F, 0.3F, 0.7F, 1.0F}) {
    EXPECT_NEAR(plum::linearToSrgb(plum::srgbToLinear(value)), value, 1e-5F);
  }
}

TEST(DrawListTest, GradientsForLinearBlendingAreMarkedAndKeepTheirColors) {
  const std::array<glm::vec4, 4> corners{{{1, 0, 0, 0.5F}, {0, 1, 0, 0.5F}, {0, 1, 0, 0.5F}, {1, 0, 0, 0.5F}}};
  plum::DrawList linear{plum::ColorBlending::Linear};
  plum::DrawList plain;
  for (plum::DrawList* list : {&linear, &plain}) {
    const plum::ClipId clip = list->addClip({.rect = {{0, 0}, {50, 50}}});
    list->addBox({.center = {20, 20}, .size = {10, 10}, .cornerColors = corners});
    list->addBox({.center = {20, 20}, .size = {10, 10}, .z = 1, .clipId = clip, .cornerColors = corners});
    list->addBox({.center = {20, 20}, .size = {10, 10}, .color = {1, 1, 1, 0.5F}, .z = 2, .clipId = clip});
    list->build();
  }
  const auto boxes = linear.boxVertices();
  ASSERT_EQ(boxes.size(), 12U);
  for (std::size_t i = 0; i < 4; ++i) {
    EXPECT_EQ(boxes[i].clip, -1.0F);      // no clip
    EXPECT_EQ(boxes[4 + i].clip, -2.0F);  // clip 1
    EXPECT_EQ(boxes[8 + i].clip, 1.0F);
    EXPECT_EQ(boxes[4 + i].abgr, plain.boxVertices()[4 + i].abgr);
    EXPECT_EQ(plain.boxVertices()[4 + i].clip, 1.0F);
    EXPECT_EQ(boxes[8 + i].abgr, 0x80bcbcbcU);
  }
  // Strokes: a piece between two colors keeps them, one of a single color is packed as light.
  plum::Path line;
  line.moveTo({0, 0});
  line.lineTo({40, 0});
  plum::DrawList strokes{plum::ColorBlending::Linear};
  strokes.addStroke({.path = &line, .stroke = plum::Stroke{.colors = {{0, {1, 1, 1, 0.5F}}, {1, {0, 0, 0, 0.5F}}}}});
  strokes.addStroke({.path = &line, .stroke = plum::Stroke{.color = {1, 1, 1, 0.5F}}, .z = 1});
  strokes.build();
  const auto pieces = strokes.curveVertices();
  EXPECT_EQ(pieces.front().startAbgr, 0x80808080U);
  EXPECT_EQ(pieces.back().startAbgr, 0x80bcbcbcU);
  EXPECT_EQ(pieces.back().endAbgr, 0x80bcbcbcU);
}

TEST(DrawListTest, EmitsBoxCornersClockwiseFromTopLeft) {
  DrawList list;
  list.addBox(Box{.center = {10.0F, 20.0F}, .size = {4.0F, 2.0F}});
  list.build();

  // The box spans (8, 19)..(12, 21); its quad is 1 px larger on every side.
  const auto v = list.boxVertices();
  ASSERT_EQ(v.size(), 4U);
  EXPECT_FLOAT_EQ(v[0].x, 7.0F);
  EXPECT_FLOAT_EQ(v[0].y, 18.0F);
  EXPECT_FLOAT_EQ(v[1].x, 13.0F);
  EXPECT_FLOAT_EQ(v[1].y, 18.0F);
  EXPECT_FLOAT_EQ(v[2].x, 13.0F);
  EXPECT_FLOAT_EQ(v[2].y, 22.0F);
  EXPECT_FLOAT_EQ(v[3].x, 7.0F);
  EXPECT_FLOAT_EQ(v[3].y, 22.0F);
  // The shader's box space: center at 0, the same margin, half size in `shape`.
  EXPECT_EQ(v[0].local, glm::vec2(-3.0F, -2.0F));
  EXPECT_EQ(v[2].local, glm::vec2(3.0F, 2.0F));
  EXPECT_EQ(v[0].shape, glm::vec4(2.0F, 1.0F, 0.0F, 0.0F));
}

TEST(DrawListTest, BoxMarginIsOnePixelOnScreenWhateverTheScale) {
  DrawList list;
  list.addBox(Box{.center = {0.0F, 0.0F}, .size = {2.0F, 2.0F},
                  .transform = plum::affine2D({0.0F, 0.0F}, 0.0F, {4.0F, 4.0F})});
  list.build();
  const auto v = list.boxVertices();
  EXPECT_NEAR(v[0].x, -5.0F, 1e-5F);  // the box's edge at -4, one pixel out
  EXPECT_NEAR(v[0].local.x, -1.25F, 1e-5F);
}

TEST(DrawListTest, CornerRadiiShrinkToFitAndBordersCarryTheirColor) {
  DrawList list;
  list.addBox(Box{.center = {0.0F, 0.0F}, .size = {40.0F, 20.0F}, .cornerRadii = {30.0F, 10.0F, 0.0F, -5.0F},
                  .borderWidth = 2.0F, .borderColor = {1.0F, 0.0F, 0.0F, 0.5F}});
  list.build();
  const auto v = list.boxVertices();
  // Top: 30 + 10 > 40, so all radii scale by 40 / 40 = 1; left: 30 + 0 > 20 -> 20 / 30.
  const float factor = 20.0F / 30.0F;
  EXPECT_NEAR(v[0].radii.x, 30.0F * factor, 1e-4F);
  EXPECT_NEAR(v[0].radii.y, 10.0F * factor, 1e-4F);
  EXPECT_EQ(v[0].radii.z, 0.0F);
  EXPECT_EQ(v[0].radii.w, 0.0F);  // negative radii count as 0
  EXPECT_EQ(v[0].shape.z, 2.0F);
  EXPECT_EQ(v[3].borderAbgr, plum::packPremultiplied({1.0F, 0.0F, 0.0F, 0.5F}));
}

TEST(DrawListTest, BlurredBoxesGrowTheirQuadAndDropTheBorder) {
  DrawList list;
  list.addBox(Box{.center = {0.0F, 0.0F}, .size = {40.0F, 20.0F}, .borderWidth = 3.0F, .blur = 10.0F});
  list.build();
  const auto v = list.boxVertices();
  EXPECT_FLOAT_EQ(v[0].x, -20.0F - 1.0F - 15.0F);  // 1 px antialiasing + 1.5 x blur
  EXPECT_EQ(v[0].shape, glm::vec4(20.0F, 10.0F, 0.0F, 10.0F));  // no border; blur in w
  EXPECT_FLOAT_EQ(plum::blurredCoverage(0.0F, 10.0F), 0.5F);
  EXPECT_GT(plum::blurredCoverage(-10.0F, 10.0F), 0.97F);  // two sigma inside
  EXPECT_LT(plum::blurredCoverage(10.0F, 10.0F), 0.03F);
}

TEST(RoundedBoxDistanceTest, MeasuresToEdgesAndCorners) {
  const glm::vec2 half{10.0F, 5.0F};
  const glm::vec4 radii{4.0F, 0.0F, 0.0F, 0.0F};  // only the top-left corner is round
  EXPECT_FLOAT_EQ(plum::roundedBoxDistance({0.0F, 0.0F}, half, radii), -5.0F);
  EXPECT_FLOAT_EQ(plum::roundedBoxDistance({12.0F, 0.0F}, half, radii), 2.0F);
  EXPECT_FLOAT_EQ(plum::roundedBoxDistance({12.0F, 7.0F}, half, radii), std::sqrt(8.0F));  // square corner
  // Top-left: the corner point lies outside the arc by sqrt(2) * 4 - 4.
  EXPECT_NEAR(plum::roundedBoxDistance({-10.0F, -5.0F}, half, radii), (std::sqrt(2.0F) * 4.0F) - 4.0F, 1e-5F);
  EXPECT_LT(plum::roundedBoxDistance({-9.0F, 0.0F}, half, radii), 0.0F);
}

TEST(DrawListTest, RotatesBoxesAroundCenterClockwiseOnScreen) {
  DrawList list;
  list.addBox(Box{.center = {0.0F, 0.0F}, .size = {4.0F, 2.0F},
                  .rotation = std::numbers::pi_v<float> / 2.0F});
  list.build();

  // With y down, a quarter turn moves the top-left quad corner (-3, -2) (1 px margin
  // around the box) to the top-right (2, -3).
  const auto v = list.boxVertices();
  EXPECT_NEAR(v[0].x, 2.0F, 1e-5F);
  EXPECT_NEAR(v[0].y, -3.0F, 1e-5F);
}

TEST(DrawListTest, SortsByLayerThenZThenMaterialAndKeepsSubmissionOrderForTies) {
  DrawList list;
  list.addImage(imageAt(1, /*layer=*/1, /*z=*/0), /*material=*/1);
  list.addImage(imageAt(2, /*layer=*/0, /*z=*/5), /*material=*/1);
  list.addImage(imageAt(3, /*layer=*/0, /*z=*/0), /*material=*/2);
  list.addImage(imageAt(4, /*layer=*/0, /*z=*/0), /*material=*/1);
  list.addImage(imageAt(5, /*layer=*/0, /*z=*/5), /*material=*/1);
  list.build();

  std::vector<float> order;
  for (std::size_t i = 0; i < list.imageVertices().size(); i += 4) {
    order.push_back(list.imageVertices()[i].x + 1.0F);
  }
  EXPECT_EQ(order, (std::vector<float>{4, 3, 2, 5, 1}));
}

TEST(DrawListTest, BreaksBatchesOnlyOnLayerOrMaterialChange) {
  DrawList list;
  list.addImage(imageAt(1, 0, 0), 1);
  list.addImage(imageAt(2, 0, 1), 1);  // different z, same layer and material: same batch
  list.addImage(imageAt(3, 0, 2), 2);
  list.addImage(imageAt(4, 1, 0), 2);
  list.build();

  const auto batches = list.batches();
  ASSERT_EQ(batches.size(), 3U);
  EXPECT_EQ(batches[0].firstQuad, 0U);
  EXPECT_EQ(batches[0].quadCount, 2U);
  EXPECT_EQ(batches[1].material, 2U);
  EXPECT_EQ(batches[1].quadCount, 1U);
  EXPECT_EQ(batches[2].layer, 1U);
  EXPECT_EQ(batches[2].firstQuad, 3U);
}

TEST(DrawListTest, SplitsBatchesAtSixteenBitIndexLimit) {
  DrawList list;
  for (std::uint32_t i = 0; i < DrawList::kMaxQuadsPerBatch + 1; ++i) {
    list.addBox(boxAt(0));
  }
  list.build();

  const auto batches = list.batches();
  ASSERT_EQ(batches.size(), 2U);
  EXPECT_EQ(batches[0].quadCount, DrawList::kMaxQuadsPerBatch);
  EXPECT_EQ(batches[1].firstQuad, DrawList::kMaxQuadsPerBatch);
  EXPECT_EQ(batches[1].quadCount, 1U);
}

TEST(DrawListTest, InterleavesTextAndBoxesByZ) {
  const plum::SlugGlyph glyph{.bandLocX = 7, .bandLocY = 2, .bandMaxX = 3, .bandMaxY = 4,
                                .empty = false};
  const plum::GlyphQuad quads[] = {glyphQuadAt(10.0F, glyph), glyphQuadAt(20.0F, glyph)};

  DrawList list;
  list.addBox(boxAt(1, 0, /*z=*/2));
  list.addGlyphs(quads, {1.0F, 1.0F, 1.0F, 1.0F}, /*layer=*/0, /*z=*/1, /*material=*/5);
  list.addBox(boxAt(2, 0, /*z=*/0));
  list.build();

  const auto batches = list.batches();
  ASSERT_EQ(batches.size(), 3U);
  EXPECT_EQ(batches[0].kind, QuadKind::Box);
  EXPECT_EQ(batches[1].kind, QuadKind::Glyph);
  EXPECT_EQ(batches[1].material, 5U);
  EXPECT_EQ(batches[1].quadCount, 2U);  // one string stays one batch
  EXPECT_EQ(batches[2].kind, QuadKind::Box);
  EXPECT_EQ(batches[2].firstQuad, 1U);  // index into the box vertices, not all quads
  EXPECT_EQ(boxOrder(list), (std::vector<float>{2, 1}));
}

TEST(DrawListTest, GlyphVerticesCarryCornersAndPerGlyphData) {
  const plum::SlugGlyph glyph{.bandLocX = 7, .bandLocY = 2, .bandMaxX = 3, .bandMaxY = 4,
                                .bandTransform = {1.0F, 2.0F, 3.0F, 4.0F}, .empty = false};
  const plum::GlyphQuad quad{.screenMin = {10.0F, 20.0F}, .screenMax = {30.0F, 50.0F},
                               .emMin = {-0.1F, -0.2F}, .emMax = {0.6F, 0.8F}, .glyph = &glyph};

  DrawList list;
  list.addGlyphs({&quad, 1}, {1.0F, 0.0F, 0.0F, 1.0F}, 0, 0.0F, 1);
  list.build();

  const auto v = list.glyphVertices();
  ASSERT_EQ(v.size(), 4U);
  // Top-left on screen is the em-space top-left: min x, max y.
  EXPECT_FLOAT_EQ(v[0].x, 10.0F);
  EXPECT_FLOAT_EQ(v[0].y, 20.0F);
  EXPECT_FLOAT_EQ(v[0].emX, -0.1F);
  EXPECT_FLOAT_EQ(v[0].emY, 0.8F);
  // Bottom-right on screen is em max x, min y.
  EXPECT_FLOAT_EQ(v[2].x, 30.0F);
  EXPECT_FLOAT_EQ(v[2].y, 50.0F);
  EXPECT_FLOAT_EQ(v[2].emX, 0.6F);
  EXPECT_FLOAT_EQ(v[2].emY, -0.2F);
  for (const auto& vertex : v) {
    EXPECT_EQ(vertex.glyph, glm::vec4(7.0F, 2.0F, 3.0F, 4.0F));
    EXPECT_EQ(vertex.banding, glm::vec4(1.0F, 2.0F, 3.0F, 4.0F));
    EXPECT_EQ(vertex.abgr, 0xff0000ffU);
  }
}

TEST(DrawListTest, DarkeningReachesTheVerticesAndTheDamageHash) {
  const plum::SlugGlyph glyph{.empty = false};
  plum::GlyphQuad quad = glyphQuadAt(1.0F, glyph);
  const auto built = [&quad] {
    DrawList list;
    list.addGlyphs({&quad, 1}, glm::vec4{1.0F}, 0, 0.0F, 1);
    list.build();
    return std::pair{list.glyphVertices()[2].darkening, list.footprints()[0].hash};
  };
  const auto plain = built();
  EXPECT_EQ(plain.first, 0.0F);
  quad.darkening = 0.25F;
  const auto darkened = built();
  EXPECT_EQ(darkened.first, 0.25F);
  EXPECT_NE(plain.second, darkened.second);
}

TEST(Affine2DTest, IsTranslationMeansNoScaleTurnOrMirror) {
  EXPECT_TRUE(plum::isTranslation(plum::affine2D({3.7F, -2.0F})));
  EXPECT_FALSE(plum::isTranslation(plum::affine2D({0.0F, 0.0F}, 0.01F)));
  EXPECT_FALSE(plum::isTranslation(plum::affine2D({0.0F, 0.0F}, 0.0F, {1.01F, 1.01F})));
  EXPECT_FALSE(plum::isTranslation(plum::affine2D({0.0F, 0.0F}, 0.0F, {1.0F, -1.0F})));
}

TEST(Affine2DTest, ScalesThenRotatesThenTranslates) {
  const glm::mat3 m = plum::affine2D({10.0F, 20.0F}, std::numbers::pi_v<float> / 2.0F, {2.0F, 3.0F});
  const glm::vec2 p = plum::transformPoint(m, {1.0F, 1.0F});
  // (1, 1) -> scaled (2, 3) -> quarter turn clockwise on screen (-3, 2) -> (7, 22).
  EXPECT_NEAR(p.x, 7.0F, 1e-5F);
  EXPECT_NEAR(p.y, 22.0F, 1e-5F);
}

TEST(Affine2DTest, RotationAroundKeepsThePivotFixed) {
  const glm::mat3 m = plum::rotationAround({5.0F, 5.0F}, 1.0F);
  const glm::vec2 p = plum::transformPoint(m, {5.0F, 5.0F});
  EXPECT_NEAR(p.x, 5.0F, 1e-5F);
  EXPECT_NEAR(p.y, 5.0F, 1e-5F);
}

TEST(Affine2DTest, MinScaleIsTheSmallestStretch) {
  EXPECT_NEAR(plum::minScale(glm::mat3{1.0F}), 1.0F, 1e-6F);
  EXPECT_NEAR(plum::minScale(plum::affine2D({3.0F, 4.0F}, 0.7F, {2.0F, 0.5F})), 0.5F, 1e-5F);
  // Shear: the linear part [[1, 1], [0, 1]] has singular values (sqrt(5) -+ 1) / 2.
  glm::mat3 shear{1.0F};
  shear[1][0] = 1.0F;
  EXPECT_NEAR(plum::minScale(shear), (std::sqrt(5.0F) - 1.0F) / 2.0F, 1e-5F);
}

TEST(DrawListTest, AppliesBoxTransformAfterLocalRotation) {
  DrawList list;
  list.addBox(Box{.center = {1.0F, 0.0F}, .size = {2.0F, 2.0F},
                  .transform = plum::affine2D({100.0F, 0.0F}, 0.0F, {10.0F, 10.0F})});
  list.build();
  // Top-left corner (0, -1) -> scaled (0, -10) -> translated (100, -10); the quad starts
  // one screen pixel further out.
  EXPECT_NEAR(list.boxVertices()[0].x, 99.0F, 1e-4F);
  EXPECT_NEAR(list.boxVertices()[0].y, -11.0F, 1e-4F);
}

TEST(DrawListTest, TransformsGlyphCornersButKeepsTheirEmCoordinates) {
  const plum::SlugGlyph glyph{.empty = false};
  const plum::GlyphQuad quad{.screenMin = {0.0F, 0.0F}, .screenMax = {10.0F, 20.0F},
                               .emMin = {0.0F, 0.0F}, .emMax = {0.5F, 1.0F}, .glyph = &glyph};
  DrawList list;
  list.addGlyphs({&quad, 1}, glm::vec4{1.0F}, 0, 0.0F, 1,
                 plum::affine2D({50.0F, 50.0F}, std::numbers::pi_v<float> / 2.0F));
  list.build();

  // Top-right corner (10, 0) turns to (0, 10), then moves to (50, 60).
  const auto v = list.glyphVertices();
  EXPECT_NEAR(v[1].x, 50.0F, 1e-4F);
  EXPECT_NEAR(v[1].y, 60.0F, 1e-4F);
  EXPECT_FLOAT_EQ(v[1].emX, 0.5F);
  EXPECT_FLOAT_EQ(v[1].emY, 1.0F);
}

TEST(DrawListTest, ImagesCarryTexCoordsAndPremultipliedTint) {
  DrawList list;
  list.addImage({.image = plum::ImageId{3}, .center = {10.0F, 10.0F}, .size = {20.0F, 10.0F}, .uv = {0.25F, 0.5F, 0.75F, 1.0F}, .tint = {1.0F, 1.0F, 1.0F, 0.5F}},
                /*material=*/9);
  list.build();

  const auto v = list.imageVertices();
  ASSERT_EQ(v.size(), 4U);
  EXPECT_FLOAT_EQ(v[0].x, 0.0F);   // top-left
  EXPECT_FLOAT_EQ(v[0].y, 5.0F);
  EXPECT_FLOAT_EQ(v[0].u, 0.25F);
  EXPECT_FLOAT_EQ(v[0].v, 0.5F);
  EXPECT_FLOAT_EQ(v[2].x, 20.0F);  // bottom-right
  EXPECT_FLOAT_EQ(v[2].u, 0.75F);
  EXPECT_FLOAT_EQ(v[2].v, 1.0F);
  EXPECT_EQ(v[0].abgr, 0x80808080U);
  ASSERT_EQ(list.batches().size(), 1U);
  EXPECT_EQ(list.batches()[0].kind, QuadKind::Image);
  EXPECT_EQ(list.batches()[0].material, 9U);
}

// The quads of a list's images, as (left, top, right, bottom) of place and texture.
std::vector<std::pair<glm::vec4, glm::vec4>> imageQuads(DrawList& list) {
  list.build();
  const auto v = list.imageVertices();
  std::vector<std::pair<glm::vec4, glm::vec4>> quads;
  for (std::size_t i = 0; i + 3 < v.size(); i += 4) {
    quads.push_back({{v[i].x, v[i].y, v[i + 2].x, v[i + 2].y}, {v[i].u, v[i].v, v[i + 2].u, v[i + 2].v}});
  }
  return quads;
}

void expectNear(const glm::vec4& actual, const glm::vec4& expected) {
  for (glm::length_t i = 0; i < 4; ++i) {
    EXPECT_NEAR(actual[i], expected[i], 1e-4F) << "component " << i;
  }
}

TEST(DrawListTest, SlicedImagesKeepTheirBordersAndStretchTheMiddle) {
  DrawList list;
  // An image of 100 x 50 with a border of its own on each side, in the right half of a texture.
  list.addImage({.center = {100, 100}, .size = {200, 100}, .slices = {10, 5, 20, 15}, .sourceSize = {100, 50}}, 1,
                {0.5F, 0.0F, 1.0F, 1.0F});
  const auto quads = imageQuads(list);
  ASSERT_EQ(quads.size(), 9U);
  expectNear(quads[0].first, {0, 50, 10, 55});  // top left: as large as in the image
  expectNear(quads[0].second, {0.5F, 0, 0.55F, 0.1F});
  expectNear(quads[4].first, {10, 55, 180, 135});  // the middle
  expectNear(quads[4].second, {0.55F, 0.1F, 0.9F, 0.7F});
  expectNear(quads[8].first, {180, 135, 200, 150});
  expectNear(quads[8].second, {0.9F, 0.7F, 1, 1});
  EXPECT_EQ(list.batches().size(), 1U);
}

TEST(DrawListTest, SlicesAreThoseOfTheDrawnPartOfTheImage) {
  DrawList list;
  list.addImage({.size = {60, 60}, .uv = {0.5F, 0.0F, 1.0F, 0.5F}, .slices = {10, 10, 10, 10}, .sourceSize = {100, 100}}, 1);
  const auto quads = imageQuads(list);
  ASSERT_EQ(quads.size(), 9U);
  expectNear(quads[0].second, {0.5F, 0, 0.6F, 0.1F});
  expectNear(quads[8].second, {0.9F, 0.4F, 1, 0.5F});
}

TEST(DrawListTest, BordersWithoutRoomShrinkInProportion) {
  DrawList narrow;
  // 30 + 10 across in a width of 20: all borders at half their size.
  narrow.addImage({.center = {10, 50}, .size = {20, 100}, .slices = {30, 20, 10, 20}, .sourceSize = {100, 100}}, 1);
  auto quads = imageQuads(narrow);
  ASSERT_EQ(quads.size(), 6U);  // no middle column
  expectNear(quads[0].first, {0, 0, 15, 10});
  expectNear(quads[0].second, {0, 0, 0.3F, 0.2F});
  expectNear(quads[1].first, {15, 0, 20, 10});
  expectNear(quads[1].second, {0.9F, 0, 1, 0.2F});
  // Borders larger than the image itself share it.
  DrawList greedy;
  greedy.addImage({.center = {50, 50}, .size = {100, 100}, .slices = {30, 0, 10, 0}, .sourceSize = {20, 20}}, 1);
  quads = imageQuads(greedy);
  ASSERT_EQ(quads.size(), 3U);
  expectNear(quads[0].first, {0, 0, 15, 100});
  expectNear(quads[0].second, {0, 0, 0.75F, 1});
  expectNear(quads[2].first, {95, 0, 100, 100});
}

TEST(DrawListTest, SlicedImagesTurnAsOneAndLeaveNoGaps) {
  DrawList list;
  // A quarter clockwise around its center, then moved: the left border is on top.
  list.addImage({.center = {0, 0}, .size = {80, 40}, .rotation = std::numbers::pi_v<float> / 2.0F, .slices = {10, 5, 10, 5}, .sourceSize = {30, 30}, .transform = plum::affine2D({100, 100}, 0.3F, {1.7F, 1.1F})}, 1);
  list.build();
  const auto v = list.imageVertices();
  ASSERT_EQ(v.size(), 36U);
  const glm::vec2 corner = plum::transformPoint(plum::affine2D({100, 100}, 0.3F, {1.7F, 1.1F}), {20, -40});
  EXPECT_NEAR(v[0].x, corner.x, 1e-3F);
  EXPECT_NEAR(v[0].y, corner.y, 1e-3F);
  // Neighbors meet in the very same points: 16 in all.
  std::set<std::pair<float, float>> points;
  for (const auto& vertex : v) {
    points.insert({vertex.x, vertex.y});
  }
  EXPECT_EQ(points.size(), 16U);
}

TEST(DrawListTest, SlicesOutsideTheClipAreNotDrawn) {
  DrawList list;
  list.addImage({.center = {50, 50}, .size = {100, 100}, .slices = {10, 10, 10, 10}, .sourceSize = {30, 30}, .clip = plum::ClipRect{{0, 0}, {100, 5}}}, 1);
  const auto quads = imageQuads(list);
  ASSERT_EQ(quads.size(), 3U);  // the top row
  EXPECT_EQ(list.imageVertices()[0].clip, list.imageVertices()[11].clip);
  EXPECT_NE(list.imageVertices()[0].clip, static_cast<float>(plum::kNoClipId));
}

// An image of 30 x 30 with borders of 10, so that its edges and middle are copies of 10 pixels.
plum::Image tiled(glm::vec2 size, plum::ImageRepeat across, plum::ImageRepeat down = plum::ImageRepeat::Stretch) {
  return {.center = size * 0.5F, .size = size, .slices = {10, 10, 10, 10}, .sourceSize = {30, 30}, .repeatX = across, .repeatY = down};
}

TEST(DrawListTest, RepeatedEdgesKeepTheirSizeAndAreCutAtTheEnds) {
  DrawList list;
  list.addImage(tiled({55, 30}, plum::ImageRepeat::Repeat), 1);
  const auto quads = imageQuads(list);
  constexpr float kThird = 1.0F / 3.0F;
  // 35 pixels between the corners: one copy near the middle at a whole pixel, two and a bit on each side.
  ASSERT_EQ(quads.size(), 7U * 3U);
  expectNear(quads[0].first, {0, 0, 10, 10});
  expectNear(quads[1].first, {10, 0, 12, 10});
  expectNear(quads[1].second, {0.6F, 0, 2 * kThird, kThird});  // the end of a copy
  expectNear(quads[2].first, {12, 0, 22, 10});
  expectNear(quads[2].second, {kThird, 0, 2 * kThird, kThird});  // its own pixels: all of them
  expectNear(quads[5].first, {42, 0, 45, 10});
  expectNear(quads[5].second, {kThird, 0, kThird + 0.1F, kThird});
  expectNear(quads[6].first, {45, 0, 55, 10});
  expectNear(quads[9].first, {12, 10, 22, 20});  // the middle, too
  EXPECT_EQ(list.batches().size(), 1U);
}

TEST(DrawListTest, RoundedRepeatsAreWholeCopies) {
  DrawList list;
  list.addImage(tiled({55, 58}, plum::ImageRepeat::Round, plum::ImageRepeat::Round), 1);
  const auto quads = imageQuads(list);
  ASSERT_EQ(quads.size(), (2U + 4U) * (2U + 4U));  // 35 and 38 pixels: four copies each
  expectNear(quads[1].first, {10, 0, 18.75F, 10});
  expectNear(quads[4].first, {36.25F, 0, 45, 10});
  expectNear(quads[7].first, {10, 10, 18.75F, 19.5F});
  // A shorter copy leaves most of a pixel out at its ends: two mip levels are mixed, and both would
  // reach into what lies beside it in the image.
  const float left = 0.0896F / 3.0F;
  expectNear(quads[1].second, {(1.0F / 3.0F) + left, 0, (2.0F / 3.0F) - left, 1.0F / 3.0F});
  EXPECT_EQ(quads[1].second, quads[4].second);
}

TEST(DrawListTest, RepeatsShowNoSeamOnAnyScreen) {
  const auto secondCopy = [](const plum::Image& image, const plum::ImagePixels& pixels) {
    DrawList list;
    list.addImage(image, 1, {0, 0, 1, 1}, pixels);
    const auto quad = imageQuads(list)[2].second;
    EXPECT_NEAR(quad.x - (1.0F / 3.0F), (2.0F / 3.0F) - quad.z, 1e-5F);
    return (quad.x - (1.0F / 3.0F)) * 30.0F;  // pixels left out at an end, logical
  };
  const plum::Image image = tiled({55, 30}, plum::ImageRepeat::Repeat);
  EXPECT_NEAR(secondCopy(image, {}), 0.0F, 1e-4F);
  EXPECT_NEAR(secondCopy(image, {.size = {30, 30}, .scale = 2}), 0.5F, 1e-4F) << "enlarged: half a pixel of the image";
  EXPECT_NEAR(secondCopy(image, {.size = {60, 60}, .scale = 2}), 0.0F, 1e-4F) << "an @2x file";
  EXPECT_NEAR(secondCopy(image, {.size = {60, 60}, .scale = 1}), 0.5F, 1e-4F) << "half as large: half a pixel of that mip level";
  plum::Image between = image;
  between.center.x += 0.5F;
  EXPECT_NEAR(secondCopy(between, {}), 0.5F, 1e-4F) << "between two pixels";
  plum::Image turned = image;
  turned.rotation = 0.3F;
  EXPECT_NEAR(secondCopy(turned, {}), 0.5F, 1e-4F);
}

TEST(DrawListTest, AnImageWithoutSlicesRepeatsWhole) {
  DrawList list;
  list.addImage({.center = {50, 50}, .size = {40, 20}, .uv = {0.5F, 0, 1, 1}, .sourceSize = {20, 10}, .repeatX = plum::ImageRepeat::Repeat, .repeatY = plum::ImageRepeat::Repeat}, 1);
  const auto quads = imageQuads(list);
  ASSERT_EQ(quads.size(), 5U * 3U);  // the middle one is centered, half a copy is left at the ends
  expectNear(quads[0].first, {30, 40, 35, 45});
  expectNear(quads[0].second, {0.75F, 0.5F, 1, 1});
  expectNear(quads[6].first, {35, 45, 45, 55});
  expectNear(quads[6].second, {0.5F, 0, 1, 1});
}

TEST(DrawListTest, TooManyRepeatsStretch) {
  // A middle of 101 x 101 copies stretches as one, its edges still repeat.
  DrawList list;
  list.addImage(tiled({1020, 1020}, plum::ImageRepeat::Repeat, plum::ImageRepeat::Repeat), 1);
  EXPECT_EQ(imageQuads(list).size(), 4U + (4U * 101U) + 1U);
  // More than 512 along an axis: that axis stretches.
  DrawList wide;
  wide.addImage(tiled({6000, 60}, plum::ImageRepeat::Repeat, plum::ImageRepeat::Repeat), 1);
  EXPECT_EQ(imageQuads(wide).size(), 3U * (2U + 5U));
}

TEST(DrawListTest, TurnedAndMirroredRepeatsLeaveNoGaps) {
  for (const float mirror : {1.0F, -1.0F}) {
    DrawList list;
    plum::Image image = tiled({55, 58}, plum::ImageRepeat::Round, plum::ImageRepeat::Repeat);
    image.rotation = 0.7F;
    image.size.x *= mirror;
    image.transform = plum::affine2D({100, 100}, 0.3F, {1.7F, 1.1F});
    list.addImage(image, 1);
    list.build();
    const auto v = list.imageVertices();
    std::set<std::pair<float, float>> points;
    for (const auto& vertex : v) {
      points.insert({vertex.x, vertex.y});
    }
    // 38 pixels down: five copies, of which the outer two are cut.
    ASSERT_EQ(v.size(), 4U * (2U + 4U) * (2U + 5U));
    EXPECT_EQ(points.size(), 7U * 8U);
  }
}

TEST(DrawListTest, RepeatsOutsideTheClipAreNotDrawn) {
  DrawList list;
  plum::Image image = tiled({55, 30}, plum::ImageRepeat::Repeat);
  image.clip = plum::ClipRect{{0, 0}, {15, 5}};
  list.addImage(image, 1);
  EXPECT_EQ(imageQuads(list).size(), 3U);  // the corner and two copies of the top edge
}

TEST(DrawListTest, ImagesWithDifferentTexturesBreakBatches) {
  DrawList list;
  list.addImage({.size = {1.0F, 1.0F}}, 1);
  list.addImage({.size = {1.0F, 1.0F}}, 1);
  list.addImage({.size = {1.0F, 1.0F}}, 2);
  list.build();
  ASSERT_EQ(list.batches().size(), 2U);
  EXPECT_EQ(list.batches()[0].quadCount, 2U);
  EXPECT_EQ(list.batches()[1].firstQuad, 2U);
}

TEST(DrawListTest, ClipsAreTableRowsAndDoNotBreakBatches) {
  const plum::ClipRect field{{0.0F, 0.0F}, {50.0F, 20.0F}};
  DrawList list;
  list.addBox({.size = {1, 1}});
  list.addBox({.size = {1, 1}, .clip = field});
  list.addImage({.size = {1, 1}, .clip = field}, 1);
  list.build();
  ASSERT_EQ(list.batches().size(), 2U);  // boxes, then the image
  EXPECT_EQ(list.batches()[0].quadCount, 2U);
  const auto boxes = list.boxVertices();
  EXPECT_EQ(boxes[0].clip, 0.0F);  // row 0: no clip
  for (std::size_t i = 4; i < 8; ++i) {
    EXPECT_EQ(boxes[i].clip, 1.0F);
  }
  EXPECT_EQ(list.imageVertices()[0].clip, 1.0F);  // the same rect: the same row
  const auto texels = list.clipTexels();
  ASSERT_EQ(texels.size(), 2 * plum::kClipTexels);
  EXPECT_EQ(texels[plum::kClipTexels], glm::vec4(0.0F, 0.0F, 50.0F, 20.0F));  // rect
  EXPECT_EQ(texels[plum::kClipTexels + 1].w, 0.0F);                          // no parent
  EXPECT_EQ(texels[plum::kClipTexels + 2].w, 0.0F);                          // no shape
}

TEST(DrawListTest, ClipChainsLinkTheirParentsAndCutTheirRects) {
  // A 40 x 20 clip centered at (100, 50), turned a quarter (its x runs down the window).
  plum::ClipShape shape{.halfSize = {20.0F, 10.0F}, .radii = glm::vec4{4.0F}};
  shape.toLocal = glm::inverse(plum::affine2D({100.0F, 50.0F}, std::numbers::pi_v<float> * 0.5F, glm::vec2{1.0F}));
  DrawList list;
  const plum::ClipId outer = list.addClip({.rect = {{90, 30}, {110, 70}}, .shape = shape});
  const plum::ClipId inner = list.addClip({.rect = {{95, 0}, {200, 60}}, .parent = outer});
  EXPECT_EQ(list.addClip({.rect = {{95, 0}, {200, 60}}, .parent = outer}), inner);  // equal: shared
  list.addBox({.center = {100, 50}, .size = {10, 6}, .clipId = inner});
  list.addBox({.center = {150, 50}, .size = {10, 6}, .clipId = inner});  // outside the chain's bounds
  list.build();
  ASSERT_EQ(list.boxVertices().size(), 4U);
  EXPECT_EQ(list.boxVertices()[0].clip, static_cast<float>(inner));
  EXPECT_EQ(*list.clipBounds(inner), (plum::ClipRect{{95, 30}, {110, 60}}));  // cut to the parent
  const auto row = [&](plum::ClipId id) { return list.clipTexels().subspan(plum::indexOf(id) * plum::kClipTexels, 5); };
  EXPECT_EQ(row(inner)[1].w, static_cast<float>(outer));  // parent link
  EXPECT_EQ(row(outer)[2].w, 1.0F);                       // has a shape
  EXPECT_EQ(row(outer)[3], glm::vec4(20.0F, 10.0F, 0.0F, 0.0F));
  EXPECT_EQ(row(outer)[4], glm::vec4{4.0F});
  // The map rows give the shape coordinates of a window point, as the shader computes them.
  const glm::vec2 point{103.0F, 58.0F};
  const glm::vec3 expected = shape.toLocal * glm::vec3{point, 1.0F};
  EXPECT_NEAR(glm::dot(glm::vec3{row(outer)[1]}, glm::vec3{point, 1.0F}), expected.x, 1e-4F);
  EXPECT_NEAR(glm::dot(glm::vec3{row(outer)[2]}, glm::vec3{point, 1.0F}), expected.y, 1e-4F);
  EXPECT_TRUE(plum::insideClipShape(shape, {100.0F, 65.0F}));   // 15 down = local x 15
  EXPECT_FALSE(plum::insideClipShape(shape, {115.0F, 50.0F}));  // 15 right = local y -15
  EXPECT_FALSE(plum::insideClipShape(shape, {109.5F, 69.5F}));  // the rounded corner
}

TEST(DrawListTest, ChainsDeeperThanTheShaderFollowsAreCut) {
  DrawList list;
  plum::ClipId id = plum::kNoClipId;
  for (int depth = 1; depth <= plum::kMaxClipDepth + 1; ++depth) {
    id = list.addClip({.rect = {{0, 0}, {100.0F - static_cast<float>(depth), 100}}, .parent = id});
  }
  const auto texels = list.clipTexels();
  EXPECT_EQ(texels[(plum::indexOf(id) * plum::kClipTexels) + 1].w, 0.0F);  // the 9th level: no parent
  EXPECT_EQ(texels[plum::indexOf(id) * plum::kClipTexels], glm::vec4(0, 0, 100.0F - 9.0F, 100));
  EXPECT_EQ(texels[((plum::indexOf(id) - 1) * plum::kClipTexels) + 1].w, static_cast<float>(plum::indexOf(id) - 2));
}

TEST(DrawListTest, FootprintsFollowWhatAClipDoesNotItsRow) {
  // The same box in the same clip hashes the same, even when the clip lands in another row.
  const auto hashOf = [](bool extraClipFirst) {
    DrawList list;
    if (extraClipFirst) {
      list.addClip({.rect = {{5, 5}, {6, 6}}});
    }
    list.addBox({.center = {50, 50}, .size = {10, 10}, .clip = plum::ClipRect{{0, 0}, {60, 60}}});
    list.build();
    return list.footprints()[0].hash;
  };
  EXPECT_EQ(hashOf(false), hashOf(true));
  DrawList moved;
  moved.addBox({.center = {50, 50}, .size = {10, 10}, .clip = plum::ClipRect{{0, 0}, {52, 60}}});
  moved.build();
  EXPECT_NE(moved.footprints()[0].hash, hashOf(false));
}

// New pixels under the same id (a UI drawn into a texture) show in the footprint of what draws
// that image, and of nothing else.
TEST(DrawListTest, FootprintsFollowTheContentVersionsOfImages) {
  const auto hashes = [](const plum::ContentVersions& versions) {
    plum::DrawList list;
    list.addImage({.image = plum::ImageId{7}, .center = {10, 10}, .size = {20, 20}}, 1);
    list.addImage({.image = plum::ImageId{8}, .center = {40, 10}, .size = {20, 20}, .z = 1}, 1);
    list.addBox({.center = {80, 10}, .size = {20, 20}, .z = 2});
    list.build(versions);
    std::vector<std::uint64_t> found;
    for (const plum::QuadFootprint& footprint : list.footprints()) {
      found.push_back(footprint.hash);
    }
    return found;
  };
  const auto never = hashes({});
  const auto once = hashes({{plum::ImageId{7}, 1}});
  const auto twice = hashes({{plum::ImageId{7}, 2}});
  ASSERT_EQ(never.size(), 3U);
  EXPECT_NE(once[0], never[0]);
  EXPECT_NE(twice[0], once[0]);
  EXPECT_EQ(twice[1], never[1]);
  EXPECT_EQ(twice[2], never[2]);
  EXPECT_EQ(hashes({{plum::ImageId{7}, 2}}), twice);
}

// A material in a list: element `x` of 20 pixels, at the z of everything else here.
plum::MaterialBox materialAt(float x, std::uint32_t shader = 1) {
  return {.material = {shader}, .center = {x, 10}, .size = {20, 20}};
}

TEST(DrawListTest, ElementsOfOneMaterialShareABatchWhateverTheirParameters) {
  DrawList list;
  plum::MaterialBox box = materialAt(10);
  list.addMaterial(box);
  box = materialAt(40);
  box.parameters[2] = {1, 2, 3, 4};
  box.color = {1, 0, 0, 0.5F};
  box.cornerRadii = glm::vec4{5};
  box.rotation = 1.0F;
  box.time = 3.0F;
  list.addMaterial(box);
  list.addMaterial(materialAt(70, 2));  // another shader
  list.addMaterial(materialAt(100, 2), 0x8000);  // with an image
  list.addMaterial(materialAt(130, 2), 0x8000);
  list.addMaterial(materialAt(160, 2), 0x8001);
  list.build();
  ASSERT_EQ(list.batches().size(), 4U);
  EXPECT_EQ(list.batches()[0].kind, QuadKind::Material);
  EXPECT_EQ(list.batches()[0].quadCount, 2U);
  EXPECT_EQ(list.batches()[0].shader.id, 1U);
  EXPECT_EQ(list.batches()[1].shader.id, 2U);
  EXPECT_EQ(list.batches()[1].material, plum::kSolidColorMaterial);
  EXPECT_EQ(list.batches()[2].quadCount, 2U);
  EXPECT_EQ(list.batches()[2].material, 0x8000);
  EXPECT_EQ(list.batches()[3].material, 0x8001);

  const plum::MaterialVertex& corner = list.materialVertices()[4];
  EXPECT_EQ(corner.parameters[2], glm::vec4(1, 2, 3, 4));
  EXPECT_EQ(corner.abgr, 0x800000ffU);  // not premultiplied
  EXPECT_EQ(corner.radii, glm::vec4(5));
  EXPECT_EQ(corner.local, glm::vec2(-11));  // a pixel of margin
  EXPECT_EQ(corner.shape, glm::vec4(10, 10, 3, 0));
}

TEST(DrawListTest, MaterialsAndBoxesKeepTheOrderTheyWereAddedIn) {
  DrawList list;
  list.addBox({.center = {10, 10}, .size = {20, 20}});
  list.addMaterial(materialAt(10));
  list.addBox({.center = {10, 10}, .size = {10, 10}});
  list.addMaterial(materialAt(10));
  list.addBox({.center = {10, 10}, .size = {10, 10}, .z = -1});  // behind all
  list.build();
  std::vector<QuadKind> kinds;
  for (const plum::DrawBatch& batch : list.batches()) {
    kinds.push_back(batch.kind);
  }
  EXPECT_EQ(kinds, (std::vector{QuadKind::Box, QuadKind::Material, QuadKind::Box, QuadKind::Material}));
}

TEST(DrawListTest, FootprintsOfMaterialsFollowWhatTheyShow) {
  const auto hashOf = [](const plum::MaterialBox& box, const plum::ContentVersions& versions = {}) {
    DrawList list;
    list.addMaterial(box, box.image ? plum::MaterialId{0x8000} : plum::kSolidColorMaterial);
    list.build(versions);
    EXPECT_EQ(list.footprints().size(), 1U);
    EXPECT_FALSE(list.footprints()[0].opaque);  // the shader may leave anything open
    return list.footprints()[0].hash;
  };
  const plum::MaterialBox box = materialAt(10);
  EXPECT_EQ(hashOf(box), hashOf(box));
  plum::MaterialBox other = box;
  other.parameters[3].w = 0.5F;
  EXPECT_NE(hashOf(other), hashOf(box));
  other = box;
  other.time = 0.5F;
  EXPECT_NE(hashOf(other), hashOf(box));
  other.time = 2.0F * plum::kMaterialTimePeriod;  // starts again
  EXPECT_EQ(hashOf(other), hashOf(box));
  EXPECT_NE(hashOf(materialAt(10, 2)), hashOf(box));
  other = box;
  other.image = plum::ImageId{0};  // an id like any other
  EXPECT_NE(hashOf(other), hashOf(box));
  EXPECT_NE(hashOf(other, {{plum::ImageId{0}, 1}}), hashOf(other));
  EXPECT_EQ(hashOf(box, {{plum::ImageId{0}, 1}}), hashOf(box));
}

TEST(DrawListTest, MaterialsAreClippedAsBoxes) {
  DrawList list;
  const plum::ClipId clip = list.addClip({.rect = {{0, 0}, {15, 100}}});
  plum::MaterialBox box = materialAt(10);
  box.clipId = clip;
  list.addMaterial(box);
  box = materialAt(60);
  box.clipId = clip;
  list.addMaterial(box);  // outside
  list.addMaterial(materialAt(100, 2));
  list.build();
  ASSERT_EQ(list.materialVertices().size(), 8U);
  EXPECT_LE(list.footprints()[0].bounds.max.x, 16.0F);
  // What was left out takes no shader from the others.
  ASSERT_EQ(list.batches().size(), 2U);
  EXPECT_EQ(list.batches()[1].shader.id, 2U);
}

TEST(DrawListTest, OpaqueBoxesUnderAClipShapeHideNothing) {
  DrawList list;
  const plum::ClipId round = list.addClip({.rect = {{0, 0}, {100, 100}}, .shape = plum::ClipShape{.halfSize = {50, 50}}});
  list.addBox({.center = {50, 50}, .size = {40, 40}, .color = {1, 0, 0, 1}, .clipId = list.addClip({.rect = {{0, 0}, {90, 90}}, .parent = round})});
  list.addBox({.center = {50, 50}, .size = {40, 40}, .color = {1, 0, 0, 1}, .clip = plum::ClipRect{{0, 0}, {60, 60}}});
  list.build();
  EXPECT_FALSE(list.footprints()[0].opaque.has_value());  // a shape somewhere in its chain
  EXPECT_TRUE(list.footprints()[1].opaque.has_value());
}

TEST(DrawListTest, DropsQuadsOutsideTheirClip) {
  const plum::ClipRect view{{0.0F, 0.0F}, {100.0F, 100.0F}};
  DrawList list;
  list.addBox({.center = {50, 50}, .size = {10, 10}, .clip = view});    // inside
  list.addBox({.center = {50, 300}, .size = {10, 10}, .clip = view});   // below
  list.addBox({.center = {-20, 50}, .size = {10, 10}, .clip = view});   // left
  list.addBox({.center = {104, 50}, .size = {10, 10}, .clip = view});   // straddles the edge
  list.addBox({.center = {50, 300}, .size = {10, 10}});                 // no clip: kept
  list.addImage({.center = {50, 300}, .size = {10, 10}, .clip = view}, 2);
  list.build();
  ASSERT_EQ(list.batches().size(), 1U);         // clips do not break batches
  EXPECT_EQ(list.batches()[0].quadCount, 3U);  // inside, straddling, unclipped
  EXPECT_TRUE(list.imageVertices().empty());
}

TEST(DrawListTest, ClearDropsEverything) {
  DrawList list;
  list.addBox(boxAt(1));
  list.build();
  list.clear();
  list.build();

  EXPECT_TRUE(list.boxVertices().empty());
  EXPECT_TRUE(list.batches().empty());
}

}  // namespace

namespace {

TEST(PhysicalScissorTest, ScalesAndCoversPartlyTouchedPixels) {
  const plum::ClipRect clip{{10.2F, 5.0F}, {20.4F, 15.0F}};
  EXPECT_EQ(plum::physicalScissor(clip, 1.0F, {100, 100}),
            (plum::PhysicalScissor{10, 5, 11, 10}));  // 10..21 x 5..15
  EXPECT_EQ(plum::physicalScissor(clip, 2.0F, {100, 100}),
            (plum::PhysicalScissor{20, 10, 21, 20}));  // 20..41 x 10..30
}

TEST(PhysicalScissorTest, CutsToTheFramebufferAndRejectsEmpty) {
  EXPECT_EQ(plum::physicalScissor({{-5, -5}, {10, 10}}, 2.0F, {15, 100}),
            (plum::PhysicalScissor{0, 0, 15, 20}));
  EXPECT_FALSE(plum::physicalScissor({{50, 50}, {60, 60}}, 1.0F, {40, 40}).has_value());
  EXPECT_FALSE(plum::physicalScissor({{5, 5}, {5, 9}}, 1.0F, {40, 40}).has_value());
}

}  // namespace

namespace {

TEST(DrawListTest, CornerColorsMakeGradients) {
  plum::DrawList list;
  list.addBox({.center = {10, 10}, .size = {20, 20},
               .cornerColors = std::array<glm::vec4, 4>{glm::vec4{1, 0, 0, 1}, glm::vec4{0, 1, 0, 1},
                                                        glm::vec4{0, 0, 1, 1}, glm::vec4{1, 1, 1, 1}}});
  list.build();
  const auto vertices = list.boxVertices();
  ASSERT_EQ(vertices.size(), 4U);
  EXPECT_NE(vertices[0].abgr, vertices[1].abgr);
  EXPECT_NE(vertices[1].abgr, vertices[2].abgr);
  EXPECT_EQ(vertices[3].abgr, 0xFFFFFFFFU);  // bottom-left: white, opaque
}

}  // namespace
