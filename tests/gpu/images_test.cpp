// SPDX-License-Identifier: MPL-2.0
// Images through the whole path (cache, scene, atlas, shader) on a GPU: the file with twice
// the pixels in a window of that scale, nine slices. Needs a GPU and a display, like the other GPU tests
// (label "gpu").
#include <gtest/gtest.h>

#include <cstdint>
#include <numbers>

#include "plum/ecs/components.hpp"
#include "plum/ecs/spawn.hpp"
#include "gpu_app.hpp"

namespace {

using namespace plum;

class ImagesGpuTest : public testing_support::GpuAppTest {
 protected:
  ImagesGpuTest() : GpuAppTest("images test", 400, 300) {}

  // The color at a place in logical pixels.
  [[nodiscard]] glm::ivec3 at(const Screenshot& shot, glm::vec2 place) const {
    const glm::uvec2 pixel{place * contentScale.value_or(window->contentScale())};
    const std::uint8_t* p = &shot.rgba[((std::size_t{pixel.y} * shot.width) + pixel.x) * 4];
    return {p[0], p[1], p[2]};
  }
};

TEST_F(ImagesGpuTest, AWindowDrawsTheFileForItsScale) {
  spawn(root, Transform2D{.position = {10, 10}}, ImageVisual{.path = "images/density.png", .pivot = {0, 0}});
  const glm::vec2 left{13, 34};  // the tile's left edge, outside its text
  const glm::ivec3 ordinary{62, 92, 170};
  const glm::ivec3 fine{38, 140, 104};
  contentScale = 1.0F;
  frame();
  EXPECT_EQ(at(capture(), left), ordinary);
  contentScale = 2.0F;
  frame();  // needs the other file, for the first time
  const Screenshot shot = capture();
  EXPECT_EQ(at(shot, left), fine);
  EXPECT_NE(at(shot, {59, 34}), fine);  // as large as before: 48 pixels from 10 on
  EXPECT_EQ(at(shot, {55, 34}), fine);
  contentScale = 1.0F;
  frame();
  EXPECT_EQ(at(capture(), left), ordinary);
}

TEST_F(ImagesGpuTest, ASlicedImageKeepsItsCorners) {
  // frame.png: 32 x 32, a rivet at (5.5, 5.5) in each corner, a dark plate from 8 on.
  spawn(root, Transform2D{.position = {10, 10}},
        ImageVisual{.path = "images/frame.png", .size = {200, 120}, .pivot = {0, 0}, .slices = {11, 11, 11, 11}});
  // A quarter turn and in a wide window: its corners stay as they are, too.
  spawn(root, Transform2D{.position = {390, 10}, .rotation = std::numbers::pi_v<float> / 2.0F},
        ImageVisual{.path = "images/frame.png", .size = {120, 60}, .pivot = {0, 0}, .slices = {11, 11, 11, 11}});
  const auto isRivet = [](glm::ivec3 c) { return c.r < 145 && c.r > c.b + 40; };
  const glm::ivec3 plate{38, 42, 54};
  for (const float scale : {1.0F, 2.0F}) {
    contentScale = scale;
    frame();
    const Screenshot shot = capture();
    const float right = static_cast<float>(shot.width) / scale;  // at 1 the window is more logical pixels wide
    ASSERT_GE(right, 200.0F);
    // The far corners of the first (200 x 120 at 10, 10), as in the image.
    EXPECT_TRUE(isRivet(at(shot, {15.5F, 15.5F}))) << scale;
    EXPECT_TRUE(isRivet(at(shot, {15.5F, 124.5F}))) << scale;
    EXPECT_FALSE(isRivet(at(shot, {15.5F, 70}))) << scale;
    EXPECT_EQ(at(shot, {110, 70}), plate) << scale;
    EXPECT_EQ(at(shot, {21.5F, 21.5F}), plate) << scale;
    if (right >= 390.0F) {
      EXPECT_TRUE(isRivet(at(shot, {204.5F, 15.5F})));
      EXPECT_TRUE(isRivet(at(shot, {384.5F, 15.5F})));
      EXPECT_TRUE(isRivet(at(shot, {335.5F, 124.5F})));
      EXPECT_EQ(at(shot, {360, 70}), plate);
    }
  }
}

}  // namespace
