// SPDX-License-Identifier: MPL-2.0
// External images (IRenderer::addExternalImage): textures and frame buffers made with bgfx by the
// program (here the test) look like any other image, the right way up on every backend, cost
// nothing while they stay the same and are drawn again where they are shown after
// imageChanged(). Needs a GPU and a display.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <cstdio>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include <bgfx/bgfx.h>
#include <fruit/fruit.h>
#include <glm/gtc/constants.hpp>

#include "plum/platform/window_component.hpp"
#include "plum/render/renderer_component.hpp"
#include "test_materials.hpp"
#include "test_windows.hpp"

namespace {

using namespace plum;

constexpr glm::vec4 kRed{1, 0, 0, 1};
constexpr glm::vec4 kGreen{0, 1, 0, 1};
constexpr glm::vec4 kBlue{0, 0, 1, 1};
constexpr glm::vec4 kBlack{0, 0, 0, 1};
constexpr std::uint16_t kSide = 64;

class ExternalImageTest : public ::testing::Test {
 protected:
  using Services = fruit::Injector<IRenderer, IWindow, IWindowSystem>;
  using Draws = std::function<void()>;

  static fruit::Component<IRenderer, IWindow, IWindowSystem> getComponent() {
    return fruit::createComponent()
        .registerProvider([] { return WindowConfig{.title = "external image test", .width = 320, .height = 200, .visible = testing_support::testWindowsShown()}; })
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

  void frame(const Draws& draws) const {
    window->pollEvents();
    renderer->beginFrame(window->framebufferSize(), window->contentScale());
    draws();
    renderer->endFrame();
  }
  // What `surface` shows in the first of the frames with `draws`.
  [[nodiscard]] Screenshot capture(const Draws& draws, SurfaceId surface = kMainSurface) const {
    std::optional<Screenshot> shot;
    for (int i = 0; i < 30 && !shot; ++i) {
      frame([&] {
        if (i == 0) {
          renderer->requestScreenshot([&shot](const Screenshot& s) { shot = s; }, surface);
        }
        draws();
      });
    }
    if (!shot) {
      throw std::runtime_error("no screenshot arrived");
    }
    return *shot;
  }
  [[nodiscard]] int keptOfTen(const Draws& draws) const {
    int kept = 0;
    for (int i = 0; i < 10; ++i) {
      frame(draws);
      kept += renderer->stats().presented ? 0 : 1;
    }
    return kept;
  }
  [[nodiscard]] glm::ivec3 pixel(const Screenshot& shot, glm::vec2 at) const {
    const float scale = window->contentScale();
    const auto x = static_cast<std::size_t>(at.x * scale);
    const auto y = static_cast<std::size_t>(at.y * scale);
    const std::uint8_t* p = &shot.rgba[((y * shot.width) + x) * 4];
    return {p[0], p[1], p[2]};
  }
  static glm::ivec3 rgb(glm::vec4 color) { return glm::ivec3{glm::vec3{color} * 255.0F}; }

  // The program's side: a texture that can be updated, kSide pixels wide and high.
  static bgfx::TextureHandle makeTexture() {
    return bgfx::createTexture2D(kSide, kSide, false, 1, bgfx::TextureFormat::RGBA8, BGFX_SAMPLER_UVW_CLAMP);
  }
  // Its upper and its lower half.
  static void fill(bgfx::TextureHandle texture, glm::vec4 upper, glm::vec4 lower) {
    std::vector<std::uint8_t> pixels;
    for (std::size_t i = 0; i < std::size_t{kSide} * kSide; ++i) {
      const glm::vec4 color = i < std::size_t{kSide} * kSide / 2 ? upper : lower;
      for (int c = 0; c < 4; ++c) {
        pixels.push_back(static_cast<std::uint8_t>(color[c] * 255.0F));
      }
    }
    bgfx::updateTexture2D(texture, 0, 0, 0, 0, kSide, kSide, bgfx::copy(pixels.data(), static_cast<std::uint32_t>(pixels.size())));
  }
  static std::uint32_t rgba(glm::vec4 color) {
    std::uint32_t packed = 0;
    for (int c = 0; c < 4; ++c) {
      packed = (packed << 8U) | static_cast<std::uint32_t>(color[c] * 255.0F);
    }
    return packed;
  }
  // The same in a frame buffer, drawn by the GPU in two views.
  static void fill(bgfx::FrameBufferHandle buffer, ViewRange views, glm::vec4 upper, glm::vec4 lower) {
    for (std::uint16_t half = 0; half < 2; ++half) {
      const auto view = static_cast<bgfx::ViewId>(views.first + half);
      bgfx::setViewFrameBuffer(view, buffer);
      bgfx::setViewRect(view, 0, static_cast<std::uint16_t>(half * kSide / 2), kSide, kSide / 2);
      bgfx::setViewClear(view, BGFX_CLEAR_COLOR, rgba(half == 0 ? upper : lower));
      bgfx::touch(view);
    }
  }
  [[nodiscard]] ImageId wrap(bgfx::TextureHandle texture, bool renderTarget = false) const {
    return renderer->addExternalImage({.texture = texture.idx, .size = {kSide, kSide}, .renderTarget = renderTarget});
  }
  void show(ImageId image, glm::vec2 center = {50, 50}, float rotation = 0) const {
    renderer->drawImage({.image = image, .center = center, .size = {64, 64}, .rotation = rotation, .z = 1});
  }
  void box(glm::vec2 topLeft, glm::vec2 size, glm::vec4 color) const {
    renderer->drawBox({.center = topLeft + (size * 0.5F), .size = size, .color = color});
  }

  std::unique_ptr<Services> services;
  IWindow* window{nullptr};
  IRenderer* renderer{nullptr};
};

TEST_F(ExternalImageTest, ATextureIsShownAndCostsNothingUntilItChanges) {
  const bgfx::TextureHandle texture = makeTexture();
  fill(texture, kRed, kBlue);
  const ImageId image = wrap(texture);
  const Draws draws = [&] {
    box({200, 100}, {40, 40}, kGreen);
    show(image);
    show(image, {150, 50}, glm::pi<float>());  // upside down
  };
  const Screenshot first = capture(draws);
  EXPECT_EQ(pixel(first, {50, 30}), rgb(kRed));
  EXPECT_EQ(pixel(first, {50, 70}), rgb(kBlue));
  EXPECT_EQ(pixel(first, {150, 30}), rgb(kBlue));
  EXPECT_EQ(pixel(first, {150, 70}), rgb(kRed));
  EXPECT_GE(keptOfTen(draws), 8);

  // Changed: both places are drawn again in that frame, the box is not.
  fill(texture, kGreen, kBlack);
  EXPECT_TRUE(renderer->imageChanged(image));
  std::optional<Screenshot> changed;
  frame([&] {
    renderer->requestScreenshot([&](const Screenshot& s) { changed = s; });
    draws();
  });
  EXPECT_TRUE(renderer->stats().presented);
  EXPECT_LT(renderer->stats().redrawnFraction, 0.3F);
  for (int i = 0; i < 30 && !changed; ++i) {
    frame(draws);
  }
  ASSERT_TRUE(changed);
  EXPECT_EQ(pixel(*changed, {50, 30}), rgb(kGreen));
  EXPECT_EQ(pixel(*changed, {50, 70}), rgb(kBlack));
  EXPECT_EQ(pixel(*changed, {150, 30}), rgb(kBlack));
  EXPECT_EQ(pixel(*changed, {220, 120}), rgb(kGreen));
  EXPECT_GE(keptOfTen(draws), 8);
  renderer->removeImage(image);
  frame([] {});
  bgfx::destroy(texture);
}

TEST_F(ExternalImageTest, AFrameBufferStandsTheRightWayUpAndIsDrawnBeforeTheUi) {
  const ViewRange views = renderer->reserveViews(2);
  EXPECT_EQ(views.first, 0);
  EXPECT_EQ(views.count, 2);
  const bgfx::FrameBufferHandle buffer = bgfx::createFrameBuffer(kSide, kSide, bgfx::TextureFormat::RGBA8, BGFX_TEXTURE_RT | BGFX_SAMPLER_UVW_CLAMP);
  const ImageId image = wrap(bgfx::getTexture(buffer), true);
  std::optional<std::pair<glm::vec4, glm::vec4>> next;  // to draw into it: within the frame, see reserveViews()
  const Draws draws = [&] {
    if (next) {
      fill(buffer, views, next->first, next->second);
      renderer->imageChanged(image);
      next.reset();
    }
    show(image);
    renderer->drawImage({.image = image, .center = {150, 50}, .size = {64, 64}, .uv = {0, 0, 1, 0.5F}});  // the upper half
  };
  // Each time the UI has the picture drawn in the same frame, not the last one.
  for (const auto& [upper, lower] : {std::pair{kRed, kBlue}, std::pair{kGreen, kRed}, std::pair{kBlue, kGreen}}) {
    next = {upper, lower};
    const Screenshot shot = capture(draws);
    EXPECT_EQ(pixel(shot, {50, 30}), rgb(upper));
    EXPECT_EQ(pixel(shot, {50, 70}), rgb(lower));
    EXPECT_EQ(pixel(shot, {150, 30}), rgb(upper));
    EXPECT_EQ(pixel(shot, {150, 70}), rgb(upper));
  }
  EXPECT_GE(keptOfTen(draws), 8);
  // Given back: the renderer uses them again.
  EXPECT_EQ(renderer->reserveViews(0).count, 0);
  EXPECT_EQ(pixel(capture(draws), {50, 30}), rgb(kBlue));
  EXPECT_THROW((void)renderer->reserveViews(0xFFFF), std::invalid_argument);
  renderer->removeImage(image);
  frame([] {});
  bgfx::destroy(buffer);
}

// A new size of the window makes bgfx forget the frame buffers of all views, at beginFrame().
TEST_F(ExternalImageTest, AFrameBufferDrawnWhileTheWindowChangesItsSizeIsShown) {
  const ViewRange views = renderer->reserveViews(2);
  const bgfx::FrameBufferHandle buffer = bgfx::createFrameBuffer(kSide, kSide, bgfx::TextureFormat::RGBA8, BGFX_TEXTURE_RT | BGFX_SAMPLER_UVW_CLAMP);
  const ImageId image = wrap(bgfx::getTexture(buffer), true);
  const FramebufferSize whole = window->framebufferSize();
  FramebufferSize size = whole;
  for (const auto& [upper, lower] : {std::pair{kRed, kBlue}, std::pair{kGreen, kRed}}) {
    size.width -= 20;
    window->pollEvents();
    renderer->beginFrame(size, window->contentScale());
    fill(buffer, views, upper, lower);
    renderer->imageChanged(image);
    show(image);
    renderer->endFrame();
    const Screenshot shot = capture([&] { show(image); });
    EXPECT_EQ(pixel(shot, {50, 30}), rgb(upper));
    EXPECT_EQ(pixel(shot, {50, 70}), rgb(lower));
  }
  renderer->removeImage(image);
  frame([] {});
  bgfx::destroy(buffer);
}

TEST_F(ExternalImageTest, AChangeIsSeenInMaterialsTexturesAndOtherWindows) {
  const bgfx::TextureHandle texture = makeTexture();
  const ImageId image = wrap(texture);
  const auto shader = std::ranges::find(test_materials(), std::string_view{"picture"}, &MaterialShader::name);
  ASSERT_NE(shader, test_materials().end());
  const MaterialHandle material = renderer->addMaterial(*shader);
  const TextureSurface inner = renderer->addTextureSurface({64, 64});
  std::unique_ptr<IWindow> second;
  std::optional<SurfaceId> other;
  try {
    second = services->get<IWindowSystem*>()->createWindow({.title = "second", .width = 320, .height = 200, .visible = testing_support::testWindowsShown()});
    other = renderer->addSurface(*second);
  } catch (const std::exception& error) {
    std::printf("[ gpu      ] one window only: %s\n", error.what());
  }
  const Draws draws = [&] {
    renderer->drawMaterial({.material = material, .center = {50, 50}, .size = {64, 64}, .color = {1, 1, 1, 1}, .image = image});
    renderer->drawImage({.image = inner.image, .center = {150, 50}, .size = {64, 64}});
    renderer->beginSurface(inner.surface, {64, 64}, 1.0F);
    show(image, {32, 32});
    if (other) {
      renderer->beginSurface(*other, second->framebufferSize(), second->contentScale());
      show(image);
    }
  };
  for (const glm::vec4 color : {kRed, kGreen, kBlue}) {
    fill(texture, color, color);
    renderer->imageChanged(image);
    const Screenshot shot = capture(draws);
    EXPECT_EQ(pixel(shot, {50, 50}), rgb(color));
    EXPECT_EQ(pixel(shot, {150, 50}), rgb(color));
    if (other) {
      EXPECT_EQ(pixel(capture(draws, *other), {50, 50}), rgb(color));
    }
    EXPECT_GE(keptOfTen(draws), 8);
  }
  if (other) {
    renderer->removeSurface(*other);
  }
  renderer->removeImage(image);
  frame([] {});
  bgfx::destroy(texture);
}

// Uploads wait for a GPU frame: without one bgfx would collect them.
TEST_F(ExternalImageTest, AChangeNobodySeesStillReachesTheGpu) {
  const bgfx::TextureHandle texture = makeTexture();
  const ImageId image = wrap(texture);
  const Draws draws = [&] { box({10, 10}, {40, 40}, kRed); };
  EXPECT_GE(keptOfTen(draws), 7);
  for (int i = 0; i < 5; ++i) {
    fill(texture, kGreen, kGreen);
    EXPECT_TRUE(renderer->imageChanged(image));
    frame(draws);
    EXPECT_TRUE(renderer->stats().presented);
  }
  EXPECT_GE(keptOfTen(draws), 8);
  EXPECT_EQ(pixel(capture([&] { show(image); }), {50, 50}), rgb(kGreen));
  renderer->removeImage(image);
  frame([] {});
  bgfx::destroy(texture);
}

TEST_F(ExternalImageTest, TheTextureStaysTheProgramsWhenTheImageGoes) {
  const bgfx::TextureHandle texture = makeTexture();
  fill(texture, kRed, kRed);
  ImageId image = wrap(texture);
  // Removed in the middle of a frame that shows it: that frame still does.
  std::optional<Screenshot> last;
  frame([&] {
    renderer->requestScreenshot([&](const Screenshot& s) { last = s; });
    show(image);
    EXPECT_TRUE(renderer->removeImage(image));
  });
  const Screenshot after = capture([&] { show(image); });
  ASSERT_TRUE(last);
  EXPECT_EQ(pixel(*last, {50, 50}), rgb(kRed));
  EXPECT_NE(pixel(after, {50, 50}), rgb(kRed));
  EXPECT_FALSE(renderer->imageChanged(image));
  EXPECT_FALSE(renderer->removeImage(image));
  // Still there: another image of it.
  const ImageId old = image;
  image = wrap(texture);
  EXPECT_NE(image, old);
  EXPECT_EQ(pixel(capture([&] { show(image); }), {50, 50}), rgb(kRed));
  renderer->removeImage(image);
  frame([] {});
  bgfx::destroy(texture);
}

TEST_F(ExternalImageTest, RefusesWhatIsNoTextureAndChangesOfOtherImages) {
  EXPECT_THROW((void)renderer->addExternalImage({.texture = kNoHandle, .size = {10, 10}}), std::invalid_argument);
  const bgfx::TextureHandle texture = makeTexture();
  EXPECT_THROW((void)renderer->addExternalImage({.texture = texture.idx, .size = {0, 10}}), std::invalid_argument);
  EXPECT_THROW((void)renderer->addExternalImage({.texture = texture.idx, .size = {10, 1 << 20}}), std::invalid_argument);
  bgfx::destroy(texture);
  const ImageId ordinary = renderer->addImage(makeImage(1, 1, std::vector<std::uint8_t>{255, 0, 0, 255}));
  EXPECT_FALSE(renderer->imageChanged(ordinary));
  EXPECT_FALSE(renderer->imageChanged(renderer->addTextureSurface({8, 8}).image));
  EXPECT_FALSE(renderer->imageChanged(ImageId{12345}));
}

}  // namespace
