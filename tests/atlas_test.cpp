#include <gtest/gtest.h>

#include <array>
#include <random>
#include <vector>

#include "engine/render/atlas_packer.hpp"
#include "engine/render/image_data.hpp"

namespace {

using engine::AtlasPacker;

bool overlaps(const AtlasPacker::Rect& a, const AtlasPacker::Rect& b) {
  return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height;
}

TEST(AtlasPackerTest, PlacesRectanglesOnCellsWithoutOverlap) {
  AtlasPacker packer{256, 256, 8};
  std::mt19937 random{42};
  std::uniform_int_distribution<std::uint32_t> size{1, 60};
  std::vector<AtlasPacker::Rect> placed;
  for (int i = 0; i < 200; ++i) {
    const std::uint32_t w = size(random);
    const std::uint32_t h = size(random);
    const auto rect = packer.insert(w, h);
    if (!rect) {
      continue;
    }
    EXPECT_EQ(rect->x % 8, 0U);
    EXPECT_EQ(rect->y % 8, 0U);
    EXPECT_GE(rect->width, w);
    EXPECT_GE(rect->height, h);
    EXPECT_LE(rect->x + rect->width, 256U);
    EXPECT_LE(rect->y + rect->height, 256U);
    for (const auto& other : placed) {
      ASSERT_FALSE(overlaps(*rect, other));
    }
    placed.push_back(*rect);
  }
  EXPECT_GT(placed.size(), 20U);
  // Random sizes up to 60 px in a 256 px page should still fill most of it.
  EXPECT_GT(packer.occupancy(), 0.6);
}

TEST(AtlasPackerTest, FillsAPageExactlyWithEqualTiles) {
  AtlasPacker packer{64, 64, 8};
  for (int i = 0; i < 16; ++i) {
    ASSERT_TRUE(packer.insert(16, 16).has_value()) << i;
  }
  EXPECT_FALSE(packer.insert(8, 8).has_value());
  EXPECT_DOUBLE_EQ(packer.occupancy(), 1.0);
}

TEST(AtlasPackerTest, RejectsWhatCannotFit) {
  AtlasPacker packer{64, 64, 8};
  EXPECT_FALSE(packer.insert(65, 8).has_value());
  EXPECT_FALSE(packer.insert(0, 8).has_value());
  EXPECT_THROW((AtlasPacker{60, 64, 8}), std::invalid_argument);
}

TEST(PadImageTest, RepeatsEdgesAndAlignsTheSize) {
  // 2x1: red, then green with half alpha.
  const std::array<std::uint8_t, 8> pixels{255, 0, 0, 255, 0, 255, 0, 128};
  const engine::ImageData image = engine::makeImage(2, 1, pixels);
  const engine::ImageData padded = engine::padImage(image, 3, 8);

  ASSERT_EQ(padded.width, 8U);   // 2 + 2 * 3 = 8
  ASSERT_EQ(padded.height, 8U);  // 1 + 6 = 7, aligned up to 8
  auto at = [&](std::uint32_t x, std::uint32_t y) {
    const std::size_t i = (std::size_t{y} * padded.width + x) * 4;
    return std::array<int, 4>{padded.pixels[i], padded.pixels[i + 1], padded.pixels[i + 2],
                              padded.pixels[i + 3]};
  };
  const std::array<int, 4> red{255, 0, 0, 255};
  const std::array<int, 4> green{0, 128, 0, 128};  // premultiplied
  EXPECT_EQ(at(3, 3), red);    // the original's first pixel at (gutter, gutter)
  EXPECT_EQ(at(4, 3), green);
  EXPECT_EQ(at(0, 0), red);    // corner gutter repeats the corner
  EXPECT_EQ(at(7, 7), green);  // alignment padding repeats the last pixel too
  EXPECT_EQ(padded.mipCount, 4U);
}

}  // namespace
