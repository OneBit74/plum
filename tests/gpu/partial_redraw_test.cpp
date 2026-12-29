// SPDX-License-Identifier: MPL-2.0
// Partial redraws: after a sequence of changing frames drawn with partial redraws, the
// window must show exactly what a full redraw of the last frame shows. Needs a GPU and a
// display, like the other GPU tests (label "gpu").
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "renderer_test.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/render/image_data.hpp"
#include "plum/text/font_face.hpp"
#include "plum/text/slug_font_data.hpp"
#include "test_paths.hpp"

namespace {

using namespace plum;

class PartialRedrawTest : public testing_support::RendererTest {
 protected:
  // Srgb: what the expected colors are mixed with.
  PartialRedrawTest() : RendererTest(testWindow("partial redraw test", 480, 320), ColorBlending::Srgb) {}
};
class SmallTextTest : public PartialRedrawTest {};
class SurfacesTest : public PartialRedrawTest {
 protected:
  void SetUp() override {
    PartialRedrawTest::SetUp();
    if (IsSkipped()) {
      return;
    }
    system = services->get<IWindowSystem*>();
    tool = system->createWindow(testWindow("tool", 200, 160));
    ASSERT_NE(tool, nullptr);
    second = renderer->addSurface(*tool);
  }

  IWindowSystem* system{nullptr};
  std::unique_ptr<IWindow> tool;
  SurfaceId second{};
};

struct Scene {
  FontId font{};
  ImageId image{};
};

// Frame `n` of a scene that changes in several ways.
void draw(IRenderer& renderer, const Scene& scene, int n) {
  const float t = static_cast<float>(n);
  // Moves behind an opaque window (covered there) and out from under it.
  renderer.drawBox({.center = {120.0F + (12.0F * t), 120.0F}, .size = {40, 40}, .color = {0.9F, 0.4F, 0.2F, 1}});
  // An opaque rounded window on top; its corners do not hide what is behind.
  renderer.drawBox({.center = {200, 140}, .size = {160, 120}, .color = {0.15F, 0.16F, 0.2F, 1}, .z = 5,
                    .cornerRadii = glm::vec4{16}});
  // Translucent, changing color over the window's edge.
  renderer.drawBox({.center = {280, 200}, .size = {80, 60}, .color = {0.2F, 0.6F, 1.0F, 0.2F + (0.05F * t)}, .z = 6});
  // Text that changes.
  renderer.drawText({.font = scene.font, .utf8 = "frame " + std::to_string(n), .position = {30, 280}, .size = 24,
                     .color = {1, 1, 1, 1}, .z = 7});
  // A moving image.
  renderer.drawImage({.image = scene.image, .center = {400.0F, 60.0F + (5.0F * t)}, .size = {32, 32}, .z = 8});
  // Here until frame 4.
  if (n < 4) {
    renderer.drawBox({.center = {420, 260}, .size = {50, 50}, .rotation = 0.3F, .color = {0.3F, 0.9F, 0.4F, 1}});
  }
}

TEST_F(PartialRedrawTest, ChangedFramesLookLikeFullRedraws) {
  Scene scene;
  scene.font = renderer->addFont(std::make_shared<SlugFont>(FontFace{plum::testing_support::testAssets() / "fonts/Inter-Regular.ttf"}));
  std::vector<std::uint8_t> pixels(std::size_t{16} * 16 * 4);
  for (std::size_t i = 0; i < pixels.size(); i += 4) {
    pixels[i] = static_cast<std::uint8_t>(i % 255);
    pixels[i + 1] = 200;
    pixels[i + 2] = static_cast<std::uint8_t>((i * 7) % 255);
    pixels[i + 3] = 255;
  }
  scene.image = renderer->addImage(makeImage(16, 16, pixels));

  constexpr int kLast = 8;
  float redrawn = 0.0F;
  for (int n = 0; n < kLast; ++n) {
    frame([&] { draw(*renderer, scene, n); });
    if (n > 0) {
      redrawn = std::max(redrawn, renderer->stats().redrawnFraction);
    }
  }
  EXPECT_LT(redrawn, 0.6F) << "the frames should have been drawn partly";

  // The same frame again: nothing reaches the window or the GPU (after the window settled:
  // a new window may still report lost content for a frame or two).
  const int kept = keptOfTen([&] { draw(*renderer, scene, kLast - 1); });
  EXPECT_GE(kept, 8) << "unchanged frames should not be presented";
  EXPECT_EQ(renderer->stats().drawCalls, 0U);
  const Screenshot partial = capture([&] { draw(*renderer, scene, kLast); });

  // Drawn whole the same way, into the canvas: straight into the window OpenGL's rows run the
  // other way round, and some edge pixels round differently.
  renderer->setPartialRedraw(true);
  frame([&] { draw(*renderer, scene, kLast); });
  EXPECT_EQ(renderer->stats().redrawnFraction, 1.0F);
  const Screenshot full = capture([&] { draw(*renderer, scene, kLast); });

  ASSERT_EQ(partial.width, full.width);
  ASSERT_EQ(partial.height, full.height);
  int maxError = 0;
  std::size_t differing = 0;
  for (std::size_t i = 0; i < full.rgba.size(); ++i) {
    const int error = std::abs(static_cast<int>(partial.rgba[i]) - static_cast<int>(full.rgba[i]));
    maxError = std::max(maxError, error);
    differing += error != 0 ? 1U : 0U;
  }
  std::printf("[ gpu      ] partial redraw: %zu of %zu channel values differ, max error %d\n", differing,
              full.rgba.size(), maxError);
  EXPECT_EQ(maxError, 0);
}

// Small text stands on the physical pixel rows: "x" has a hard top and bottom wherever its
// baseline is asked for, and moving it within a pixel changes nothing (the frame is kept).
// Scaled text is drawn exactly where it is.
TEST_F(SmallTextTest, StandsOnThePixelRowsUnlessScaled) {
  const FontId font = renderer->addFont(std::make_shared<SlugFont>(FontFace{plum::testing_support::testAssets() / "fonts/Inter-Regular.ttf"}));
  scale = 1.0F;  // logical = physical pixels
  const auto text = [&](float baseline, const glm::mat3& transform) {
    box({0, 0}, {200, 100}, {0, 0, 0, 1});
    renderer->drawText({.font = font, .utf8 = "xxxx", .position = {20.3F, baseline}, .size = 12, .z = 1, .transform = transform});
  };
  // The sum of each row's red channel: rows of the picture that text reached.
  const auto litRows = [&](float baseline, const glm::mat3& transform) {
    const Screenshot shot = capture([&] { text(baseline, transform); });
    std::vector<int> rows;
    for (std::size_t y = 0; y < 90; ++y) {
      int sum = 0;
      for (std::size_t x = 10; x < 90; ++x) {
        sum += shot.rgba[((y * shot.width) + x) * 4];
      }
      if (sum > 0) {
        rows.push_back(static_cast<int>(y));
      }
    }
    return rows;
  };
  const std::vector<int> seven{33, 34, 35, 36, 37, 38, 39};  // 12 px: an x-height of 6.55, stretched to 7
  EXPECT_EQ(litRows(40.0F, glm::mat3{1.0F}), seven);
  EXPECT_EQ(litRows(40.4F, glm::mat3{1.0F}), seven);
  EXPECT_EQ(litRows(20.7F, affine2D({0.0F, 19.0F})), seven);
  // Scaled by a little: 6.6 px high from 40.4 up, so rows 33 to 40.
  EXPECT_EQ(litRows(40.0F, affine2D({0.0F, 0.0F}, 0.0F, {1.01F, 1.01F})), (std::vector<int>{33, 34, 35, 36, 37, 38, 39, 40}));

  (void)litRows(40.0F, glm::mat3{1.0F});
  int kept = 0;
  for (int i = 0; i < 10; ++i) {
    frame([&] { text(40.0F + (0.04F * static_cast<float>(i)), glm::mat3{1.0F}); });
    kept += renderer->stats().presented ? 0 : 1;
  }
  EXPECT_GE(kept, 8);
  frame([&] { text(41.0F, glm::mat3{1.0F}); });
  EXPECT_TRUE(renderer->stats().presented);
}

// A screenshot of the main window in a frame that draws another window's canvas too: OpenGL
// read that canvas instead (the frame buffer bound last).
TEST_F(SurfacesTest, AScreenshotOfTheMainWindowIsNotOfAnotherOne) {
  const Screenshot shot = capture([&] {
    box({0, 0}, {200, 200}, {1, 0, 0, 1});
    renderer->beginSurface(second, tool->framebufferSize(), tool->contentScale());
    box({0, 0}, {200, 160}, {0, 0, 1, 1});
  });
  for (const float y : {20.0F, 100.0F, 180.0F}) {
    EXPECT_EQ(pixel(shot, {100, y}), glm::ivec3(255, 0, 0)) << "at y " << y;
  }
}

// Two windows in one renderer: each shows only its own draws and clips (each has its own
// draw list and clip table), a window whose draws did not change is not drawn into while
// the other one is, and a removed window's surface goes without disturbing the other.
TEST_F(SurfacesTest, TwoWindowsShowTheirOwnDrawsAndClips) {
  EXPECT_NE(second, kMainSurface);

  // Main: a red box clipped to its left half. Tool: a blue box clipped to its top half.
  const auto begin = [&](float blueAlpha) {
    system->pollEvents();
    renderer->beginFrame(window->framebufferSize(), window->contentScale());
    EXPECT_EQ(renderer->currentSurface(), kMainSurface);
    const ClipId left = renderer->addClip({.rect = {{0, 0}, {100, 320}}});
    renderer->drawBox({.center = {100, 100}, .size = {200, 200}, .color = {1, 0, 0, 1}, .clipId = left});
    renderer->beginSurface(second, tool->framebufferSize(), tool->contentScale());
    EXPECT_EQ(renderer->viewportSize(), glm::vec2(200, 160));
    const ClipId top = renderer->addClip({.rect = {{0, 0}, {200, 50}}});
    renderer->drawBox({.center = {100, 80}, .size = {160, 160}, .color = {0, 0, 1, blueAlpha}, .clipId = top});
  };
  const auto pixelOf = [](const Screenshot& shot, glm::vec2 at, float ownScale) {
    const std::size_t x = static_cast<std::size_t>(at.x * ownScale);
    const std::size_t y = static_cast<std::size_t>(at.y * ownScale);
    const std::uint8_t* p = &shot.rgba[((y * shot.width) + x) * 4];
    return glm::ivec3{p[0], p[1], p[2]};
  };
  const auto captureBoth = [&](float blueAlpha) {
    std::optional<Screenshot> mainShot;
    std::optional<Screenshot> toolShot;
    for (int i = 0; i < 30 && (!mainShot || !toolShot); ++i) {
      begin(blueAlpha);
      if (i == 0) {
        renderer->requestScreenshot([&](const Screenshot& s) { mainShot = s; }, kMainSurface);
        renderer->requestScreenshot([&](const Screenshot& s) { toolShot = s; }, second);
      }
      renderer->endFrame();
    }
    if (!mainShot || !toolShot) {
      throw std::runtime_error("no screenshot arrived");
    }
    return std::pair{*mainShot, *toolShot};
  };

  for (int i = 0; i < 3; ++i) {
    begin(1.0F);
    renderer->endFrame();
  }
  const auto [mainShot, toolShot] = captureBoth(1.0F);
  const float mainScale = window->contentScale();
  const float toolScale = tool->contentScale();
  EXPECT_EQ(toolShot.width, static_cast<std::uint32_t>(200 * toolScale));
  EXPECT_EQ(pixelOf(mainShot, {50, 100}, mainScale), glm::ivec3(255, 0, 0));    // inside its clip
  EXPECT_NE(pixelOf(mainShot, {150, 100}, mainScale), glm::ivec3(255, 0, 0));   // cut by its clip
  EXPECT_EQ(pixelOf(toolShot, {100, 25}, toolScale), glm::ivec3(0, 0, 255));    // inside its clip
  EXPECT_NE(pixelOf(toolShot, {100, 120}, toolScale), glm::ivec3(0, 0, 255));   // cut by its clip
  EXPECT_NE(pixelOf(toolShot, {10, 25}, toolScale), glm::ivec3(255, 0, 0));     // nothing of the main window

  // Nothing changes: no window is drawn into, no GPU frame.
  int kept = 0;
  for (int i = 0; i < 6; ++i) {
    begin(1.0F);
    renderer->endFrame();
    kept += renderer->stats().presented ? 0 : 1;
  }
  EXPECT_GE(kept, 4);
  // Only the tool window changes: only its box is drawn (one call; the main window's red
  // box is not submitted).
  begin(0.5F);
  renderer->endFrame();
  EXPECT_TRUE(renderer->stats().presented);
  EXPECT_EQ(renderer->stats().drawCalls, 1U);

  const auto [mainAfter, toolAfter] = captureBoth(0.5F);
  EXPECT_EQ(pixelOf(mainAfter, {50, 100}, mainScale), glm::ivec3(255, 0, 0));
  const glm::ivec3 blended = pixelOf(toolAfter, {100, 25}, toolScale);
  EXPECT_NEAR(blended.z, 127 + 0x17, 2);  // half blue over half the clear color (0x1e1e2e)

  // The tool window goes; the main window keeps drawing.
  renderer->removeSurface(second);
  tool.reset();
  for (int i = 0; i < 3; ++i) {
    system->pollEvents();
    renderer->beginFrame(window->framebufferSize(), window->contentScale());
    renderer->drawBox({.center = {60, 60}, .size = {40, 40}, .color = {0, 1, 0, 1}});
    renderer->endFrame();
    if (i == 0) {
      EXPECT_EQ(renderer->stats().drawCalls, 1U);  // the new box (the rest is unchanged)
    }
  }
}

void setVariable(const char* name, const char* value) {  // nullptr: not set
#if defined(_WIN32)
  _putenv_s(name, value != nullptr ? value : "");
#else
  value != nullptr ? setenv(name, value, 1) : unsetenv(name);
#endif
}

// Asked for by name (PLUM_BGFX_RENDERER), a backend is that one or an error, not quietly
// another one. (An error skips the tests above; tools/check.sh takes a skip for a failure.)
class BackendTest : public PartialRedrawTest {
 protected:
  void SetUp() override {}  // the test starts it
};
TEST_F(BackendTest, ANamedBackendThatCannotStartIsAnError) {
  const auto errorWith = [this](const char* name) {
    const char* before = std::getenv("PLUM_BGFX_RENDERER");
    const std::optional<std::string> kept = before != nullptr ? std::optional<std::string>{before} : std::nullopt;
    setVariable("PLUM_BGFX_RENDERER", name);
    std::string error;
    try {
      (void)makeServices(ColorBlending::Srgb)->get<IRenderer*>();
    } catch (const std::exception& e) {
      error = e.what();
    }
    setVariable("PLUM_BGFX_RENDERER", kept ? kept->c_str() : nullptr);
    return error;
  };
#if defined(__APPLE__)
  constexpr const char* kElsewhere = "opengl";
#else
  constexpr const char* kElsewhere = "metal";
#endif
  EXPECT_THAT(errorWith(kElsewhere), ::testing::HasSubstr("PLUM_BGFX_RENDERER"));
  EXPECT_THAT(errorWith("direct3d"), ::testing::HasSubstr("PLUM_BGFX_RENDERER=direct3d"));
}

}  // namespace
