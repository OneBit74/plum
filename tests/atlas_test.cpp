// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <random>
#include <vector>

#include "plum/render/atlas_packer.hpp"
#include "plum/render/image_data.hpp"

namespace {

using plum::AtlasPacker;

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

// Random inserts and removals: live rectangles never overlap, stay in bounds and on cells,
// and the accounted area matches what is live.
TEST(AtlasPackerTest, StaysConsistentUnderRandomInsertsAndRemovals) {
  AtlasPacker packer{512, 512, 8};
  std::mt19937 random{7};
  std::uniform_int_distribution<std::uint32_t> size{1, 120};
  std::vector<AtlasPacker::Rect> live;
  for (int step = 0; step < 3000; ++step) {
    const bool removeOne = !live.empty() && random() % 3 == 0;
    if (removeOne) {
      const std::size_t i = random() % live.size();
      ASSERT_TRUE(packer.remove(live[i]));
      ASSERT_FALSE(packer.remove(live[i]));  // not twice
      live.erase(live.begin() + static_cast<std::ptrdiff_t>(i));
      continue;
    }
    const auto rect = packer.insert(size(random), size(random));
    if (!rect) {
      continue;
    }
    ASSERT_EQ(rect->x % 8, 0U);
    ASSERT_EQ(rect->y % 8, 0U);
    ASSERT_LE(rect->x + rect->width, 512U);
    ASSERT_LE(rect->y + rect->height, 512U);
    for (const auto& other : live) {
      ASSERT_FALSE(overlaps(*rect, other)) << "step " << step;
    }
    live.push_back(*rect);
  }
  std::uint64_t area = 0;
  for (const auto& r : live) {
    area += std::uint64_t{r.width} * r.height;
  }
  EXPECT_DOUBLE_EQ(packer.occupancy(), static_cast<double>(area) / (512.0 * 512.0));
}

TEST(AtlasPackerTest, FreeingEverythingRestoresTheWholePage) {
  AtlasPacker packer{256, 256, 8};
  std::mt19937 random{3};
  std::uniform_int_distribution<std::uint32_t> size{1, 50};
  std::vector<AtlasPacker::Rect> live;
  while (const auto rect = packer.insert(size(random), size(random))) {
    live.push_back(*rect);
  }
  ASSERT_GT(live.size(), 10U);
  std::shuffle(live.begin(), live.end(), random);
  for (const auto& rect : live) {
    ASSERT_TRUE(packer.remove(rect));
  }
  EXPECT_EQ(packer.freeRectCount(), 1U);
  EXPECT_DOUBLE_EQ(packer.occupancy(), 0.0);
  EXPECT_TRUE(packer.insert(256, 256).has_value());
}

TEST(AtlasPackerTest, ReusesAFreedSlot) {
  AtlasPacker packer{64, 64, 8};
  std::vector<AtlasPacker::Rect> tiles;
  for (int i = 0; i < 16; ++i) {
    tiles.push_back(*packer.insert(16, 16));
  }
  ASSERT_FALSE(packer.insert(16, 16).has_value());
  ASSERT_TRUE(packer.remove(tiles[5]));
  const auto again = packer.insert(16, 16);
  ASSERT_TRUE(again.has_value());
  EXPECT_EQ(*again, tiles[5]);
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
  const plum::ImageData image = plum::makeImage(2, 1, pixels);
  const plum::ImageData padded = plum::padImage(image, 3, 8);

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
