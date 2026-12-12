#include <gtest/gtest.h>

#include <numbers>

#include "engine/render/box_batcher.hpp"

namespace {

using engine::Box;
using engine::BoxBatcher;

Box boxAt(float x, std::uint8_t layer = 0, float z = 0.0F, engine::MaterialId material = 0) {
  return Box{.center = {x, 0.0F}, .size = {2.0F, 2.0F}, .layer = layer, .z = z,
             .material = material};
}

// The x of each quad's first vertex identifies the box (boxAt puts it at center.x - 1).
std::vector<float> quadOrder(const BoxBatcher& batcher) {
  std::vector<float> order;
  const auto vertices = batcher.vertices();
  for (std::size_t i = 0; i < vertices.size(); i += 4) {
    order.push_back(vertices[i].x + 1.0F);
  }
  return order;
}

TEST(PackPremultipliedTest, MultipliesColorByAlphaAndPacksAbgr) {
  EXPECT_EQ(engine::packPremultiplied({1.0F, 0.0F, 0.0F, 1.0F}), 0xff0000ffU);
  EXPECT_EQ(engine::packPremultiplied({1.0F, 1.0F, 1.0F, 0.5F}), 0x80808080U);
  EXPECT_EQ(engine::packPremultiplied({0.0F, 0.0F, 1.0F, 0.0F}), 0x00000000U);
}

TEST(PackPremultipliedTest, ClampsOutOfRangeValues) {
  EXPECT_EQ(engine::packPremultiplied({2.0F, -1.0F, 0.0F, 3.0F}), 0xff0000ffU);
}

TEST(BoxBatcherTest, EmitsCornersClockwiseFromTopLeft) {
  BoxBatcher batcher;
  batcher.add(Box{.center = {10.0F, 20.0F}, .size = {4.0F, 2.0F}});
  batcher.build();

  const auto v = batcher.vertices();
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

TEST(BoxBatcherTest, RotatesAroundCenterClockwiseOnScreen) {
  BoxBatcher batcher;
  batcher.add(Box{.center = {0.0F, 0.0F}, .size = {4.0F, 2.0F},
                  .rotation = std::numbers::pi_v<float> / 2.0F});
  batcher.build();

  // With y down, a quarter turn moves the top-left corner (-2, -1) to the top-right (1, -2).
  const auto v = batcher.vertices();
  EXPECT_NEAR(v[0].x, 1.0F, 1e-5F);
  EXPECT_NEAR(v[0].y, -2.0F, 1e-5F);
}

TEST(BoxBatcherTest, SortsByLayerThenZThenMaterialAndKeepsSubmissionOrderForTies) {
  BoxBatcher batcher;
  batcher.add(boxAt(1, /*layer=*/1, /*z=*/0));
  batcher.add(boxAt(2, /*layer=*/0, /*z=*/5));
  batcher.add(boxAt(3, /*layer=*/0, /*z=*/0, /*material=*/1));
  batcher.add(boxAt(4, /*layer=*/0, /*z=*/0, /*material=*/0));
  batcher.add(boxAt(5, /*layer=*/0, /*z=*/5));
  batcher.build();

  EXPECT_EQ(quadOrder(batcher), (std::vector<float>{4, 3, 2, 5, 1}));
}

TEST(BoxBatcherTest, BreaksBatchesOnlyOnLayerOrMaterialChange) {
  BoxBatcher batcher;
  batcher.add(boxAt(1, 0, 0, 0));
  batcher.add(boxAt(2, 0, 1, 0));  // different z, same layer and material: same batch
  batcher.add(boxAt(3, 0, 2, 1));
  batcher.add(boxAt(4, 1, 0, 1));
  batcher.build();

  const auto batches = batcher.batches();
  ASSERT_EQ(batches.size(), 3U);
  EXPECT_EQ(batches[0].firstQuad, 0U);
  EXPECT_EQ(batches[0].quadCount, 2U);
  EXPECT_EQ(batches[1].material, 1U);
  EXPECT_EQ(batches[1].quadCount, 1U);
  EXPECT_EQ(batches[2].layer, 1U);
  EXPECT_EQ(batches[2].firstQuad, 3U);
}

TEST(BoxBatcherTest, SplitsBatchesAtSixteenBitIndexLimit) {
  BoxBatcher batcher;
  for (std::uint32_t i = 0; i < BoxBatcher::kMaxQuadsPerBatch + 1; ++i) {
    batcher.add(boxAt(0));
  }
  batcher.build();

  const auto batches = batcher.batches();
  ASSERT_EQ(batches.size(), 2U);
  EXPECT_EQ(batches[0].quadCount, BoxBatcher::kMaxQuadsPerBatch);
  EXPECT_EQ(batches[1].firstQuad, BoxBatcher::kMaxQuadsPerBatch);
  EXPECT_EQ(batches[1].quadCount, 1U);
}

TEST(BoxBatcherTest, ClearDropsEverything) {
  BoxBatcher batcher;
  batcher.add(boxAt(1));
  batcher.build();
  batcher.clear();
  batcher.build();

  EXPECT_TRUE(batcher.vertices().empty());
  EXPECT_TRUE(batcher.batches().empty());
}

}  // namespace
