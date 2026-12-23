// SPDX-License-Identifier: MPL-2.0
// What shown windows keep showing while nothing is drawn into them (kept frames, another
// window presenting), read back from the X server: a screenshot would draw the window. Needs
// an X server whose windows are in nobody's way (tools/check.sh's linux lane).
#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <exception>
#include <memory>
#include <optional>
#include <thread>

#include <fruit/fruit.h>

#include "plum/platform/window_component.hpp"
#include "plum/render/renderer_component.hpp"
#include "window_pixels.hpp"

namespace {

using namespace plum;
using testing_support::windowPixels;

// Also in tools/wayland-test.sh, where the compositor has to be told.
constexpr glm::ivec2 kMainPlace{40, 60};
constexpr glm::ivec2 kToolPlace{640, 60};

fruit::Component<IRenderer, IWindow, IWindowSystem> getComponent() {
  return fruit::createComponent()
      .registerProvider([] {
        return WindowConfig{.title = "main", .width = 480, .height = 320, .position = kMainPlace};
      })
      .install(getWindowComponent)
      .install(getRendererComponent);
}

glm::ivec3 pixelAt(const Screenshot& shot, glm::vec2 at) {
  const std::size_t i = ((static_cast<std::size_t>(at.y) * shot.width) + static_cast<std::size_t>(at.x)) * 4;
  return {shot.rgba[i], shot.rgba[i + 1], shot.rgba[i + 2]};
}

// The channel values that differ; all of them when the sizes do.
std::size_t differences(const Screenshot& a, const Screenshot& b) {
  if (a.width != b.width || a.height != b.height) {
    return a.rgba.size();
  }
  std::size_t count = 0;
  for (std::size_t i = 0; i < a.rgba.size(); ++i) {
    count += a.rgba[i] != b.rgba[i] ? 1U : 0U;
  }
  return count;
}

class WindowContentTest : public ::testing::Test {
 protected:
  void SetUp() override {
    try {
      injector_ = std::make_unique<fruit::Injector<IRenderer, IWindow, IWindowSystem>>(getComponent);
    } catch (const std::exception& error) {
      GTEST_SKIP() << "no GPU or display: " << error.what();
    }
    main = injector_->get<IWindow*>();
    system = injector_->get<IWindowSystem*>();
    renderer = injector_->get<IRenderer*>();
    // Beside the main window: X11 keeps no picture of what another window covers.
    tool = system->createWindow({.title = "tool", .width = 200, .height = 160, .position = kToolPlace});
    ASSERT_NE(tool, nullptr);
    toolSurface = renderer->addSurface(*tool);
    renderer->setPartialRedraw(true);
  }
  void TearDown() override {
    if (tool != nullptr) {
      renderer->removeSurface(toolSurface);
    }
  }

  // One frame: in each window a box that moves with the window's step.
  void frame() {
    system->pollEvents();
    renderer->beginFrame(main->framebufferSize(), 1.0F);
    renderer->drawBox({.center = {240, 60}, .size = {440, 80}, .color = {1, 0, 0, 1}});
    renderer->drawBox({.center = {40 + (20 * mainStep), 200}, .size = {30, 60}, .color = {0, 1, 0, 1}});
    renderer->beginSurface(toolSurface, tool->framebufferSize(), 1.0F);
    renderer->drawBox({.center = {20 + (10 * toolStep), 80}, .size = {20, 100}, .color = {0, 0, 1, 1}});
    renderer->endFrame();
  }
  // Frames until the windows are open and have nothing left to draw.
  bool settle() {
    int kept = 0;
    for (int i = 0; i < 300 && kept < 10; ++i) {
      frame();
      kept = renderer->stats().presented ? 0 : kept + 1;
      std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    return kept >= 10;
  }
  // The window's picture once `at` has `color` (presenting reaches the X server a little
  // later), else as it is after two seconds.
  static std::optional<Screenshot> pictureWith(const IWindow& window, glm::ivec2 place, glm::vec2 at, glm::ivec3 color) {
    std::optional<Screenshot> shot;
    for (int i = 0; i < 200; ++i) {
      shot = windowPixels(window, place);
      if (shot && pixelAt(*shot, at) == color) {
        break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    return shot;
  }
  [[nodiscard]] std::optional<Screenshot> mainPicture() const {
    return pictureWith(*main, kMainPlace, {40 + (20 * mainStep), 200}, {0, 255, 0});
  }
  [[nodiscard]] std::optional<Screenshot> toolPicture() const {
    return pictureWith(*tool, kToolPlace, {20 + (10 * toolStep), 80}, {0, 0, 255});
  }

  IWindow* main{nullptr};
  IWindowSystem* system{nullptr};
  IRenderer* renderer{nullptr};
  std::unique_ptr<IWindow> tool;
  SurfaceId toolSurface{};
  float mainStep{0};
  float toolStep{0};

 private:
  std::unique_ptr<fruit::Injector<IRenderer, IWindow, IWindowSystem>> injector_;
};

TEST_F(WindowContentTest, AWindowKeepsItsPictureWhileAnotherOnePresents) {
  ASSERT_TRUE(settle()) << "unchanged frames are presented again and again";
  const std::optional<Screenshot> mainBefore = mainPicture();
  std::optional<Screenshot> toolBefore = toolPicture();
  ASSERT_TRUE(mainBefore && toolBefore) << "the windows are not shown";
  ASSERT_EQ(pixelAt(*mainBefore, {40, 200}), glm::ivec3(0, 255, 0));
  ASSERT_EQ(pixelAt(*mainBefore, {240, 60}), glm::ivec3(255, 0, 0));
  ASSERT_EQ(pixelAt(*toolBefore, {20, 80}), glm::ivec3(0, 0, 255));

  // Only the tool window changes, several times: more often than a swap chain has pictures.
  for (int i = 1; i <= 8; ++i) {
    toolStep = static_cast<float>(i);
    frame();
    EXPECT_TRUE(renderer->stats().presented);
    toolBefore = toolPicture();
    ASSERT_TRUE(toolBefore);
    EXPECT_EQ(pixelAt(*toolBefore, {20 + (10 * i), 80}), glm::ivec3(0, 0, 255)) << "tool window, change " << i;
    const std::optional<Screenshot> now = windowPixels(*main, kMainPlace);
    ASSERT_TRUE(now);
    EXPECT_EQ(differences(*now, *mainBefore), 0U) << "the main window changed with the tool window's change " << i;
  }
  // Only the main window changes.
  std::optional<Screenshot> mainNow;
  for (int i = 1; i <= 8; ++i) {
    mainStep = static_cast<float>(i);
    frame();
    mainNow = mainPicture();
    ASSERT_TRUE(mainNow);
    EXPECT_EQ(pixelAt(*mainNow, {40 + (20 * i), 200}), glm::ivec3(0, 255, 0)) << "main window, change " << i;
    const std::optional<Screenshot> now = windowPixels(*tool, kToolPlace);
    ASSERT_TRUE(now);
    EXPECT_EQ(differences(*now, *toolBefore), 0U) << "the tool window changed with the main window's change " << i;
  }
  // Nothing changes: no window is drawn into, both keep their pictures.
  for (int i = 0; i < 60; ++i) {
    frame();
    EXPECT_FALSE(renderer->stats().presented);
  }
  EXPECT_EQ(differences(*windowPixels(*main, kMainPlace), *mainNow), 0U);
  EXPECT_EQ(differences(*windowPixels(*tool, kToolPlace), *toolBefore), 0U);

  // What the X server shows after all those partly drawn frames is the frame.
  std::optional<Screenshot> mainShot;
  std::optional<Screenshot> toolShot;
  renderer->requestScreenshot([&](const Screenshot& s) { mainShot = s; }, kMainSurface);
  renderer->requestScreenshot([&](const Screenshot& s) { toolShot = s; }, toolSurface);
  for (int i = 0; i < 30 && (!mainShot || !toolShot); ++i) {
    frame();
  }
  ASSERT_TRUE(mainShot && toolShot);
  EXPECT_EQ(differences(*mainShot, *mainNow), 0U);
  EXPECT_EQ(differences(*toolShot, *toolBefore), 0U);
}

}  // namespace
