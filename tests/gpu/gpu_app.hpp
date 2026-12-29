// SPDX-License-Identifier: MPL-2.0
#pragma once

// The base of GPU tests that run a whole application: the real services, a hidden window, a
// scene root and a UiSystem, frames and screenshots. Without a window system for the UiSystem
// the Inspector is a window in the page, so no visible window opens. Skipped without a GPU or
// a display.

#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <flecs.h>
#include <fruit/fruit.h>
#include <gtest/gtest.h>

#include "plum/assets/font_cache.hpp"
#include "plum/assets/image_cache.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/render/renderer_component.hpp"
#include "test_paths.hpp"

namespace plum::testing_support {

class GpuAppTest : public ::testing::Test {
 protected:
  GpuAppTest(std::string title, int width, int height)
      : config_{.title = std::move(title), .width = width, .height = height, .visible = false} {}

  void SetUp() override {
    try {
      services_ = std::make_unique<Services>(getComponent, &config_);
    } catch (const std::exception& error) {
      GTEST_SKIP() << "no GPU or display: " << error.what();
    }
    window = services_->get<IWindow*>();
    renderer = services_->get<IRenderer*>();
    app_ = std::make_unique<App>();
    ui = &app_->ui;
    registerFontAssets(app_->world, *services_->get<IFontCache*>(), "fonts/Inter-Regular.ttf");
    registerImageAssets(app_->world, *services_->get<IImageCache*>());
    root = app_->world.entity("scene").set<Transform2D>({});
  }

  /// One frame, a sixtieth of a second after the last one. `extra`: drawn after the UI.
  void frame(const PointerState& pointer = {}, const std::function<void()>& extra = {}) {
    seconds_ += 1.0F / 60.0F;
    draw(pointer, extra, {});
  }

  /// What a frame looks like, drawn at the time of the last one until its picture arrives.
  Screenshot capture(const PointerState& pointer = {}, const std::function<void()>& extra = {}) {
    std::optional<Screenshot> shot;
    for (int i = 0; i < 30 && !shot; ++i) {
      draw(pointer, extra, [&] {
        if (i == 0) {
          renderer->requestScreenshot([&shot](const Screenshot& s) { shot = s; });
        }
      });
    }
    if (!shot) {
      throw std::runtime_error("no screenshot arrived");
    }
    return *shot;
  }

  IWindow* window{nullptr};
  IRenderer* renderer{nullptr};
  UiSystem* ui{nullptr};
  flecs::entity root;
  std::vector<InputEvent> events;  // the next frame's
  std::optional<float> contentScale;  // to draw for another screen than the window's

 private:
  using Services = fruit::Injector<IRenderer, IWindow, IWindowSystem, IFontCache, IImageCache>;
  static fruit::Component<IRenderer, IWindow, IWindowSystem, IFontCache, IImageCache> getComponent(WindowConfig* config) {
    return fruit::createComponent()
        .bindInstance(*config)
        .registerProvider([] { return AssetConfig{.root = plum::testing_support::testAssets()}; })
        .install(getWindowComponent)
        .install(getRendererComponent)
        .install(getFontCacheComponent)
        .install(getImageCacheComponent);
  }
  struct App {
    flecs::world world;
    UiSystem ui{world};
  };

  void draw(const PointerState& pointer, const std::function<void()>& extra, const std::function<void()>& beforeEnd) {
    window->pollEvents();
    renderer->beginFrame(window->framebufferSize(), contentScale.value_or(window->contentScale()));
    const std::vector<InputEvent> now = std::exchange(events, {});
    ui->update(root, {.pointer = pointer, .events = now, .seconds = seconds_}, *renderer);
    ui->draw(root, *renderer);
    if (extra) {
      extra();
    }
    if (beforeEnd) {
      beforeEnd();
    }
    renderer->endFrame();
  }

  WindowConfig config_;
  std::unique_ptr<Services> services_;
  std::unique_ptr<App> app_;  // after the services, so it goes first
  float seconds_{0.0F};
};

}  // namespace plum::testing_support
