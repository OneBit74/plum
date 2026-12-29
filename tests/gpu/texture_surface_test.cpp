// SPDX-License-Identifier: MPL-2.0
// Texture surfaces (IRenderer::addTextureSurface): what is drawn into one and shown as an image
// looks as if it were drawn into the window, the right way up on every backend; unchanged ones
// cost nothing, and changed ones are seen by what shows them. Needs a GPU and a display.
#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include <fruit/fruit.h>
#include <glm/gtc/constants.hpp>

#include "test_windows.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/render/renderer_component.hpp"
#include "plum/text/font_face.hpp"
#include "plum/text/slug_font_data.hpp"
#include "test_paths.hpp"

namespace {

using namespace plum;

constexpr glm::vec4 kRed{1, 0, 0, 1};
constexpr glm::vec4 kGreen{0, 1, 0, 1};
constexpr glm::vec4 kBlue{0, 0, 1, 1};
constexpr glm::vec4 kBlack{0, 0, 0, 1};

class TextureSurfaceTest : public ::testing::Test {
 protected:
  using Services = fruit::Injector<IRenderer, IWindow, IWindowSystem>;
  using Draws = std::function<void()>;

  static fruit::Component<IRenderer, IWindow, IWindowSystem> getComponent() {
    return fruit::createComponent()
        .registerProvider([] { return WindowConfig{.title = "texture surface test", .width = 320, .height = 200, .visible = testing_support::testWindowsShown()}; })
        .install(getWindowComponent)
        .install(getRendererComponent);
  }

  void SetUp() override {
    try {
      services = std::make_unique<Services>(getComponent);
    } catch (const std::exception& error) {
      GTEST_SKIP() << "no GPU or display: " << error.what();
    }
    window = services->get<IWindow*>();
    renderer = services->get<IRenderer*>();
    renderer->setPartialRedraw(true);
  }

  // A frame with `draws` into the main window; they may begin other surfaces.
  void frame(const Draws& draws) {
    window->pollEvents();
    renderer->beginFrame(window->framebufferSize(), window->contentScale());
    draws();
    renderer->endFrame();
  }
  // The window in the first of the frames with `draws`.
  Screenshot capture(const Draws& draws) {
    std::optional<Screenshot> shot;
    for (int i = 0; i < 30 && !shot; ++i) {
      frame([&] {
        if (i == 0) {
          renderer->requestScreenshot([&shot](const Screenshot& s) { shot = s; });
        }
        draws();
      });
    }
    if (!shot) {
      throw std::runtime_error("no screenshot arrived");
    }
    return *shot;
  }
  // How many of ten frames with `draws` reached neither the window nor the GPU.
  int keptOfTen(const Draws& draws) {
    int kept = 0;
    for (int i = 0; i < 10; ++i) {
      frame(draws);
      kept += renderer->stats().presented ? 0 : 1;
    }
    return kept;
  }
  // A color in the middle of a flat area, logical pixels.
  [[nodiscard]] glm::ivec3 pixel(const Screenshot& shot, glm::vec2 at) const {
    const float scale = window->contentScale();
    const auto x = static_cast<std::size_t>(at.x * scale);
    const auto y = static_cast<std::size_t>(at.y * scale);
    const std::uint8_t* p = &shot.rgba[((y * shot.width) + x) * 4];
    return {p[0], p[1], p[2]};
  }
  static glm::ivec3 rgb(glm::vec4 color) { return glm::ivec3{glm::vec3{color} * 255.0F}; }
  static int maxError(const Screenshot& a, const Screenshot& b) {
    if (a.rgba.size() != b.rgba.size()) {
      return 256;
    }
    int error = 0;
    for (std::size_t i = 0; i < a.rgba.size(); ++i) {
      error = std::max(error, std::abs(static_cast<int>(a.rgba[i]) - static_cast<int>(b.rgba[i])));
    }
    return error;
  }
  void box(glm::vec2 topLeft, glm::vec2 size, glm::vec4 color, float z = 0) const {
    renderer->drawBox({.center = topLeft + (size * 0.5F), .size = size, .color = color, .z = z});
  }

  std::unique_ptr<Services> services;
  IWindow* window{nullptr};
  IRenderer* renderer{nullptr};
};

// Boxes, text, strokes, an image and clips; with `ground`, opaque everywhere.
TEST_F(TextureSurfaceTest, ShownItLooksLikeTheSameDrawsInTheWindow) {
  const FontId font = renderer->addFont(std::make_shared<SlugFont>(FontFace{plum::testing_support::testAssets() / "fonts/Inter-Regular.ttf"}));
  const ImageId image = renderer->addImage(makeImage(2, 2, std::vector<std::uint8_t>{255, 0, 0, 255, 0, 255, 0, 255,  //
                                                                                     0, 0, 255, 255, 255, 255, 0, 255}));
  const auto scene = [&](int n, bool ground) {
    const float t = static_cast<float>(n);
    if (ground) {
      box({0, 0}, {320, 200}, {0.2F, 0.2F, 0.3F, 1});
    }
    renderer->drawBox({.center = {60, 40}, .size = {80, 50}, .rotation = 0.2F, .color = {0.9F, 0.4F, 0.2F, 1}, .z = 1, .cornerRadii = glm::vec4{4, 12, 20, 0}});
    renderer->drawText({.font = font, .utf8 = "Upright " + std::to_string(n), .position = {20, 120}, .size = 22, .z = 2});
    renderer->drawImage({.image = image, .center = {240, 50 + (3 * t)}, .size = {60, 40}, .z = 3});
    const ClipId clip = renderer->addClip({.rect = {{200, 120}, {300, 150}}});
    renderer->drawBox({.center = {250, 150}, .size = {60, 60}, .color = {0.3F, 0.9F, 0.4F, 0.5F}, .z = 4, .clipId = clip, .cornerRadii = glm::vec4{30}});
  };
  const TextureSurface texture = renderer->addTextureSurface(window->framebufferSize());
  const auto shown = [&](int n, bool ground) {
    renderer->drawImage({.image = texture.image, .center = {160, 100}, .size = {320, 200}});
    renderer->beginSurface(texture.surface, window->framebufferSize(), window->contentScale());
    scene(n, ground);
  };
  for (const bool ground : {true, false}) {
    // Changed bit by bit in the texture, in one go in the window.
    for (int n = 0; n < 6; ++n) {
      frame([&] { shown(n, ground); });
    }
    const Screenshot through = capture([&] { shown(6, ground); });
    renderer->setPartialRedraw(true);
    const Screenshot direct = capture([&] { scene(6, ground); });
    const int error = maxError(through, direct);
    std::printf("[ gpu      ] texture surface, %s: max error %d\n", ground ? "opaque" : "transparent", error);
    // Transparent: what is translucent is rounded once in the texture and once over the window.
    EXPECT_LE(error, ground ? 0 : 2);
    EXPECT_NE(maxError(through, capture([&] { scene(5, ground); })), 0);
  }
}

TEST_F(TextureSurfaceTest, StandsTheRightWayUpWhollyInPartsAndTurned) {
  const TextureSurface texture = renderer->addTextureSurface({100, 60});
  const Draws quarters = [&] {
    renderer->beginSurface(texture.surface, {100, 60}, 1.0F);
    EXPECT_EQ(renderer->viewportSize(), glm::vec2(100, 60));
    box({0, 0}, {50, 30}, kRed);
    box({50, 0}, {50, 30}, kGreen);
    box({0, 30}, {50, 30}, kBlue);
    // Nothing in the lower right: transparent.
  };
  const Screenshot shot = capture([&] {
    renderer->drawImage({.image = texture.image, .center = {60, 40}, .size = {100, 60}});
    // Its lower half; the upper left quarter of the whole turned by a quarter to the right.
    renderer->drawImage({.image = texture.image, .center = {200, 40}, .size = {100, 60}, .uv = {0, 0.5F, 1, 1}});
    renderer->drawImage({.image = texture.image, .center = {60, 140}, .size = {100, 60}, .rotation = glm::half_pi<float>()});
    quarters();
  });
  const glm::ivec3 ground = pixel(shot, {300, 180});
  EXPECT_EQ(pixel(shot, {35, 25}), rgb(kRed));
  EXPECT_EQ(pixel(shot, {85, 25}), rgb(kGreen));
  EXPECT_EQ(pixel(shot, {35, 55}), rgb(kBlue));
  EXPECT_EQ(pixel(shot, {85, 55}), ground);
  EXPECT_EQ(pixel(shot, {175, 20}), rgb(kBlue));
  EXPECT_EQ(pixel(shot, {175, 60}), rgb(kBlue));
  EXPECT_EQ(pixel(shot, {225, 20}), ground);
  EXPECT_EQ(pixel(shot, {75, 115}), rgb(kRed));    // was upper left, now upper right
  EXPECT_EQ(pixel(shot, {75, 165}), rgb(kGreen));  // now lower right
  EXPECT_EQ(pixel(shot, {45, 115}), rgb(kBlue));   // now upper left
}

TEST_F(TextureSurfaceTest, CostsNothingUnchangedAndIsSeenWhenItChanges) {
  const TextureSurface texture = renderer->addTextureSurface({64, 64});
  glm::vec4 color = kRed;
  bool begin = true;
  const Draws draws = [&] {
    box({200, 100}, {40, 40}, kBlue);
    renderer->drawImage({.image = texture.image, .center = {50, 50}, .size = {64, 64}});
    if (begin) {
      renderer->beginSurface(texture.surface, {64, 64}, 1.0F);
      box({0, 0}, {64, 64}, color);
    }
  };
  frame(draws);
  EXPECT_EQ(pixel(capture(draws), {50, 50}), rgb(kRed));
  EXPECT_GE(keptOfTen(draws), 8);
  EXPECT_EQ(renderer->stats().drawCalls, 0U);

  // Only the texture's draws change: the window shows it in the same frame, and draws no more
  // than the texture's place again.
  color = kGreen;
  std::optional<Screenshot> changed;
  frame([&] {
    renderer->requestScreenshot([&](const Screenshot& s) { changed = s; });
    draws();
  });
  EXPECT_TRUE(renderer->stats().presented);
  EXPECT_EQ(renderer->stats().drawCalls, 2U);  // the box in the texture, the image
  EXPECT_LT(renderer->stats().redrawnFraction, 0.1F);
  for (int i = 0; i < 30 && !changed; ++i) {
    frame(draws);
  }
  ASSERT_TRUE(changed);
  EXPECT_EQ(pixel(*changed, {50, 50}), rgb(kGreen));

  // Not begun: it keeps what it showed.
  begin = false;
  EXPECT_GE(keptOfTen(draws), 8);
  EXPECT_EQ(pixel(capture(draws), {50, 50}), rgb(kGreen));
  // Partial redraws off: the texture is drawn again every frame, with the same result.
  begin = true;
  renderer->setPartialRedraw(false);
  color = kRed;
  EXPECT_EQ(keptOfTen(draws), 0);
  renderer->setPartialRedraw(true);
  EXPECT_EQ(pixel(capture(draws), {50, 50}), rgb(kRed));
}

TEST_F(TextureSurfaceTest, TexturesShowEachOtherInAnyOrder) {
  // `outer` shows `inner` and has the lower id; both are begun after what shows them.
  const TextureSurface outer = renderer->addTextureSurface({80, 80});
  const TextureSurface inner = renderer->addTextureSurface({40, 40});
  glm::vec4 color = kRed;
  const Draws draws = [&] {
    renderer->drawImage({.image = outer.image, .center = {50, 50}, .size = {80, 80}});
    renderer->beginSurface(outer.surface, {80, 80}, 1.0F);
    box({0, 0}, {80, 80}, kBlue);
    renderer->drawImage({.image = inner.image, .center = {20, 20}, .size = {40, 40}});
    renderer->drawImage({.image = outer.image, .center = {60, 60}, .size = {20, 20}});  // itself: left out
    renderer->beginSurface(inner.surface, {40, 40}, 1.0F);
    box({0, 0}, {40, 40}, color);
  };
  for (const glm::vec4 next : {kRed, kGreen}) {
    color = next;
    const Screenshot shot = capture(draws);
    EXPECT_EQ(pixel(shot, {30, 30}), rgb(next));
    EXPECT_EQ(pixel(shot, {70, 70}), rgb(kBlue));
    EXPECT_GE(keptOfTen(draws), 8);
  }
}

TEST_F(TextureSurfaceTest, ANewOneIsTransparentAndCanBeResizedAndRemoved) {
  TextureSurface texture = renderer->addTextureSurface({64, 64});
  const Draws image = [&] {
    box({0, 0}, {320, 200}, kBlack);
    renderer->drawImage({.image = texture.image, .center = {50, 50}, .size = {64, 64}, .z = 1});
  };
  EXPECT_EQ(pixel(capture(image), {50, 50}), rgb(kBlack));
  const auto filled = [&](FramebufferSize size) {
    return [this, &texture, &image, size] {
      image();
      renderer->beginSurface(texture.surface, size, 1.0F);
      box({0, 0}, {static_cast<float>(size.width), static_cast<float>(size.height) / 2}, kRed);
    };
  };
  for (const FramebufferSize size : {FramebufferSize{64, 64}, FramebufferSize{200, 100}, FramebufferSize{10, 30}}) {
    const Screenshot shot = capture(filled(size));
    EXPECT_EQ(pixel(shot, {50, 30}), rgb(kRed));
    EXPECT_EQ(pixel(shot, {50, 70}), rgb(kBlack));
  }
  // Its image belongs to it.
  EXPECT_FALSE(renderer->removeImage(texture.image));
  // Removed in the middle of a frame that shows it: that frame still does.
  std::optional<Screenshot> last;
  renderer->setPartialRedraw(true);  // drawn whole
  frame([&] {
    renderer->requestScreenshot([&](const Screenshot& s) { last = s; });
    image();
    renderer->removeSurface(texture.surface);
  });
  const Screenshot after = capture(image);
  ASSERT_TRUE(last);
  EXPECT_EQ(pixel(*last, {50, 30}), rgb(kRed));
  EXPECT_EQ(pixel(after, {50, 30}), rgb(kBlack));
  // The next one gets its place, and none of its picture.
  texture = renderer->addTextureSurface({64, 64});
  EXPECT_EQ(pixel(capture(image), {50, 30}), rgb(kBlack));
  EXPECT_THROW((void)renderer->addTextureSurface({0, 10}), std::invalid_argument);
  EXPECT_THROW((void)renderer->addTextureSurface({1 << 20, 10}), std::invalid_argument);
}

}  // namespace
