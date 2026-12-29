// SPDX-License-Identifier: MPL-2.0
// PLUM_WINDOW_SYSTEM=wayland with real windows: sizes and scales, owner windows, full screen,
// and that nothing asks GLFW for what Wayland does not tell. Run by tools/wayland-test.sh
// in a compositor without a screen, sway, which its swaymsg asks and tells things. Windows
// are on a Wayland screen once they were drawn into, so there is a renderer.
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <GLFW/glfw3.h>
#include <fruit/fruit.h>

#include "plum/app/application.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/render/renderer_component.hpp"
#include "window_pixels.hpp"

namespace {

using namespace plum;
using testing_support::windowPixels;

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

// Ends the program when it is not gone after `seconds`: a program that waits for a window
// nobody sees waits for ever.
class Watchdog {
 public:
  explicit Watchdog(int seconds)
      : thread_([this, seconds] {
          std::unique_lock lock{mutex_};
          if (!done_.wait_for(lock, std::chrono::seconds{seconds}, [this] { return over_; })) {
            std::fprintf(stderr, "[  FAILED  ] the program stands still: it waits for a window that is not shown\n");
            std::_Exit(1);
          }
        }) {}
  Watchdog(const Watchdog&) = delete;
  Watchdog& operator=(const Watchdog&) = delete;
  ~Watchdog() {
    {
      const std::scoped_lock lock{mutex_};
      over_ = true;
    }
    done_.notify_one();
    thread_.join();
  }

 private:
  std::mutex mutex_;
  std::condition_variable done_;
  bool over_{false};
  std::thread thread_;
};

// What sway does with the window of this title.
void tell(std::string_view title, std::string_view command) {
  swaymsg("'[title=\"^" + std::string{title} + "$\"] " + std::string{command} + "'");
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
  // A frame with the whole main window in one color, and the other one in another.
  void colorFrame(glm::vec3 mainColor, glm::vec3 toolColor) {
    system->waitEvents(0.005);
    system->pollEvents();
    renderer->beginFrame(main->framebufferSize(), main->contentScale());
    renderer->drawBox({.center = {240, 160}, .size = {500, 340}, .color = {mainColor, 1}});
    if (tool != nullptr) {
      renderer->beginSurface(toolSurface, tool->framebufferSize(), tool->contentScale());
      renderer->drawBox({.center = {100, 80}, .size = {220, 180}, .color = {toolColor, 1}});
    }
    renderer->endFrame();
  }
  // Whether the compositor shows this color in the middle of the window, soon.
  static bool shows(const IWindow& window, glm::ivec2 place, glm::ivec3 color) {
    for (int i = 0; i < 100; ++i) {
      if (const std::optional<Screenshot> shot = windowPixels(window, place)) {
        const std::size_t at = ((std::size_t{shot->height / 2} * shot->width) + (shot->width / 2)) * 4;
        if (glm::ivec3{shot->rgba[at], shot->rgba[at + 1], shot->rgba[at + 2]} == color) {
          return true;
        }
      }
      std::this_thread::sleep_for(std::chrono::milliseconds{20});
    }
    return false;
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

constexpr glm::ivec2 kMainPlace{40, 60};
constexpr glm::ivec2 kToolPlace{640, 60};  // the script's rule for "wayland tool"
constexpr glm::vec3 kRed{1, 0, 0};
constexpr glm::vec3 kGreen{0, 1, 0};
constexpr glm::vec3 kBlue{0, 0, 1};

// A window on another workspace is not shown, as a minimized or a covered one: the compositor
// asks for no more pictures of it.
TEST_F(WaylandTest, AHiddenWindowDoesNotStopTheProgram) {
  const Watchdog watchdog{60};
  EXPECT_TRUE(framesUntil([] { return !windowField("wayland main", "app_id", false).empty(); }));
  tell("wayland main", "move container to workspace elsewhere");
  for (int i = 0; i < 60; ++i) {
    colorFrame(i % 2 == 0 ? kRed : kBlue, kBlue);
  }
  colorFrame(kGreen, kBlue);
  tell("wayland main", "move container to workspace 1");
  tell("wayland main", "move absolute position 40 60");
  for (int i = 0; i < 5; ++i) {
    colorFrame(kGreen, kBlue);
  }
  EXPECT_TRUE(shows(*main, kMainPlace, {0, 255, 0}));
}

TEST_F(WaylandTest, AHiddenWindowDoesNotStopTheOthers) {
  const Watchdog watchdog{60};
  openTool({.title = "wayland tool", .width = 200, .height = 160});
  EXPECT_TRUE(framesUntil([] { return !windowField("wayland tool", "app_id", false).empty(); }));
  for (const bool hideMain : {true, false}) {
    const std::string hidden = hideMain ? "wayland main" : "wayland tool";
    tell(hidden, "move container to workspace elsewhere");
    for (int i = 0; i < 60; ++i) {
      colorFrame(i % 2 == 0 ? kRed : kBlue, i % 2 == 0 ? kBlue : kRed);
    }
    colorFrame(kGreen, kRed);
    if (hideMain) {
      EXPECT_TRUE(shows(*tool, kToolPlace, {255, 0, 0}));
    }
    tell(hidden, "move container to workspace 1");
    tell("wayland main", "move absolute position 40 60");
    tell("wayland tool", "move absolute position 640 60");
    for (int i = 0; i < 5; ++i) {
      colorFrame(kGreen, kRed);
    }
    EXPECT_TRUE(shows(*main, kMainPlace, {0, 255, 0})) << hidden;
    EXPECT_TRUE(shows(*tool, kToolPlace, {255, 0, 0})) << hidden;
  }
}

// The script's rule puts it on another workspace when it first shows something.
TEST_F(WaylandTest, AWindowMayOpenWhereNobodySeesIt) {
  const Watchdog watchdog{60};
  EXPECT_TRUE(framesUntil([] { return !windowField("wayland main", "app_id", false).empty(); }));
  openTool({.title = "wayland elsewhere", .width = 200, .height = 160});
  for (int i = 0; i < 60; ++i) {
    frame();
  }
  EXPECT_FALSE(windowField("wayland elsewhere", "app_id", false).empty());
  EXPECT_TRUE(framesUntil([&] { return !tool->isVisible(); }));
  EXPECT_TRUE(main->isVisible());
}

// OpenGL kept the size a further window was made with: its picture was cut, from the top.
TEST_F(WaylandTest, AnotherWindowsPictureHasItsNewSize) {
  openTool({.title = "wayland tool", .width = 200, .height = 160});
  EXPECT_TRUE(framesUntil([] { return !windowField("wayland tool", "app_id", false).empty(); }));
  tell("wayland tool", "resize set 400 px 320 px");
  EXPECT_TRUE(framesUntil([&] { return tool->framebufferSize() == FramebufferSize{400, 320}; }));
  std::optional<Screenshot> shot;
  renderer->requestScreenshot([&](const Screenshot& s) { shot = s; }, toolSurface);
  for (int i = 0; i < 30 && !shot; ++i) {
    system->pollEvents();
    renderer->beginFrame(main->framebufferSize(), main->contentScale());
    renderer->beginSurface(toolSurface, tool->framebufferSize(), tool->contentScale());
    renderer->drawBox({.center = {20, 20}, .size = {40, 40}, .color = {0, 0, 1, 1}});
    renderer->drawBox({.center = {380, 300}, .size = {40, 40}, .color = {1, 0, 0, 1}});
    renderer->endFrame();
  }
  ASSERT_TRUE(shot);
  ASSERT_EQ(shot->width, 400U);
  const auto pixel = [&](std::size_t x, std::size_t y) {
    const std::uint8_t* p = &shot->rgba[((y * shot->width) + x) * 4];
    return glm::ivec3{p[0], p[1], p[2]};
  };
  EXPECT_EQ(pixel(20, 20), glm::ivec3(0, 0, 255));
  EXPECT_EQ(pixel(380, 300), glm::ivec3(255, 0, 0));
}

// GLFW asks for title bars through libdecor, or itself where that is missing.
class WaylandShellTest : public WaylandTest, public ::testing::WithParamInterface<bool> {
 protected:
  void SetUp() override {
    glfwInitHint(GLFW_WAYLAND_LIBDECOR, GetParam() ? GLFW_WAYLAND_PREFER_LIBDECOR : GLFW_WAYLAND_DISABLE_LIBDECOR);
    WaylandTest::SetUp();
  }
  void TearDown() override {
    WaylandTest::TearDown();
    glfwInitHint(GLFW_WAYLAND_LIBDECOR, GLFW_WAYLAND_PREFER_LIBDECOR);
  }
};
INSTANTIATE_TEST_SUITE_P(Shells, WaylandShellTest, ::testing::Bool(),
                         [](const auto& shell) { return shell.param ? "Libdecor" : "XdgShell"; });

TEST_P(WaylandShellTest, ASuspendedWindowIsNotVisible) {
  const Watchdog watchdog{60};
  openTool({.title = "wayland tool", .width = 200, .height = 160});
  EXPECT_TRUE(framesUntil([] { return !windowField("wayland tool", "app_id", false).empty(); }));
  EXPECT_TRUE(main->isVisible());
  tell("wayland main", "move container to workspace elsewhere");
  EXPECT_TRUE(framesUntil([&] { return !main->isVisible(); }));
  EXPECT_TRUE(tool->isVisible());
  EXPECT_TRUE(system->anyVisible());
  tell("wayland tool", "move container to workspace elsewhere");
  EXPECT_TRUE(framesUntil([&] { return !system->anyVisible(); }));
  tell("wayland main", "move container to workspace 1");
  EXPECT_TRUE(framesUntil([&] { return main->isVisible(); }));
  EXPECT_FALSE(tool->isVisible());
}

// Nothing changes in the program meanwhile: the window comes back with what it showed.
TEST_P(WaylandShellTest, ASuspendedProgramRestsUntilItIsSeenAgain) {
  const Watchdog watchdog{60};
  using Clock = std::chrono::steady_clock;
  constexpr std::chrono::milliseconds kHidden{1500};
  Application app{main, renderer};
  app.setWindowSystem(system);
  int frames = 0;
  Clock::time_point last;
  Clock::duration longest{0};
  std::jthread showAgain;
  app.run([&](IRenderer& target) {
    const Clock::time_point now = Clock::now();
    if (frames > 0) {
      longest = std::max(longest, now - last);
    }
    last = now;
    ++frames;
    const bool back = longest > kHidden / 2;
    target.drawBox({.center = {240, 160}, .size = {500, 340}, .color = {back ? kGreen : kRed, 1}});
    if (frames == 20) {
      tell("wayland main", "move container to workspace elsewhere");
      showAgain = std::jthread([&] {
        std::this_thread::sleep_for(kHidden);
        tell("wayland main", "move container to workspace 1");
        tell("wayland main", "move absolute position 40 60");
      });
    }
    if (back && longest != Clock::duration::max()) {
      longest = Clock::duration::max();
      main->requestClose();
    }
  });
  EXPECT_GT(app.skippedFrames(), 0U);
  EXPECT_LT(app.skippedFrames(), 40U);  // asleep, not spinning
  EXPECT_TRUE(shows(*main, kMainPlace, {0, 255, 0}));
}

// Presenting does not wait for the screen, so the Application does: sway's has 60 Hz.
TEST_F(WaylandTest, TheScreenPacesTheProgram) {
  const Watchdog watchdog{60};
  openTool({.title = "wayland tool", .width = 200, .height = 160});
  EXPECT_TRUE(framesUntil([] { return !windowField("wayland tool", "app_id", false).empty(); }));
  for (const bool hideTool : {false, true}) {
    if (hideTool) {
      tell("wayland tool", "move container to workspace elsewhere");
    }
    Application app{main, renderer};
    app.setWindowSystem(system);
    app.setMaxFrameRate(0.0, 0.0);
    bool asked = false;
    int frames = 0;
    app.run([&](IRenderer& target) {
      ++frames;
      const float x = static_cast<float>(frames % 200);
      target.drawBox({.center = {x, 60}, .size = {40, 80}, .color = {1, 0, 0, 1}});
      target.beginSurface(toolSurface, tool->framebufferSize(), tool->contentScale());
      target.drawBox({.center = {x, 80}, .size = {20, 100}, .color = {0, 0, 1, 1}});
      if (app.seconds() > 2.0 && !std::exchange(asked, true)) {
        main->requestClose();
      }
    });
    EXPECT_TRUE(main->takeCloseRequest());
    std::printf("[ pace     ] %d frames in %.2f s\n", frames, app.seconds());
    EXPECT_LT(frames, 140) << "the tool is hidden: " << hideTool;
    EXPECT_GT(frames, 70) << "the tool is hidden: " << hideTool;
  }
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
