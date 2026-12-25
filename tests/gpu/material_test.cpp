// SPDX-License-Identifier: MPL-2.0
// Materials (IRenderer::addMaterial) through the real renderer: what their shaders return is
// compared with values computed here, and their outline, clips, images and blending with those
// of boxes and images. Shaders: materials/*.sc. Needs a GPU and a display.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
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
#include <string_view>
#include <vector>

#include <fruit/fruit.h>

#include "test_windows.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/render/color_blending.hpp"
#include "plum/render/image_data.hpp"
#include "plum/render/material.hpp"
#include "plum/render/renderer_component.hpp"
#include "test_materials.hpp"

namespace {

using namespace plum;

constexpr glm::vec4 kGround{0.2F, 0.3F, 0.25F, 1};
constexpr int kWidth = 320;
constexpr int kHeight = 200;

// Both ways of mixing colors: a shader returns the same values for either.
class GpuMaterialTest : public ::testing::TestWithParam<ColorBlending> {
 protected:
  using Services = fruit::Injector<IRenderer, IWindow, IWindowSystem>;
  using Draws = std::function<void()>;

  static fruit::Component<IRenderer, IWindow, IWindowSystem> getComponent(ColorBlending blending) {
    return fruit::createComponent()
        .registerProvider([] { return WindowConfig{.title = "material test", .width = kWidth, .height = kHeight, .visible = testing_support::testWindowsShown()}; })
        .install(getWindowComponent)
        .install(getRendererComponentWith, blending);
  }

  void SetUp() override {
    if (std::getenv("PLUM_COLOR_BLENDING") != nullptr) {
      GTEST_SKIP() << "PLUM_COLOR_BLENDING decides, not the test";
    }
    try {
      services = std::make_unique<Services>(getComponent, GetParam());
    } catch (const std::exception& error) {
      GTEST_SKIP() << "no GPU or display: " << error.what();
    }
    window = services->get<IWindow*>();
    renderer = services->get<IRenderer*>();
    renderer->setPartialRedraw(true);
    scale = window->contentScale();
  }

  [[nodiscard]] MaterialHandle add(std::string_view name) const { return renderer->addMaterial(shader(name)); }
  static const MaterialShader& shader(std::string_view name) {
    const auto found = std::ranges::find(test_materials(), name, &MaterialShader::name);
    if (found == test_materials().end()) {
      throw std::runtime_error("no test shader " + std::string{name});
    }
    return *found;
  }

  void frame(const Draws& draws) const {
    window->pollEvents();
    renderer->beginFrame(window->framebufferSize(), scale);
    renderer->drawBox({.center = {160, 100}, .size = {400, 300}, .color = kGround, .z = -10});
    draws();
    renderer->endFrame();
  }
  [[nodiscard]] Screenshot capture(const Draws& draws) const {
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

  [[nodiscard]] glm::vec3 pixel(const Screenshot& shot, glm::vec2 at) const {
    const auto x = static_cast<std::size_t>(at.x * scale);
    const auto y = static_cast<std::size_t>(at.y * scale);
    const std::uint8_t* p = &shot.rgba[((y * shot.width) + x) * 4];
    return glm::vec3{p[0], p[1], p[2]};
  }
  // Where the middle of the pixel at `at` is, in logical pixels.
  [[nodiscard]] glm::vec2 middleOfPixel(glm::vec2 at) const { return (glm::floor(at * scale) + 0.5F) / scale; }
  void expectPixel(const Screenshot& shot, glm::vec2 at, glm::vec3 color, float off = 1.5F) const {
    const glm::vec3 shown = pixel(shot, at);
    for (int c = 0; c < 3; ++c) {
      EXPECT_NEAR(shown[c], color[c] * 255.0F, off) << "channel " << c << " at " << at.x << ", " << at.y;
    }
  }
  // `over` over the ground, as the renderer mixes.
  static glm::vec3 overGround(glm::vec4 over) {
    glm::vec3 result{};
    for (int c = 0; c < 3; ++c) {
      result[c] = GetParam() == ColorBlending::Linear
                      ? linearToSrgb((srgbToLinear(over[c]) * over.a) + (srgbToLinear(kGround[c]) * (1.0F - over.a)))
                      : (over[c] * over.a) + (kGround[c] * (1.0F - over.a));
    }
    return result;
  }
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

  std::unique_ptr<Services> services;
  IWindow* window{nullptr};
  IRenderer* renderer{nullptr};
  float scale{1.0F};
};

INSTANTIATE_TEST_SUITE_P(Blending, GpuMaterialTest, ::testing::Values(ColorBlending::Srgb, ColorBlending::Linear),
                         [](const auto& given) { return given.param == ColorBlending::Linear ? "Linear" : "Srgb"; });

TEST_P(GpuMaterialTest, ShowsWhatTheShaderReturns) {
  const MaterialHandle mixture = add("mixture");
  const glm::vec4 left{0.9F, 0.1F, 0.05F, 1};
  const glm::vec4 right{0.1F, 0.8F, 0.3F, 0.5F};
  const glm::vec4 added{0, 0.1F, 0, 0};
  const float down = 0.5F;
  const Screenshot shot = capture([&] {
    renderer->drawMaterial({.material = mixture, .center = {100, 60}, .size = {160, 80}, .parameters = {left, right, {down, 0, 0, 0}, added}});
    // More than all and less than nothing: clamped before it is mixed.
    renderer->drawMaterial({.material = mixture, .center = {250, 60}, .size = {40, 40}, .parameters = {{{3, -2, 0.5F, 7}, {3, -2, 0.5F, 7}}}});
  });
  for (const glm::vec2 at : {glm::vec2{25, 25}, {60, 90}, {100, 60}, {140, 30}, {175, 95}}) {
    const glm::vec2 uv = (middleOfPixel(at) - glm::vec2{20, 20}) / glm::vec2{160, 80};
    glm::vec4 expected = glm::mix(left, right, uv.x);
    expected.b += uv.y * down;
    expectPixel(shot, at, overGround(expected + added));
  }
  expectPixel(shot, {250, 60}, {1, 0, 0.5F}, 0.51F);
  expectPixel(shot, {300, 150}, kGround, 0.51F);
}

// A shader that returns the element's color looks as a box of that color, whatever turns, rounds
// and clips it.
TEST_P(GpuMaterialTest, OutlineClipsAndBlendingAreThoseOfBoxes) {
  const MaterialHandle tint = add("tint");
  const auto scene = [&](bool material) {
    return [this, material, tint] {
      const auto put = [&](const Box& box) {
        if (material) {
          renderer->drawMaterial({.material = tint, .center = box.center, .size = box.size, .rotation = box.rotation, .color = box.color, .cornerRadii = box.cornerRadii, .layer = box.layer, .z = box.z, .transform = box.transform, .clip = box.clip, .clipId = box.clipId});
        } else {
          renderer->drawBox(box);
        }
      };
      put({.center = {60, 50}, .size = {80, 50}, .rotation = 0.3F, .color = {0.9F, 0.4F, 0.2F, 0.7F}, .cornerRadii = glm::vec4{4, 12, 25, 0}});
      put({.center = {150, 50.3F}, .size = {60.5F, 40}, .color = {0.2F, 0.4F, 0.9F, 1}, .cornerRadii = glm::vec4{20}});
      const ClipId turned = renderer->addClip({.rect = {{190, 10}, {310, 110}}, .shape = ClipShape{.toLocal = glm::inverse(affine2D({250, 60}, 0.5F)), .halfSize = {40, 30}, .radii = glm::vec4{12}}});
      put({.center = {250, 60}, .size = {90, 70}, .color = {0.8F, 0.8F, 0.2F, 0.4F}, .clipId = turned});
      put({.center = {0, 0}, .size = {40, 20}, .color = {1, 1, 1, 0.3F}, .z = 1, .transform = affine2D({80, 150}, -0.4F, {2, 1.5F}), .cornerRadii = glm::vec4{8}});
      put({.center = {220, 150}, .size = {80, 60}, .color = {0.6F, 0.1F, 0.5F, 1}, .clip = ClipRect{{200, 130}, {240, 170}}});
    };
  };
  const Screenshot boxes = capture(scene(false));
  renderer->setPartialRedraw(true);
  const Screenshot materials = capture(scene(true));
  const int error = maxError(boxes, materials);
  std::printf("[ gpu      ] materials against boxes: max error %d\n", error);
  // Colors go to the shader unmixed instead of multiplied by alpha in 8 bits.
  EXPECT_LE(error, 3);
  EXPECT_NE(pixel(materials, {60, 50}), pixel(materials, {300, 190}));
}

TEST_P(GpuMaterialTest, GivesPositionSizeAndDistanceInTheElementsOwnUnits) {
  const MaterialHandle ruler = add("ruler");
  const glm::mat3 placed = affine2D({160, 100}, 0.7F, {2, 2});
  const Screenshot shot = capture([&] {
    renderer->drawMaterial({.material = ruler, .center = {0, 0}, .size = {80, 40}, .parameters = {{{100, 50, 40, 0}}}, .transform = placed});
  });
  for (const glm::vec2 local : {glm::vec2{-30, -10}, {-35, 15}, {0, 0}, {20, -14}, {36, 12}}) {
    const glm::vec2 at = transformPoint(placed, local);
    const glm::vec2 inside = transformPoint(glm::inverse(placed), middleOfPixel(at));
    const glm::vec2 position = inside + glm::vec2{40, 20};
    const float toEdge = std::min(40 - std::abs(inside.x), 20 - std::abs(inside.y));
    expectPixel(shot, at, {position.x / 100, position.y / 50, toEdge / 40});
  }
}

TEST_P(GpuMaterialTest, AnImageLooksAsDrawnByItself) {
  // Not square and half transparent, so that a mirrored or badly mixed one shows; one in the
  // atlas, one with a texture of its own.
  const auto picture = [](std::uint32_t width, std::uint32_t height) {
    std::vector<std::uint8_t> rgba;
    for (std::uint32_t y = 0; y < height; ++y) {
      for (std::uint32_t x = 0; x < width; ++x) {
        rgba.insert(rgba.end(), {static_cast<std::uint8_t>(255 * x / width), static_cast<std::uint8_t>(255 * y / height), 60,
                                 static_cast<std::uint8_t>(x < width / 2 ? 255 : 128)});
      }
    }
    return makeImage(width, height, rgba);
  };
  const MaterialHandle material = add("picture");
  const std::array<ImageId, 2> images{renderer->addImage(picture(40, 24)), renderer->addImage(picture(1400, 1100))};
  const TextureSurface texture = renderer->addTextureSurface({80, 48});
  const auto scene = [&](bool byMaterial) {
    return [&, byMaterial] {
      renderer->beginSurface(texture.surface, {80, 48}, 1.0F);
      renderer->drawBox({.center = {20, 12}, .size = {40, 24}, .color = {1, 0.2F, 0, 1}});
      renderer->beginSurface(kMainSurface, window->framebufferSize(), scale);
      float y = 30;
      for (const ImageId image : {images[0], images[1], texture.image}) {
        const glm::vec2 size{80, 48};
        if (byMaterial) {
          renderer->drawMaterial({.material = material, .center = {60, y}, .size = size, .rotation = 0.1F, .color = {1, 1, 1, 0.8F}, .image = image});
        } else {
          renderer->drawImage({.image = image, .center = {60, y}, .size = size, .rotation = 0.1F, .tint = {1, 1, 1, 0.8F}});
        }
        y += 60;
      }
    };
  };
  const Screenshot plain = capture(scene(false));
  renderer->setPartialRedraw(true);
  const Screenshot shaded = capture(scene(true));
  // Inside: the outlines are drawn differently (images have hard edges).
  for (float y : {30.0F, 90.0F, 150.0F}) {
    for (const glm::vec2 off : {glm::vec2{-30, -15}, {-30, 15}, {-10, 0}, {10, 5}, {30, -15}, {30, 15}}) {
      const glm::vec2 at = glm::vec2{60, y} + off;
      expectPixel(shaded, at, pixel(plain, at) / 255.0F, 3.0F);
    }
  }
  EXPECT_NE(pixel(shaded, {30, 135}), pixel(shaded, {30, 165}));

  // Moved: beyond the edge the edge goes on, not what else is in the atlas. No image: white.
  const Screenshot moved = capture([&] {
    renderer->drawMaterial({.material = material, .center = {60, 30}, .size = {80, 48}, .parameters = {{{-2, 0, 0, 0}}}, .image = images[0]});
    renderer->drawMaterial({.material = material, .center = {160, 30}, .size = {80, 48}, .color = {0.5F, 1, 1, 1}});
  });
  expectPixel(moved, {90, 30}, {0, pixel(moved, {90, 30}).g / 255.0F, 60.0F / 255.0F}, 2.0F);
  expectPixel(moved, {160, 30}, {0.5F, 1, 1}, 1.0F);
}

TEST_P(GpuMaterialTest, TheTimeMovesOnlyMaterialsThatUseIt) {
  const MaterialHandle clock = add("clock");
  const MaterialHandle tint = add("tint");
  float time = 2.0F;
  const Draws moving = [&] { renderer->drawMaterial({.material = clock, .center = {60, 50}, .size = {60, 60}, .time = time}); };
  expectPixel(capture(moving), {60, 50}, {0.2F, 0.25F, 0});
  time = kMaterialTimePeriod + 6.0F;
  expectPixel(capture(moving), {60, 50}, {0.6F, 0.25F, 0});

  // Another time redraws the element's place, and nothing at all when the shader ignores it.
  time = 3.0F;
  frame(moving);
  time = 4.0F;
  frame(moving);
  EXPECT_TRUE(renderer->stats().presented);
  EXPECT_LT(renderer->stats().redrawnFraction, 0.1F);
  EXPECT_EQ(renderer->stats().drawCalls, 2U);  // the ground there, the material
  const Draws still = [&] { renderer->drawMaterial({.material = tint, .center = {60, 50}, .size = {60, 60}, .time = time}); };
  frame(still);
  for (int i = 0; i < 5; ++i) {
    time += 1.0F;
    frame(still);
    EXPECT_FALSE(renderer->stats().presented);
  }
}

TEST_P(GpuMaterialTest, MissingAndRemovedOnesShowACheckerboard) {
  const MaterialHandle removed = add("tint");
  EXPECT_TRUE(renderer->removeMaterial(removed));
  EXPECT_FALSE(renderer->removeMaterial(removed));
  EXPECT_FALSE(renderer->removeMaterial({}));
  const auto checkered = [&](MaterialHandle material) {
    const Screenshot shot = capture([&] { renderer->drawMaterial({.material = material, .center = {60, 50}, .size = {40, 40}}); });
    expectPixel(shot, {42, 32}, {1, 0, 1}, 0.51F);
    expectPixel(shot, {46, 32}, {0, 0, 0}, 0.51F);
    expectPixel(shot, {42, 36}, {0, 0, 0}, 0.51F);
    expectPixel(shot, {46, 36}, {1, 0, 1}, 0.51F);
  };
  ::testing::internal::CaptureStderr();
  checkered({});
  EXPECT_EQ(::testing::internal::GetCapturedStderr(), "");  // whoever made the empty one said why
  ::testing::internal::CaptureStderr();
  checkered(removed);
  const std::string log = ::testing::internal::GetCapturedStderr();
  EXPECT_THAT(log, ::testing::HasSubstr("removed material"));
  EXPECT_EQ(log.find("material"), log.rfind("material"));  // once in all those frames

  // A new one does not take the removed one's place.
  EXPECT_NE(add("tint"), removed);
}

TEST_P(GpuMaterialTest, RemovedInTheMiddleOfAFrameItIsStillDrawnInIt) {
  const MaterialHandle tint = add("tint");
  std::optional<Screenshot> shot;
  frame([&] {
    renderer->requestScreenshot([&shot](const Screenshot& s) { shot = s; });
    renderer->drawMaterial({.material = tint, .center = {60, 50}, .size = {40, 40}, .color = {1, 0, 0, 1}});
    renderer->removeMaterial(tint);
  });
  for (int i = 0; i < 30 && !shot; ++i) {
    frame([] {});
  }
  ASSERT_TRUE(shot);
  expectPixel(*shot, {60, 50}, {1, 0, 0}, 0.51F);
}

TEST_P(GpuMaterialTest, OneWithoutCodeForTheBackendIsRefusedByName) {
  try {
    (void)renderer->addMaterial({.name = "nowhere"});
    FAIL() << "accepted";
  } catch (const std::runtime_error& error) {
    EXPECT_THAT(error.what(), ::testing::HasSubstr("\"nowhere\""));
  }
}

// Between boxes, in a changing scene: partial redraws show what full ones do; and in a second
// window and a texture the same as in the first.
TEST_P(GpuMaterialTest, PartialRedrawsWindowsAndTexturesShowTheSame) {
  const MaterialHandle mixture = add("mixture");
  const MaterialHandle clock = add("clock");
  const auto scene = [&](int n) {
    const float t = static_cast<float>(n);
    renderer->drawBox({.center = {160, 100}, .size = {320, 200}, .color = kGround, .z = -10});
    renderer->drawBox({.center = {60.0F + (10.0F * t), 60}, .size = {40, 40}, .color = {1, 1, 1, 1}});
    renderer->drawMaterial({.material = mixture, .center = {100, 60}, .size = {100, 60}, .rotation = 0.2F, .cornerRadii = glm::vec4{15}, .parameters = {{{1, 0, 0, 0.5F}, {0, 0.5F, 1, 0.8F}, {0.1F * t, 0, 0, 0}}}});
    renderer->drawBox({.center = {100, 60}, .size = {20, 20}, .color = {0, 0, 0, 0.5F}});
    renderer->drawMaterial({.material = clock, .center = {230.0F, 120.0F + (3.0F * t)}, .size = {50, 50}, .cornerRadii = glm::vec4{25}, .time = t});
  };
  for (int n = 0; n < 6; ++n) {
    frame([&] { scene(n); });
  }
  const Screenshot partly = capture([&] { scene(6); });
  renderer->setPartialRedraw(false);
  const Screenshot wholly = capture([&] { scene(6); });
  // One step of 255: Mesa's software OpenGL on x86_64 rounds a blended pixel differently in a
  // part of the window than in all of it. What a frame before left is far more.
  EXPECT_LE(maxError(partly, wholly), 1);
  EXPECT_GT(maxError(wholly, capture([&] { scene(5); })), 20);

  renderer->setPartialRedraw(true);
  const TextureSurface texture = renderer->addTextureSurface(window->framebufferSize());
  const Screenshot through = capture([&] {
    renderer->drawImage({.image = texture.image, .center = {160, 100}, .size = {320, 200}});
    renderer->beginSurface(texture.surface, window->framebufferSize(), scale);
    scene(6);
  });
  EXPECT_LE(maxError(through, wholly), 1);

  IWindowSystem& system = *services->get<IWindowSystem*>();
  const std::unique_ptr<IWindow> second = system.createWindow({.title = "material test 2", .width = kWidth, .height = kHeight, .visible = testing_support::testWindowsShown()});
  const SurfaceId surface = renderer->addSurface(*second);
  std::optional<Screenshot> other;
  for (int i = 0; i < 30 && !other; ++i) {
    frame([&] {
      renderer->beginSurface(surface, second->framebufferSize(), second->contentScale());
      if (i == 0) {
        renderer->requestScreenshot([&other](const Screenshot& s) { other = s; }, surface);
      }
      scene(6);
    });
  }
  ASSERT_TRUE(other);
  if (second->framebufferSize() == window->framebufferSize()) {
    EXPECT_LE(maxError(*other, wholly), 1);
  }
  renderer->removeSurface(surface);
}

}  // namespace
