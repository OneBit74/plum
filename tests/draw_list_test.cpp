#include <gtest/gtest.h>

#include <numbers>

#include "engine/render/draw_list.hpp"

namespace {

using engine::Box;
using engine::DrawList;
using engine::QuadKind;

Box boxAt(float x, std::uint8_t layer = 0, float z = 0.0F, engine::MaterialId material = 0) {
  return Box{.center = {x, 0.0F}, .size = {2.0F, 2.0F}, .layer = layer, .z = z,
             .material = material};
}

// The x of each quad's first vertex identifies the box (boxAt puts it at center.x - 1).
std::vector<float> boxOrder(const DrawList& list) {
  std::vector<float> order;
  const auto vertices = list.boxVertices();
  for (std::size_t i = 0; i < vertices.size(); i += 4) {
    order.push_back(vertices[i].x + 1.0F);
  }
  return order;
}

engine::GlyphQuad glyphQuadAt(float x, const engine::SlugGlyph& glyph) {
  return {.screenMin = {x, 0.0F}, .screenMax = {x + 1.0F, 1.0F}, .emMin = {0.0F, 0.0F},
          .emMax = {1.0F, 1.0F}, .glyph = &glyph};
}

TEST(PackPremultipliedTest, MultipliesColorByAlphaAndPacksAbgr) {
  EXPECT_EQ(engine::packPremultiplied({1.0F, 0.0F, 0.0F, 1.0F}), 0xff0000ffU);
  EXPECT_EQ(engine::packPremultiplied({1.0F, 1.0F, 1.0F, 0.5F}), 0x80808080U);
  EXPECT_EQ(engine::packPremultiplied({0.0F, 0.0F, 1.0F, 0.0F}), 0x00000000U);
}

TEST(PackPremultipliedTest, ClampsOutOfRangeValues) {
  EXPECT_EQ(engine::packPremultiplied({2.0F, -1.0F, 0.0F, 3.0F}), 0xff0000ffU);
}

TEST(DrawListTest, EmitsBoxCornersClockwiseFromTopLeft) {
  DrawList list;
  list.addBox(Box{.center = {10.0F, 20.0F}, .size = {4.0F, 2.0F}});
  list.build();

  const auto v = list.boxVertices();
  ASSERT_EQ(v.size(), 4U);
  EXPECT_FLOAT_EQ(v[0].x, 8.0F);
  EXPECT_FLOAT_EQ(v[0].y, 19.0F);
  EXPECT_FLOAT_EQ(v[1].x, 12.0F);
  EXPECT_FLOAT_EQ(v[1].y, 19.0F);
  EXPECT_FLOAT_EQ(v[2].x, 12.0F);
  EXPECT_FLOAT_EQ(v[2].y, 21.0F);
  EXPECT_FLOAT_EQ(v[3].x, 8.0F);
  EXPECT_FLOAT_EQ(v[3].y, 21.0F);
}

TEST(DrawListTest, RotatesBoxesAroundCenterClockwiseOnScreen) {
  DrawList list;
  list.addBox(Box{.center = {0.0F, 0.0F}, .size = {4.0F, 2.0F},
                  .rotation = std::numbers::pi_v<float> / 2.0F});
  list.build();

  // With y down, a quarter turn moves the top-left corner (-2, -1) to the top-right (1, -2).
  const auto v = list.boxVertices();
  EXPECT_NEAR(v[0].x, 1.0F, 1e-5F);
  EXPECT_NEAR(v[0].y, -2.0F, 1e-5F);
}

TEST(DrawListTest, SortsByLayerThenZThenMaterialAndKeepsSubmissionOrderForTies) {
  DrawList list;
  list.addBox(boxAt(1, /*layer=*/1, /*z=*/0));
  list.addBox(boxAt(2, /*layer=*/0, /*z=*/5));
  list.addBox(boxAt(3, /*layer=*/0, /*z=*/0, /*material=*/1));
  list.addBox(boxAt(4, /*layer=*/0, /*z=*/0, /*material=*/0));
  list.addBox(boxAt(5, /*layer=*/0, /*z=*/5));
  list.build();

  EXPECT_EQ(boxOrder(list), (std::vector<float>{4, 3, 2, 5, 1}));
}

TEST(DrawListTest, BreaksBatchesOnlyOnLayerOrMaterialChange) {
  DrawList list;
  list.addBox(boxAt(1, 0, 0, 0));
  list.addBox(boxAt(2, 0, 1, 0));  // different z, same layer and material: same batch
  list.addBox(boxAt(3, 0, 2, 1));
  list.addBox(boxAt(4, 1, 0, 1));
  list.build();

  const auto batches = list.batches();
  ASSERT_EQ(batches.size(), 3U);
  EXPECT_EQ(batches[0].firstQuad, 0U);
  EXPECT_EQ(batches[0].quadCount, 2U);
  EXPECT_EQ(batches[1].material, 1U);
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
  const engine::SlugGlyph glyph{.bandLocX = 7, .bandLocY = 2, .bandMaxX = 3, .bandMaxY = 4,
                                .empty = false};
  const engine::GlyphQuad quads[] = {glyphQuadAt(10.0F, glyph), glyphQuadAt(20.0F, glyph)};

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
  const engine::SlugGlyph glyph{.bandLocX = 7, .bandLocY = 2, .bandMaxX = 3, .bandMaxY = 4,
                                .bandTransform = {1.0F, 2.0F, 3.0F, 4.0F}, .empty = false};
  const engine::GlyphQuad quad{.screenMin = {10.0F, 20.0F}, .screenMax = {30.0F, 50.0F},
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
