// SPDX-License-Identifier: MPL-2.0
// PLUM_WINDOW_SYSTEM=wayland with real windows: sizes and scales, owner windows, full screen,
// and that nothing asks GLFW for what Wayland does not tell. Run by tools/wayland-test.sh
// in a compositor without a screen, sway, which its swaymsg asks and tells things. Windows
// are on a Wayland screen once they were drawn into, so there is a renderer.
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <GLFW/glfw3.h>
#include <fruit/fruit.h>

#include "plum/platform/window_component.hpp"
#include "plum/render/renderer_component.hpp"

namespace {

using namespace plum;

using Injector = fruit::Injector<IRenderer, IWindow, IWindowSystem>;

fruit::Component<IRenderer, IWindow, IWindowSystem> getComponent() {
  return fruit::createComponent()
      .registerProvider([] {
        return WindowConfig{.title = "wayland main", .width = 480, .height = 320, .applicationId = "org.example.Wayland"};
      })
      .install(getWindowComponent)
      .install(getRendererComponent);
}

std::string swaymsg(const std::string& arguments) {
  const char* program = std::getenv("PLUM_TEST_SWAYMSG");
  if (program == nullptr) {
    return {};
  }
  std::string output;
  // NOLINTNEXTLINE(cert-env33-c): the script's own program
  FILE* pipe = popen((std::string{program} + " " + arguments).c_str(), "r");
  if (pipe == nullptr) {
    return {};
  }
  std::array<char, 4096> part{};
  while (const std::size_t count = std::fread(part.data(), 1, part.size(), pipe)) {
    output.append(part.data(), count);
  }
  pclose(pipe);
  return output;
}

// A field of a window in sway's tree; empty when there is no such window. The fields sway
// writes before a node's name (`type`) belong to the last one before it, the others to the
// next one after it.
std::string windowField(std::string_view title, std::string_view field, bool beforeName) {
  std::string tree = swaymsg("-r -t get_tree");
  std::erase_if(tree, [](char c) { return c == '\n' || c == ' '; });
  std::string name{title};
  std::erase(name, ' ');
  const std::size_t at = tree.find("\"name\":\"" + name + "\"");
  if (at == std::string::npos) {
    return {};
  }
  const std::string key = "\"" + std::string{field} + "\":";
  const std::size_t found = beforeName ? tree.rfind(key, at) : tree.find(key, at);
  if (found == std::string::npos) {
    return {};
  }
  const std::size_t start = found + key.size();
  std::string value = tree.substr(start, tree.find_first_of(",}", start) - start);
  std::erase(value, '"');
  return value;
}

std::vector<std::string>& glfwErrors() {
  static std::vector<std::string> errors;
  return errors;
}

class WaylandTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_NE(std::getenv("PLUM_TEST_SWAYMSG"), nullptr) << "run by tools/wayland-test.sh";
    swaymsg("output '*' scale 1");
    injector_ = std::make_unique<Injector>(getComponent);
    main = injector_->get<IWindow*>();
    system = injector_->get<IWindowSystem*>();
    renderer = injector_->get<IRenderer*>();
    ASSERT_EQ(glfwGetPlatform(), GLFW_PLATFORM_WAYLAND);
    glfwErrors().clear();
    glfwSetErrorCallback([](int, const char* text) { glfwErrors().emplace_back(text); });
  }
  void TearDown() override {
    if (tool != nullptr) {
      renderer->removeSurface(toolSurface);
      tool.reset();
    }
    EXPECT_EQ(glfwErrors(), std::vector<std::string>{});
    injector_.reset();
  }

  void openTool(const WindowConfig& config) {
    tool = system->createWindow(config);
    ASSERT_NE(tool, nullptr);
    toolSurface = renderer->addSurface(*tool);
  }
  // Always another picture, so that every frame is presented.
  void frame() {
    system->waitEvents(0.005);
    system->pollEvents();
    step_ = step_ > 200.0F ? 0.0F : step_ + 1.0F;
    renderer->beginFrame(main->framebufferSize(), main->contentScale());
    renderer->drawBox({.center = {step_, 60}, .size = {40, 80}, .color = {1, 0, 0, 1}});
    if (tool != nullptr) {
      renderer->beginSurface(toolSurface, tool->framebufferSize(), tool->contentScale());
      renderer->drawBox({.center = {step_, 80}, .size = {20, 100}, .color = {0, 0, 1, 1}});
    }
    renderer->endFrame();
  }
  template <typename F>
  bool framesUntil(const F& done) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds{10};
    while (!done()) {
      if (std::chrono::steady_clock::now() > end) {
        return false;
      }
      frame();
    }
    return true;
  }

  IWindow* main{nullptr};
  IWindowSystem* system{nullptr};
  IRenderer* renderer{nullptr};
  std::unique_ptr<IWindow> tool;
  SurfaceId toolSurface{};

 private:
  std::unique_ptr<Injector> injector_;
  float step_{0.0F};
};

TEST_F(WaylandTest, WindowsHaveNoPlaceAndNothingAsksForIt) {
  EXPECT_TRUE(system->supportsWindows());
  EXPECT_FALSE(system->placesWindows());
  EXPECT_EQ(main->nativeHandle().kind, NativeWindowKind::Wayland);
  EXPECT_NE(main->nativeHandle().window, nullptr);
  EXPECT_NE(main->nativeHandle().display, nullptr);
  openTool({.title = "wayland tool", .width = 200, .height = 160, .position = glm::vec2{300, 200}, .floating = true});
  EXPECT_TRUE(main->isVisible());
  EXPECT_TRUE(tool->isVisible());
  ScreenGuard guard;
  for (int i = 0; i < 10; ++i) {
    frame();
    tool->setScreenPosition({10.0F * static_cast<float>(i), 20});
    EXPECT_EQ(tool->screenPosition(), glm::vec2(0));
    EXPECT_EQ(tool->titleBar(), ScreenRect{});
    EXPECT_FALSE(tool->isHeldByUser());
    tool->moveOntoScreen(system->monitors());
    EXPECT_FALSE(guard.update(*tool, *system));
    EXPECT_EQ(tool->toWindow(tool->toScreen({30, 40})), glm::vec2(30, 40));
    main->setTextInput(TextInputArea{.position = {10, 10}, .size = {1, 20}});
    main->cancelComposition();
    static_cast<void>(system->cursorScreenPosition());
  }
  EXPECT_FALSE(system->monitors().empty());
}

TEST_F(WaylandTest, TheDesktopKnowsTheProgram) {
  EXPECT_TRUE(framesUntil([] { return windowField("wayland main", "app_id", false) == "org.example.Wayland"; }));
}

TEST_F(WaylandTest, TheScaleMayBeAFractionAndChange) {
  openTool({.title = "wayland tool", .width = 200, .height = 160});
  EXPECT_TRUE(framesUntil([&] { return !windowField("wayland tool", "app_id", false).empty(); }));
  ASSERT_EQ(main->contentScale(), 1.0F);
  EXPECT_EQ(main->framebufferSize(), (FramebufferSize{480, 320}));
  swaymsg("output '*' scale 1.5");
  EXPECT_TRUE(framesUntil([&] { return main->contentScale() == 1.5F && tool->contentScale() == 1.5F; }))
      << main->contentScale();
  // The same size in logical pixels.
  EXPECT_EQ(main->framebufferSize(), (FramebufferSize{720, 480}));
  EXPECT_EQ(tool->framebufferSize(), (FramebufferSize{300, 240}));
  swaymsg("output '*' scale 2");
  EXPECT_TRUE(framesUntil([&] { return main->contentScale() == 2.0F && main->framebufferSize() == FramebufferSize{960, 640}; }));
  swaymsg("output '*' scale 1");
  EXPECT_TRUE(framesUntil([&] { return main->contentScale() == 1.0F && main->framebufferSize() == FramebufferSize{480, 320}; }));
}

// sway tiles windows, but not those with an owner.
TEST_F(WaylandTest, OwnerWindowsAreKnownToTheCompositor) {
  EXPECT_TRUE(framesUntil([] { return !windowField("wayland main", "app_id", false).empty(); }));
  openTool({.title = "wayland owned", .width = 200, .height = 160, .owner = main});
  EXPECT_TRUE(framesUntil([] { return windowField("wayland owned", "type", true) == "floating_con"; }))
      << windowField("wayland owned", "type", true);
  renderer->removeSurface(toolSurface);
  tool.reset();
  openTool({.title = "wayland free", .width = 200, .height = 160});
  EXPECT_TRUE(framesUntil([] { return windowField("wayland free", "type", true) == "con"; }))
      << windowField("wayland free", "type", true);
}

TEST_F(WaylandTest, AnOwnerMayGoFirst) {
  std::unique_ptr<IWindow> owner = system->createWindow({.title = "wayland owner", .width = 300, .height = 200});
  openTool({.title = "wayland tool", .width = 200, .height = 160, .owner = owner.get()});
  frame();
  owner.reset();
  for (int i = 0; i < 5; ++i) {
    frame();
  }
  EXPECT_TRUE(framesUntil([] { return !windowField("wayland tool", "app_id", false).empty(); }));
}

// What the compositor had sent a window when it was closed must not reach it any more
// (nix/glfw-wayland-closed-window.patch). The next window gets its memory.
TEST_F(WaylandTest, AClosedWindowGetsNoScaleAnyMore) {
  for (int i = 0; i < 6; ++i) {
    openTool({.title = "wayland tool", .width = 200, .height = 160});
    EXPECT_TRUE(framesUntil([] { return !windowField("wayland tool", "app_id", false).empty(); }));
    swaymsg(i % 2 == 0 ? "output '*' scale 1.5" : "output '*' scale 1");  // not read yet
    renderer->removeSurface(toolSurface);
    tool.reset();
    openTool({.title = "wayland next", .width = 200, .height = 160});
    frame();
    renderer->removeSurface(toolSurface);
    tool.reset();
    frame();
  }
}

TEST_F(WaylandTest, FullScreenAndBack) {
  EXPECT_TRUE(framesUntil([] { return !windowField("wayland main", "app_id", false).empty(); }));
  const std::vector<Monitor> monitors = system->monitors();
  ASSERT_EQ(monitors.size(), 1U);
  const FramebufferSize whole{static_cast<int>(monitors[0].size.x), static_cast<int>(monitors[0].size.y)};
  main->setFullscreen(true);
  EXPECT_TRUE(framesUntil([&] { return main->framebufferSize() == whole; })) << main->framebufferSize().width;
  EXPECT_TRUE(main->isFullscreen());
  EXPECT_EQ(windowField("wayland main", "fullscreen_mode", false), "1");
  main->setFullscreen(false);
  EXPECT_TRUE(framesUntil([&] { return main->framebufferSize() == FramebufferSize{480, 320}; }))
      << main->framebufferSize().width;
  EXPECT_FALSE(main->isFullscreen());
}

std::string messageOfStart() {
  try {
    Injector injector(getComponent);
    injector.get<IWindow*>();
  } catch (const std::exception& error) {
    return error.what();
  }
  return {};
}

TEST(WaylandStartTest, SaysWhyItCannotStart) {
  const std::string display = std::getenv("WAYLAND_DISPLAY") != nullptr ? std::getenv("WAYLAND_DISPLAY") : "";
  setenv("WAYLAND_DISPLAY", "no-such-compositor", 1);
  const std::string message = messageOfStart();
  setenv("WAYLAND_DISPLAY", display.c_str(), 1);
  EXPECT_NE(message.find("PLUM_WINDOW_SYSTEM=wayland"), std::string::npos) << message;
  EXPECT_NE(message.find("no-such-compositor"), std::string::npos) << message;
}

}  // namespace
