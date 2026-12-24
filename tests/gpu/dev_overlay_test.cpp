// SPDX-License-Identifier: MPL-2.0
// The Inspector's overlays (the selection's outline and handles, the hover outline) under
// partial redraws and kept frames: they are drawn from the Inspector's world into the
// application's surface after the application, so their quads must take part in damage
// like the application's. After frames in which the hover moves, the selection changes and
// a handle drag turns an entity, the window must show what a full redraw shows, and
// unchanged frames must not be presented. Without a window system the Inspector is a
// window in the page, so the test opens no visible window. Needs a GPU and a display, like
// the other GPU tests (label "gpu").
#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <optional>

#include <flecs.h>

#include "plum/dev/dev_mode.hpp"
#include "plum/dev/inspector_parts.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "gpu_app.hpp"

namespace {

using namespace plum;

class DevOverlayTest : public testing_support::GpuAppTest {
 protected:
  DevOverlayTest() : GpuAppTest("dev overlay test", 1100, 640) {}
};

TEST_F(DevOverlayTest, OverlaysTakePartInPartialRedrawsAndKeptFrames) {
  // The application, right of where the in-page Inspector opens.
  spawn(root, Transform2D{.position = {550, 320}}, BoxVisual{.size = {1100, 640}, .color = {0.1F, 0.11F, 0.14F, 1}});
  const flecs::entity panel =
      spawn(root, Transform2D{.position = {950, 300}}, BoxVisual{.size = {160, 120}, .color = {0.25F, 0.3F, 0.4F, 1}});
  const flecs::entity badge =
      spawn(panel, Transform2D{.position = {30, 20}}, BoxVisual{.size = {40, 30}, .color = {0.9F, 0.5F, 0.2F, 1}});
  renderer->setPartialRedraw(true);

  dev::setEnabled(*ui, true);
  dev::setSelectMode(*ui, true);
  dev::select(*ui, panel);
  for (int i = 0; i < 30; ++i) {  // the Inspector opens and settles
    frame();
  }
  ASSERT_TRUE(dev::handlePosition(*ui, dev::Handle::Rotate));

  // The hover outline comes, moves to another entity and goes; the selection changes; the
  // panel is turned with its round handle.
  float redrawn = 0.0F;
  const auto at = [](glm::vec2 p, bool down = false) { return PointerState{.position = p, .primaryDown = down, .inside = true}; };
  const glm::vec2 badgeAt{950 + 30, 300 + 20};
  frame(at({900, 270}));
  redrawn = std::max(redrawn, renderer->stats().redrawnFraction);
  frame(at(badgeAt));
  redrawn = std::max(redrawn, renderer->stats().redrawnFraction);
  EXPECT_EQ(dev::hovered(*ui), badge);
  dev::select(*ui, badge);
  frame(at(badgeAt));
  dev::select(*ui, panel);
  frame(at({1050, 600}));
  const glm::vec2 rotate = *dev::handlePosition(*ui, dev::Handle::Rotate);
  frame(at(rotate, true));
  frame(at(rotate + glm::vec2{40, 10}, true));
  frame(at(rotate + glm::vec2{60, 30}, true));
  frame(at(rotate + glm::vec2{60, 30}));
  redrawn = std::max(redrawn, renderer->stats().redrawnFraction);
  EXPECT_NE(panel.get<Transform2D>().rotation, 0.0F);
  EXPECT_LT(redrawn, 0.6F) << "the overlays' changes should have been drawn partly";

  // The pointer rests: once the hover settled, nothing changes and nothing is presented.
  const PointerState resting = at({1080, 620});
  for (int i = 0; i < 5; ++i) {
    frame(resting);
  }
  int kept = 0;
  for (int i = 0; i < 10; ++i) {
    frame(resting);
    kept += renderer->stats().presented ? 0 : 1;
  }
  EXPECT_GE(kept, 8) << "unchanged frames with the overlays should not be presented";

  const Screenshot partial = capture(resting);
  // Drawn whole the same way, into the canvas: straight into the window OpenGL's rows run the
  // other way round, and some edge pixels round differently.
  renderer->setPartialRedraw(true);
  frame(resting);
  EXPECT_EQ(renderer->stats().redrawnFraction, 1.0F);
  const Screenshot full = capture(resting);
  ASSERT_EQ(partial.width, full.width);
  ASSERT_EQ(partial.height, full.height);
  int maxError = 0;
  std::size_t differing = 0;
  for (std::size_t i = 0; i < full.rgba.size(); ++i) {
    const int error = std::abs(static_cast<int>(partial.rgba[i]) - static_cast<int>(full.rgba[i]));
    maxError = std::max(maxError, error);
    differing += error != 0 ? 1U : 0U;
  }
  std::printf("[ gpu      ] dev overlays, partial redraw: %zu of %zu channel values differ, max error %d\n", differing,
              full.rgba.size(), maxError);
  EXPECT_EQ(maxError, 0);
  // The picture has the overlays: the rotate handle's white middle is where it is drawn.
  const glm::vec2 handleAt = *dev::handlePosition(*ui, dev::Handle::Rotate) * window->contentScale();
  const std::size_t pixel =
      ((static_cast<std::size_t>(handleAt.y) * full.width) + static_cast<std::size_t>(handleAt.x)) * 4;
  ASSERT_LT(pixel + 2, full.rgba.size());
  EXPECT_GT(full.rgba[pixel], 240);
  EXPECT_GT(full.rgba[pixel + 1], 240);
  EXPECT_GT(full.rgba[pixel + 2], 240);
  dev::setEnabled(*ui, false);
  frame(resting);
}

}  // namespace
