// SPDX-License-Identifier: MPL-2.0
#pragma once

// The base of GPU tests that draw with the real renderer into a window of their own, without a
// UiSystem (GpuAppTest has one): frames, screenshots and their pixels. Skipped without a GPU or
// a display.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <functional>
#include <memory>
#include <string>
#include <utility>

#include <fruit/fruit.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "capture.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/render/color_blending.hpp"
#include "plum/render/renderer_component.hpp"
#include "test_windows.hpp"

namespace plum::testing_support {

class RendererTest : public ::testing::Test {
 protected:
  using Services = fruit::Injector<IRenderer, IWindow, IWindowSystem>;
  using Draws = std::function<void()>;

  explicit RendererTest(WindowConfig config, ColorBlending blending = kDefaultColorBlending)
      : config_(std::move(config)), blending_(blending) {}
  /// A window that is in nobody's way.
  static WindowConfig testWindow(std::string title, int width, int height) {
    return {.title = std::move(title), .width = width, .height = height, .visible = testWindowsShown()};
  }

  void SetUp() override { start(blending_); }

  /// Anew with other blending; the handles of before are gone.
  void start(ColorBlending blending) {
    services.reset();  // one bgfx at a time
    try {
      services = makeServices(blending);
    } catch (const std::exception& error) {
      GTEST_SKIP() << "no GPU or display: " << error.what();
    }
    window = services->get<IWindow*>();
    renderer = services->get<IRenderer*>();
    renderer->setPartialRedraw(true);
    scale = window->contentScale();
  }
  /// Throws when there is no window or no GPU.
  std::unique_ptr<Services> makeServices(ColorBlending blending) {
    return std::make_unique<Services>(getComponent, &config_, blending);
  }

  /// A frame with `draws` into the main window; they may begin other surfaces.
  virtual void frame(const Draws& draws) const {
    window->pollEvents();
    renderer->beginFrame(window->framebufferSize(), scale);
    draws();
    renderer->endFrame();
  }
  /// What `surface` shows in the first of the frames with `draws`.
  [[nodiscard]] Screenshot capture(const Draws& draws, SurfaceId surface = kMainSurface) const {
    const auto drawn = [&](const Draws& beforeEnd) {
      frame([&] {
        draws();
        beforeEnd();
      });
    };
    return captureFirst(*renderer, drawn, surface);
  }
  /// How many of ten frames with `draws` reached neither the window nor the GPU.
  [[nodiscard]] int keptOfTen(const Draws& draws) const {
    int kept = 0;
    for (int i = 0; i < 10; ++i) {
      frame(draws);
      kept += renderer->stats().presented ? 0 : 1;
    }
    return kept;
  }

  /// The color at a point (logical pixels), 0 to 255.
  [[nodiscard]] glm::ivec3 pixel(const Screenshot& shot, glm::vec2 at) const {
    const auto x = static_cast<std::size_t>(at.x * scale);
    const auto y = static_cast<std::size_t>(at.y * scale);
    const std::uint8_t* p = &shot.rgba[((y * shot.width) + x) * 4];
    return {p[0], p[1], p[2]};
  }
  static glm::ivec3 rgb(glm::vec4 color) { return glm::ivec3{glm::vec3{color} * 255.0F}; }
  /// The largest difference of a channel; 256 for pictures of different sizes.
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

  void box(glm::vec2 topLeft, glm::vec2 size, glm::vec4 color, float z = 0.0F) const {
    renderer->drawBox({.center = topLeft + (size * 0.5F), .size = size, .color = color, .z = z});
  }

  std::unique_ptr<Services> services;
  IWindow* window{nullptr};
  IRenderer* renderer{nullptr};
  float scale{1.0F};  // what frames are drawn with

 private:
  static fruit::Component<IRenderer, IWindow, IWindowSystem> getComponent(WindowConfig* config, ColorBlending blending) {
    return fruit::createComponent()
        .bindInstance(*config)
        .install(getWindowComponent)
        .install(getRendererComponentWith, blending);
  }

  WindowConfig config_;
  ColorBlending blending_;
};

}  // namespace plum::testing_support
