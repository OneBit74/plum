// SPDX-License-Identifier: MPL-2.0
#include <algorithm>
#include <functional>
#include <memory>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>
#include <optional>
#include <limits>
#include <fruit/fruit.h>
#include <gtest/gtest.h>

#include "plum/app/application.hpp"
#include "mocks.hpp"

namespace {

using ::testing::_;
using ::testing::InSequence;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::StrictMock;
using plum::testing_support::MockRenderer;
using plum::testing_support::MockWindow;

// Test composition root: same Application, mocks instead of GLFW and bgfx.
// Fruit hashes and compares component arguments, so they are pointers, not references.
fruit::Component<plum::Application> getTestComponent(plum::IWindow* window,
                                                       plum::IRenderer* renderer) {
  return fruit::createComponent().bindInstance(*window).bindInstance(*renderer);
}

TEST(ApplicationTest, RendersOneFramePerIterationUntilWindowCloses) {
  NiceMock<MockWindow> window;
  StrictMock<MockRenderer> renderer;
  const plum::FramebufferSize size{800, 600};

  EXPECT_CALL(window, shouldClose())
      .WillOnce(Return(false))
      .WillOnce(Return(false))
      .WillOnce(Return(true));
  EXPECT_CALL(window, pollEvents()).Times(2);
  EXPECT_CALL(window, framebufferSize()).WillRepeatedly(Return(size));
  EXPECT_CALL(window, contentScale()).WillRepeatedly(Return(2.0F));
  EXPECT_CALL(renderer, beginFrame(size, 2.0F)).Times(2);
  EXPECT_CALL(renderer, endFrame()).Times(2);

  plum::IWindow* windowPtr = &window;
  plum::IRenderer* rendererPtr = &renderer;
  fruit::Injector<plum::Application> injector(getTestComponent, windowPtr, rendererPtr);
  injector.get<plum::Application*>()->run();
}

TEST(ApplicationTest, DoesNotRenderWhenWindowIsAlreadyClosed) {
  NiceMock<MockWindow> window;
  StrictMock<MockRenderer> renderer;  // any renderer call fails the test

  EXPECT_CALL(window, shouldClose()).WillOnce(Return(true));

  plum::IWindow* windowPtr = &window;
  plum::IRenderer* rendererPtr = &renderer;
  fruit::Injector<plum::Application> injector(getTestComponent, windowPtr, rendererPtr);
  injector.get<plum::Application*>()->run();
}

TEST(ApplicationTest, CallsFrameCallbackBetweenBeginAndEndFrame) {
  NiceMock<MockWindow> window;
  StrictMock<MockRenderer> renderer;

  EXPECT_CALL(window, shouldClose()).WillOnce(Return(false)).WillOnce(Return(true));
  {
    InSequence order;
    EXPECT_CALL(renderer, beginFrame(_, _));
    EXPECT_CALL(renderer, drawBox(_));
    EXPECT_CALL(renderer, endFrame());
  }

  plum::IWindow* windowPtr = &window;
  plum::IRenderer* rendererPtr = &renderer;
  fruit::Injector<plum::Application> injector(getTestComponent, windowPtr, rendererPtr);
  injector.get<plum::Application*>()->run(
      [](plum::IRenderer& target) { target.drawBox(plum::Box{}); });
}

// A window system that runs an event loop of the OS's own while the loop polls, as macOS
// does while a title-bar button is held.
class TrackingWindowSystem final : public plum::IWindowSystem {
 public:
  [[nodiscard]] bool supportsWindows() const override { return true; }
  [[nodiscard]] std::unique_ptr<plum::IWindow> createWindow(const plum::WindowConfig&) override { return {}; }
  void pollEvents() override {
    ++polls;
    const int ticks = std::exchange(tracked, 0);
    for (int i = 0; i < ticks && frame; ++i) {
      frame();  // inside the OS's loop: our poll has not returned
    }
  }
  void waitEvents(double) override {}
  [[nodiscard]] bool hadInput() const override { return false; }
  [[nodiscard]] bool anyVisible() const override { return true; }
  [[nodiscard]] bool anyFocused() const override { return true; }
  [[nodiscard]] glm::vec2 cursorScreenPosition() const override { return {}; }
  void setModalLoopFrame(std::function<void()> f) override { frame = std::move(f); }

  std::function<void()> frame;
  int tracked{0};
  int polls{0};
};

TEST(ApplicationTest, KeepsDrawingWhileTheOsRunsAnEventLoopOfItsOwn) {
  NiceMock<MockWindow> window;
  NiceMock<MockRenderer> renderer;
  TrackingWindowSystem system;
  int frames = 0;
  ON_CALL(window, shouldClose()).WillByDefault([&] { return frames >= 6; });
  {
    plum::IWindow* windowPtr = &window;
    plum::IRenderer* rendererPtr = &renderer;
    fruit::Injector<plum::Application> injector(getTestComponent, windowPtr, rendererPtr);
    plum::Application* app = injector.get<plum::Application*>();
    app->setWindowSystem(&system);
    ASSERT_TRUE(system.frame);
    system.frame();  // not running yet: nothing
    system.tracked = 5;  // the first poll holds the thread for 5 ticks
    EXPECT_CALL(renderer, beginFrame(_, _)).Times(5 + 1);
    app->run([&](plum::IRenderer&) {
      ++frames;
      if (system.frame) {
        system.frame();  // a tick during our own frame is ignored
      }
    });
    EXPECT_EQ(system.polls, 1);
    EXPECT_EQ(frames, 6);
    system.frame();  // after run(): nothing
    EXPECT_EQ(frames, 6);
  }
  EXPECT_FALSE(system.frame);  // the Application removed it
}

TEST(ApplicationTest, AnExceptionOfTheCallbackLeavesRunAndItCanRunAgain) {
  NiceMock<MockWindow> window;
  NiceMock<MockRenderer> renderer;
  TrackingWindowSystem system;
  int frames = 0;
  ON_CALL(window, shouldClose()).WillByDefault([&] { return frames >= 4; });
  plum::IWindow* windowPtr = &window;
  plum::IRenderer* rendererPtr = &renderer;
  fruit::Injector<plum::Application> injector(getTestComponent, windowPtr, rendererPtr);
  plum::Application* app = injector.get<plum::Application*>();
  app->setWindowSystem(&system);
  EXPECT_THROW(app->run([](plum::IRenderer&) { throw std::runtime_error("the program's"); }), std::runtime_error);
  system.frame();  // not running any more: the callback is gone
  EXPECT_EQ(frames, 0);
  system.tracked = 3;
  app->run([&](plum::IRenderer&) { ++frames; });
  EXPECT_EQ(system.polls, 2);
  EXPECT_EQ(frames, 4);  // three of them in the OS's loop
}

// Windows whose presenting does not wait for the screen, as on Wayland: it takes a picture
// `screenSeconds` after a frame began, and input wakes the loop every `inputSeconds`.
class UnpacedWindowSystem final : public plum::IWindowSystem {
 public:
  [[nodiscard]] bool supportsWindows() const override { return true; }
  [[nodiscard]] std::unique_ptr<plum::IWindow> createWindow(const plum::WindowConfig&) override { return {}; }
  void pollEvents() override {}
  void waitEvents(double seconds) override {
    EXPECT_GT(seconds, 0.0);
    const double screen = presentedAt + screenSeconds - now;  // its answer is an event too
    now += std::min({seconds, inputSeconds, screen > 0.0 ? screen : seconds});
  }
  [[nodiscard]] bool hadInput() const override { return true; }
  [[nodiscard]] bool anyVisible() const override { return true; }
  [[nodiscard]] bool anyFocused() const override { return true; }
  [[nodiscard]] bool readyForFrame() const override { return now >= presentedAt + screenSeconds; }
  [[nodiscard]] glm::vec2 cursorScreenPosition() const override { return {}; }

  double now{100.0};
  double presentedAt{0.0};
  double screenSeconds{0.0};
  double inputSeconds{0.003};
};

TEST(ApplicationTest, WaitsForTheScreenWherePresentingDoesNot) {
  // A screen of 50 Hz; one that never takes the picture, as nobody sees the window: at most
  // kFrameWaitSeconds. The frame rate limit still counts.
  for (const auto& [screen, limit, expected] : {std::tuple{0.02, 0.0, 0.02}, std::tuple{1e9, 0.0, plum::Application::kFrameWaitSeconds},
                                                std::tuple{0.02, 25.0, 0.04}}) {
    NiceMock<MockWindow> window;
    NiceMock<MockRenderer> renderer;
    UnpacedWindowSystem system;
    system.screenSeconds = screen;
    system.inputSeconds = limit > 0.0 ? 1.0 : system.inputSeconds;  // input wakes the limit's wait
    std::vector<double> frames;
    ON_CALL(window, shouldClose()).WillByDefault([&] { return frames.size() >= 5; });
    ON_CALL(renderer, endFrame()).WillByDefault([&] { system.presentedAt = system.now; });
    plum::Application app{&window, &renderer};
    app.setClock([&] { return system.now; });
    app.setWindowSystem(&system);
    app.setMaxFrameRate(limit, limit);
    app.run([&](plum::IRenderer&) { frames.push_back(system.now); });
    for (std::size_t i = 1; i < frames.size(); ++i) {
      EXPECT_NEAR(frames[i] - frames[i - 1], expected, 0.0002) << "screen " << screen << ", limit " << limit;
    }
  }
}

TEST(ApplicationTest, PausesWhileTheWindowIsNotVisible) {
  NiceMock<MockWindow> window;
  StrictMock<MockRenderer> renderer;
  EXPECT_CALL(window, shouldClose())
      .WillOnce(Return(false))
      .WillOnce(Return(false))
      .WillOnce(Return(false))
      .WillOnce(Return(true));
  // Minimized for two iterations, then restored.
  EXPECT_CALL(window, isVisible())
      .WillOnce(Return(false))
      .WillOnce(Return(false))
      .WillRepeatedly(Return(true));
  EXPECT_CALL(window, waitEvents(plum::Application::kPausedWaitSeconds)).Times(2);
  EXPECT_CALL(renderer, beginFrame(_, _)).Times(1);  // only the visible iteration renders
  EXPECT_CALL(renderer, endFrame()).Times(1);
  int frames = 0;

  plum::IWindow* windowPtr = &window;
  plum::IRenderer* rendererPtr = &renderer;
  fruit::Injector<plum::Application> injector(getTestComponent, windowPtr, rendererPtr);
  plum::Application* app = injector.get<plum::Application*>();
  app->run([&](plum::IRenderer&) { ++frames; });
  EXPECT_EQ(frames, 1);
  EXPECT_EQ(app->skippedFrames(), 2U);
}

TEST(ApplicationTest, ItsClockStopsWhileNothingIsVisible) {
  NiceMock<MockWindow> window;
  NiceMock<MockRenderer> renderer;
  bool visible = true;
  ON_CALL(window, isVisible()).WillByDefault([&] { return visible; });
  plum::IWindow* windowPtr = &window;
  plum::IRenderer* rendererPtr = &renderer;
  fruit::Injector<plum::Application> injector(getTestComponent, windowPtr, rendererPtr);
  plum::Application* app = injector.get<plum::Application*>();
  double wall = 100.0;
  app->setClock([&] { return wall; });
  std::vector<double> seen;
  const auto frame = [&] { app->runFrame([&](plum::IRenderer&) { seen.push_back(app->seconds()); }); };

  frame();
  wall += 2.0;
  frame();
  // Minimized for 10 s: the clock stands still, also while asked during the pause.
  visible = false;
  wall += 0.5;
  frame();  // skipped: the pause starts here
  wall += 10.0;
  EXPECT_DOUBLE_EQ(app->seconds(), 2.5);
  frame();  // skipped
  visible = true;
  frame();  // restored: drawn at the time the pause began
  wall += 1.0;
  frame();
  EXPECT_EQ(seen, (std::vector<double>{0.0, 2.0, 2.5, 3.5}));
}

TEST(ApplicationTest, ABrowserFrameIsSkippedWhileThePageIsHidden) {
  NiceMock<MockWindow> window;
  StrictMock<MockRenderer> renderer;  // no rendering at all
  EXPECT_CALL(window, isVisible()).WillRepeatedly(Return(false));
  EXPECT_CALL(window, pollEvents()).Times(1);  // events are still taken
  plum::IWindow* windowPtr = &window;
  plum::IRenderer* rendererPtr = &renderer;
  fruit::Injector<plum::Application> injector(getTestComponent, windowPtr, rendererPtr);
  injector.get<plum::Application*>()->runFrame([](plum::IRenderer&) { FAIL() << "no frame callback"; });
}

}  // namespace

namespace {

class OnDemandTest : public ::testing::Test {
 protected:
  plum::Application& app() {
    if (!injector) {
      injector.emplace(getTestComponent, windowPtr, rendererPtr);
    }
    return *injector->get<plum::Application*>();
  }
  // One loop iteration; returns whether it drew.
  bool iteration(bool input) {
    ON_CALL(window, hadInput()).WillByDefault(Return(input));
    const std::uint64_t before = app().drawnFrames();
    app().runFrame([](plum::IRenderer&) {});
    return app().drawnFrames() > before;
  }

  NiceMock<MockWindow> window;
  NiceMock<MockRenderer> renderer;
  plum::IWindow* windowPtr = &window;
  plum::IRenderer* rendererPtr = &renderer;
  std::optional<fruit::Injector<plum::Application>> injector;
};

TEST_F(OnDemandTest, DrawsOnInputAndSettlesThenIdles) {
  app().setOnDemand(true);
  // The first frames are drawn (settle), then nothing until input.
  for (int i = 0; i < plum::Application::kSettleFrames; ++i) {
    EXPECT_TRUE(iteration(false)) << i;
  }
  EXPECT_FALSE(iteration(false));
  EXPECT_FALSE(iteration(false));
  EXPECT_EQ(app().idleFrames(), 2U);
  // Input: that frame and the settle frames after it.
  EXPECT_TRUE(iteration(true));
  for (int i = 1; i < plum::Application::kSettleFrames; ++i) {
    EXPECT_TRUE(iteration(false)) << i;
  }
  EXPECT_FALSE(iteration(false));
}

TEST_F(OnDemandTest, RequestedFramesComeWhenTheyAreDue) {
  app().setOnDemand(true);
  for (int i = 0; i < plum::Application::kSettleFrames; ++i) {
    (void)iteration(false);
  }
  app().requestFrameIn(0.0);
  EXPECT_TRUE(iteration(false));
  EXPECT_FALSE(iteration(false));  // a drawn frame forgets the request
  app().requestFrameIn(60.0);
  EXPECT_FALSE(iteration(false));  // not due yet
  app().requestFrameIn(std::numeric_limits<double>::infinity());
  EXPECT_FALSE(iteration(false));
}

TEST_F(OnDemandTest, WithoutOnDemandEveryIterationDraws) {
  for (int i = 0; i < 10; ++i) {
    EXPECT_TRUE(iteration(false));
  }
}

// The frame rate limit: the loop waits for the rest of 1/limit after a frame.
TEST_F(OnDemandTest, TheLoopLimitsTheFrameRateMoreWithoutFocus) {
  for (const bool focused : {true, false}) {
    std::vector<double> waits;
    ON_CALL(window, isFocused()).WillByDefault(Return(focused));
    ON_CALL(window, waitEvents(_)).WillByDefault([&](double seconds) { waits.push_back(seconds); });
    EXPECT_CALL(window, shouldClose()).WillOnce(Return(false)).WillOnce(Return(false)).WillOnce(Return(true));
    injector.reset();
    app().run([](plum::IRenderer&) {});
    const double limit = focused ? plum::Application::kMaxFrameRate : plum::Application::kMaxUnfocusedFrameRate;
    ASSERT_EQ(waits.size(), 1U) << focused;  // before the second frame
    EXPECT_GT(waits[0], 0.0);
    EXPECT_LE(waits[0], 1.0 / limit);
    EXPECT_GT(waits[0], 0.5 / limit);  // a frame takes far less than half the interval here
    ::testing::Mock::VerifyAndClearExpectations(&window);
  }
}

}  // namespace
