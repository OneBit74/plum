// SPDX-License-Identifier: MPL-2.0
// Images through the whole path (cache, scene, atlas, shader) on a GPU: the file with twice
// the pixels in a window of that scale. Needs a GPU and a display, like the other GPU tests
// (label "gpu").
#include <gtest/gtest.h>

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

}  // namespace
