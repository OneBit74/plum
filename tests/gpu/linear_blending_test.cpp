// SPDX-License-Identifier: MPL-2.0
// Linear blending (ColorBlending::Linear) through the real renderer: what the window shows is
// compared with colors mixed as light on the CPU. Needs a GPU and a display, like the other
// GPU tests (label "gpu").
#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include <bgfx/bgfx.h>
#include <fruit/fruit.h>

#include "test_windows.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/render/color_blending.hpp"
#include "plum/render/image_data.hpp"
#include "plum/render/path.hpp"
#include "plum/render/renderer_component.hpp"
#include "plum/text/font_face.hpp"
#include "plum/text/slug_font_data.hpp"
#include "plum/text/text_layout.hpp"
#include "test_paths.hpp"

namespace {

using namespace plum;

constexpr glm::vec4 kWhite{1, 1, 1, 1};
constexpr glm::vec4 kBlack{0, 0, 0, 1};

using Services = fruit::Injector<IRenderer, IWindow, IWindowSystem>;

fruit::Component<IRenderer, IWindow, IWindowSystem> getComponent(ColorBlending blending) {
  return fruit::createComponent()
      .registerProvider([] { return WindowConfig{.title = "linear blending test", .width = 320, .height = 240, .visible = testing_support::testWindowsShown()}; })
      .install(getWindowComponent)
      .install(getRendererComponentWith, blending);
}

// `over` drawn over the opaque `under`, mixed as light.
glm::vec3 mixedLight(glm::vec4 over, glm::vec3 under) {
  glm::vec3 result{};
  for (int c = 0; c < 3; ++c) {
    result[c] = linearToSrgb((srgbToLinear(over[c]) * over.a) + (srgbToLinear(under[c]) * (1.0F - over.a)));
  }
  return result;
}

class LinearBlendingTest : public ::testing::Test {
 protected:
  void SetUp() override {
    if (std::getenv("PLUM_COLOR_BLENDING") != nullptr) {
      GTEST_SKIP() << "PLUM_COLOR_BLENDING decides, not the test";
    }
    start(ColorBlending::Linear);
  }

  void start(ColorBlending blending) {
    services.reset();  // one bgfx at a time
    try {
      services = std::make_unique<Services>(getComponent, blending);
    } catch (const std::exception& error) {
      GTEST_SKIP() << "no GPU or display: " << error.what();
    }
    window = services->get<IWindow*>();
    renderer = services->get<IRenderer*>();
    scale = window->contentScale();
    ASSERT_EQ(renderer->stats().blending, blending);
  }

  Screenshot capture(const std::function<void()>& draws, SurfaceId surface = kMainSurface) const {
    std::optional<Screenshot> shot;
    for (int i = 0; i < 30 && !shot; ++i) {
      window->pollEvents();
      renderer->beginFrame(window->framebufferSize(), scale);
      draws();
      if (i == 0) {
        renderer->requestScreenshot([&shot](const Screenshot& s) { shot = s; }, surface);
      }
      renderer->endFrame();
    }
    if (!shot) {
      throw std::runtime_error("no screenshot arrived");
    }
    return *shot;
  }

  void box(glm::vec2 topLeft, glm::vec2 size, glm::vec4 color, float z = 0.0F) const {
    renderer->drawBox({.center = topLeft + (size * 0.5F), .size = size, .color = color, .z = z});
  }
  // Black behind everything.
  void black() const { box({-10, -10}, {400, 300}, kBlack, -10); }

  [[nodiscard]] glm::vec3 pixel(const Screenshot& shot, glm::vec2 at) const {
    const auto x = static_cast<std::size_t>(at.x * scale);
    const auto y = static_cast<std::size_t>(at.y * scale);
    const std::uint8_t* p = &shot.rgba[((y * shot.width) + x) * 4];
    return glm::vec3{p[0], p[1], p[2]} / 255.0F;
  }
  // The color at a point (logical pixels) is `color`, within `off` of 255.
  void expectPixel(const Screenshot& shot, glm::vec2 at, glm::vec3 color, float off = 2.0F) const {
    const glm::vec3 shown = pixel(shot, at);
    for (int c = 0; c < 3; ++c) {
      EXPECT_NEAR(shown[c] * 255.0F, color[c] * 255.0F, off) << "channel " << c << " at " << at.x << ", " << at.y;
    }
  }

  std::unique_ptr<Services> services;
  IWindow* window{nullptr};
  IRenderer* renderer{nullptr};
  float scale{1.0F};
};

TEST_F(LinearBlendingTest, MixesLightAndKeepsOpaqueColors) {
  const std::array<glm::vec4, 6> colors{{{1, 0, 0, 0.5F}, {0, 0, 1, 0.25F}, {1, 1, 1, 0.1F}, {0.2F, 0.6F, 0.4F, 0.75F}, {0, 0, 0, 0.5F}, {0.05F, 0.1F, 0.02F, 0.9F}}};
  const std::array<glm::vec4, 4> grounds{{kBlack, kWhite, {0.8F, 0.3F, 0.1F, 1}, {0.118F, 0.118F, 0.18F, 1}}};
  const auto draws = [&] {
    for (std::size_t g = 0; g < grounds.size(); ++g) {
      box({0, 40.0F * static_cast<float>(g)}, {300, 40}, grounds[g]);
      for (std::size_t i = 0; i < colors.size(); ++i) {
        box({40.0F * static_cast<float>(i), 40.0F * static_cast<float>(g)}, {40, 40}, colors[i], 1);
      }
    }
  };
  for (const bool partial : {true, false}) {
    renderer->setPartialRedraw(partial);
    const Screenshot shot = capture(draws);
    for (std::size_t g = 0; g < grounds.size(); ++g) {
      const float y = 20.0F + (40.0F * static_cast<float>(g));
      expectPixel(shot, {270, y}, grounds[g], 0.51F);  // the very color, not a step off
      for (std::size_t i = 0; i < colors.size(); ++i) {
        SCOPED_TRACE("color " + std::to_string(i) + " on " + std::to_string(g));
        // Alpha has 255 steps, which show more on black: half of one is up to 2 there.
        expectPixel(shot, {20.0F + (40.0F * static_cast<float>(i)), y}, mixedLight(colors[i], grounds[g]), 2.5F);
      }
    }
    expectPixel(shot, {310, 230}, glm::vec3{0x1e, 0x1e, 0x2e} / 255.0F, 0.51F);  // the clear color
  }
}

TEST_F(LinearBlendingTest, EdgesAndBordersCoverLight) {
  const Screenshot shot = capture([&] {
    black();
    // Edges in the middle of a physical pixel: half covered.
    box({20.0F + (0.5F / scale), 20}, {40, 40}, kWhite);
    // Turned by 90 degrees; a border around a fill of another color.
    renderer->drawBox({.center = {120, 40}, .size = {40, 40}, .rotation = 1.5707963F, .color = {0, 0, 1, 1}, .borderWidth = 10, .borderColor = {1, 0, 0, 0.5F}});
  });
  expectPixel(shot, {20.0F + (0.25F / scale), 40}, glm::vec3{linearToSrgb(0.5F)}, 4);
  expectPixel(shot, {40, 40}, kWhite, 0.51F);
  expectPixel(shot, {120, 40}, {0, 0, 1}, 0.51F);
  expectPixel(shot, {105, 40}, mixedLight({1, 0, 0, 0.5F}, glm::vec3{0.0F}));
}

TEST_F(LinearBlendingTest, OpaqueGradientsLookTheSame) {
  // Between two colors lie the same ones as without linear blending; under alpha they mix as light.
  const auto gradient = [&](glm::vec2 topLeft, glm::vec4 from, glm::vec4 to) {
    renderer->drawBox({.center = topLeft + glm::vec2{100, 10}, .size = {200, 20}, .color = from, .cornerColors = std::array<glm::vec4, 4>{from, to, to, from}});
  };
  Path line;
  line.moveTo({10, 100});
  line.lineTo({210, 100});
  const Screenshot shot = capture([&] {
    black();
    gradient({10, 10}, kBlack, kWhite);
    gradient({10, 40}, {1, 0, 0, 1}, {0, 1, 0, 1});
    gradient({10, 70}, {1, 1, 1, 0}, {1, 1, 1, 1});
    renderer->drawPath({.path = &line, .stroke = Stroke{.width = 20, .colors = {{0, {1, 0, 0, 1}}, {1, {0, 0, 1, 1}}}}});
  });
  for (const float t : {0.25F, 0.5F, 0.75F}) {
    const float x = 10.0F + (200.0F * t);
    expectPixel(shot, {x, 20}, glm::vec3{t}, 2);
    expectPixel(shot, {x, 50}, {1.0F - t, t, 0}, 2);
    expectPixel(shot, {x, 80}, glm::vec3{linearToSrgb(t)}, 2);
    expectPixel(shot, {x, 100}, {1.0F - t, 0, t}, 2);
  }
}

TEST_F(LinearBlendingTest, ImagesAreFilteredAsLight) {
  // One texel black, one white, in the atlas and in a texture of its own; and half
  // transparent orange.
  const auto image = [&](std::uint32_t size, const std::function<glm::vec4(std::uint32_t, std::uint32_t)>& color) {
    std::vector<std::uint8_t> pixels;
    for (std::uint32_t y = 0; y < size; ++y) {
      for (std::uint32_t x = 0; x < size; ++x) {
        const glm::vec4 c = color(x, y);
        for (int i = 0; i < 4; ++i) {
          pixels.push_back(static_cast<std::uint8_t>(std::lround(c[i] * 255.0F)));
        }
      }
    }
    return renderer->addImage(makeImage(size, size, pixels));
  };
  const auto checker = [](std::uint32_t x, std::uint32_t y) { return (x + y) % 2 == 0 ? kWhite : kBlack; };
  const glm::vec4 orange{1, 0.5F, 0.1F, 0.5F};
  const ImageId small = image(256, checker);
  const ImageId large = image(1024, checker);
  const ImageId glass = image(64, [&](std::uint32_t, std::uint32_t) { return orange; });
  const Screenshot shot = capture([&] {
    black();
    const float quarter = 0.25F / scale;  // a quarter of its pixels each way: level 2
    renderer->drawImage({.image = small, .center = {40, 40}, .size = glm::vec2{256.0F * quarter}});
    renderer->drawImage({.image = large, .center = {180, 80}, .size = glm::vec2{1024.0F * quarter * 0.5F}});
    renderer->drawImage({.image = glass, .center = {40, 140}, .size = {40, 40}});
    box({70, 120}, {60, 40}, kWhite);
    renderer->drawImage({.image = glass, .center = {100, 140}, .size = {40, 40}, .tint = {1, 1, 1, 0.5F}, .z = 1});
  });
  expectPixel(shot, {40, 40}, glm::vec3{linearToSrgb(0.5F)}, 2);
  expectPixel(shot, {180, 80}, glm::vec3{linearToSrgb(0.5F)}, 2);
  expectPixel(shot, {40, 140}, mixedLight(orange, glm::vec3{0.0F}), 3);
  expectPixel(shot, {100, 140}, mixedLight({glm::vec3{orange}, 0.25F}, glm::vec3{1.0F}), 3);
}

// A texture of the program's own in an sRGB format, as linear blending asks for.
TEST_F(LinearBlendingTest, ExternalImagesKeepTheirColors) {
  const glm::vec4 color{0.8F, 0.4F, 0.2F, 1};
  std::vector<std::uint8_t> pixels;
  for (int i = 0; i < 16 * 4; ++i) {
    pixels.push_back(static_cast<std::uint8_t>(std::lround(color[i % 4] * 255.0F)));
  }
  const bgfx::TextureHandle texture = bgfx::createTexture2D(4, 4, false, 1, bgfx::TextureFormat::RGBA8, BGFX_TEXTURE_SRGB | BGFX_SAMPLER_UVW_CLAMP);
  bgfx::updateTexture2D(texture, 0, 0, 0, 0, 4, 4, bgfx::copy(pixels.data(), static_cast<std::uint32_t>(pixels.size())));
  const ImageId image = renderer->addExternalImage({.texture = texture.idx, .size = {4, 4}});
  const Screenshot shot = capture([&] {
    black();
    renderer->drawImage({.image = image, .center = {40, 40}, .size = {40, 40}});
    renderer->drawImage({.image = image, .center = {100, 40}, .size = {40, 40}, .tint = {1, 1, 1, 0.5F}});
  });
  expectPixel(shot, {40, 40}, glm::vec3{color});
  expectPixel(shot, {100, 40}, mixedLight({glm::vec3{color}, 0.5F}, glm::vec3{0.0F}), 3);
  renderer->removeImage(image);
  (void)capture([&] { black(); });
  bgfx::destroy(texture);
}

TEST_F(LinearBlendingTest, TexturesAndOtherWindowsMixLightToo) {
  IWindowSystem& system = *services->get<IWindowSystem*>();
  const std::unique_ptr<IWindow> tool = system.createWindow({.title = "tool", .width = 200, .height = 160, .visible = testing_support::testWindowsShown()});
  ASSERT_NE(tool, nullptr);
  const SurfaceId second = renderer->addSurface(*tool);
  const auto pixels = static_cast<int>(100.0F * scale);
  const TextureSurface texture = renderer->addTextureSurface({pixels, pixels});
  const glm::vec4 green{0, 1, 0, 0.5F};
  const glm::vec4 red{1, 0, 0, 0.5F};
  const auto draws = [&] {
    box({-10, -10}, {400, 300}, kWhite, -10);
    renderer->drawImage({.image = texture.image, .center = {50, 50}, .size = {100, 100}});
    renderer->beginSurface(texture.surface, {pixels, pixels}, scale);
    box({0, 0}, {60, 100}, green);
    box({40, 0}, {60, 100}, red, 1);
    renderer->beginSurface(second, tool->framebufferSize(), tool->contentScale());
    box({0, 0}, {200, 160}, kWhite);
    box({0, 0}, {60, 100}, green, 1);
  };
  const Screenshot shot = capture(draws);
  const glm::vec3 white{1.0F};
  expectPixel(shot, {20, 50}, mixedLight(green, white), 3);
  expectPixel(shot, {50, 50}, mixedLight(red, mixedLight(green, white)), 3);
  expectPixel(shot, {80, 50}, mixedLight(red, white), 3);
  const Screenshot other = capture(draws, second);
  expectPixel(other, {20, 50}, mixedLight(green, white), 3);
  expectPixel(other, {150, 50}, white, 0.51F);
}

TEST_F(LinearBlendingTest, PartialRedrawsLookLikeFullOnes) {
  const FontId font = renderer->addFont(std::make_shared<SlugFont>(FontFace{plum::testing_support::testAssets() / "fonts/Inter-Regular.ttf"}));
  float x = 0.0F;
  const auto draws = [&] {
    box({20, 20}, {200, 150}, {0.9F, 0.9F, 0.95F, 1});
    renderer->drawBox({.center = {60.0F + x, 90}, .size = {60, 60}, .color = {0, 0, 0, 0.35F}, .z = 1, .cornerRadii = glm::vec4{10}, .blur = 20});
    box({40.0F + x, 60}, {50, 50}, {0.2F, 0.5F, 1, 0.6F}, 2);
    renderer->drawText({.font = font, .utf8 = "Moves " + std::to_string(static_cast<int>(x)), .position = {30, 140}, .size = 14, .color = kBlack, .z = 3});
  };
  for (; x < 60.0F; x += 7.0F) {
    (void)capture(draws);
  }
  const Screenshot partial = capture(draws);
  renderer->setPartialRedraw(true);  // the next frame is drawn whole
  const Screenshot full = capture(draws);
  EXPECT_EQ(partial.rgba, full.rgba);
}

// White on black shows the coverage itself without linear blending, and that much light with
// it; text has less of it by linearBlendingWeight().
TEST_F(LinearBlendingTest, TextStrokesAndFillsCoverLight) {
  Path shape;
  shape.moveTo({150, 100});
  shape.cubicTo({200, 60}, {260, 160}, {290, 90});
  shape.lineTo({220, 180});
  shape.close();
  const auto picture = [&] {
    const FontId font = renderer->addFont(std::make_shared<SlugFont>(FontFace{plum::testing_support::testAssets() / "fonts/Inter-Regular.ttf"}));
    return capture([&, font] {
      black();
      renderer->drawText({.font = font, .utf8 = "Slug", .position = {20, 90}, .size = 40, .color = kWhite});
      renderer->drawPath({.path = &shape, .fill = kWhite});
      renderer->drawPath({.path = &shape, .stroke = Stroke{.width = 3, .color = kWhite}, .transform = glm::mat3{{1, 0, 0}, {0, 1, 0}, {-130, 20, 1}}});
    });
  };
  const Screenshot linear = picture();
  start(ColorBlending::Srgb);
  if (HasFatalFailure() || IsSkipped()) {
    return;
  }
  const Screenshot plain = picture();
  ASSERT_EQ(linear.rgba.size(), plain.rgba.size());
  std::size_t between = 0;
  std::size_t wrong = 0;
  const float weight = linearBlendingWeight(kWhite);
  EXPECT_LT(weight, 0.0F);
  for (std::size_t i = 0; i < plain.rgba.size(); i += 4) {
    float coverage = static_cast<float>(plain.rgba[i]) / 255.0F;
    between += plain.rgba[i] > 0 && plain.rgba[i] < 255 ? 1 : 0;
    const glm::vec2 at = glm::vec2{(i / 4) % plain.width, (i / 4) / plain.width} / scale;
    if (at.x < 130 && at.y < 102) {  // the text
      coverage += weight * coverage * (1.0F - coverage);
    }
    // As light: bytes near black stand for very little of it.
    const float light = srgbToLinear(static_cast<float>(linear.rgba[i]) / 255.0F);
    wrong += std::abs(light - coverage) > 0.012F ? 1 : 0;
  }
  EXPECT_GT(between, 200U);
  EXPECT_EQ(wrong, 0U);
}

}  // namespace
