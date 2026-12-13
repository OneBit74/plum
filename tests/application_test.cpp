#include <fruit/fruit.h>
#include <gtest/gtest.h>

#include "engine/app/application.hpp"
#include "mocks.hpp"

namespace {

using ::testing::_;
using ::testing::InSequence;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::StrictMock;
using engine::testing_support::MockRenderer;
using engine::testing_support::MockWindow;

// Test composition root: same Application, mocks instead of GLFW and bgfx.
// Fruit hashes and compares component arguments, so they are pointers, not references.
fruit::Component<engine::Application> getTestComponent(engine::IWindow* window,
                                                       engine::IRenderer* renderer) {
  return fruit::createComponent().bindInstance(*window).bindInstance(*renderer);
}

TEST(ApplicationTest, RendersOneFramePerIterationUntilWindowCloses) {
  NiceMock<MockWindow> window;
  StrictMock<MockRenderer> renderer;
  const engine::FramebufferSize size{800, 600};

  EXPECT_CALL(window, shouldClose())
      .WillOnce(Return(false))
      .WillOnce(Return(false))
      .WillOnce(Return(true));
  EXPECT_CALL(window, pollEvents()).Times(2);
  EXPECT_CALL(window, framebufferSize()).WillRepeatedly(Return(size));
  EXPECT_CALL(window, contentScale()).WillRepeatedly(Return(2.0F));
  EXPECT_CALL(renderer, beginFrame(size, 2.0F)).Times(2);
  EXPECT_CALL(renderer, endFrame()).Times(2);

  engine::IWindow* windowPtr = &window;
  engine::IRenderer* rendererPtr = &renderer;
  fruit::Injector<engine::Application> injector(getTestComponent, windowPtr, rendererPtr);
  injector.get<engine::Application*>()->run();
}

TEST(ApplicationTest, DoesNotRenderWhenWindowIsAlreadyClosed) {
  NiceMock<MockWindow> window;
  StrictMock<MockRenderer> renderer;  // any renderer call fails the test

  EXPECT_CALL(window, shouldClose()).WillOnce(Return(true));

  engine::IWindow* windowPtr = &window;
  engine::IRenderer* rendererPtr = &renderer;
  fruit::Injector<engine::Application> injector(getTestComponent, windowPtr, rendererPtr);
  injector.get<engine::Application*>()->run();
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

  engine::IWindow* windowPtr = &window;
  engine::IRenderer* rendererPtr = &renderer;
  fruit::Injector<engine::Application> injector(getTestComponent, windowPtr, rendererPtr);
  injector.get<engine::Application*>()->run(
      [](engine::IRenderer& target) { target.drawBox(engine::Box{}); });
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
  EXPECT_CALL(window, waitEvents(engine::Application::kPausedWaitSeconds)).Times(2);
  EXPECT_CALL(renderer, beginFrame(_, _)).Times(1);  // only the visible iteration renders
  EXPECT_CALL(renderer, endFrame()).Times(1);
  int frames = 0;

  engine::IWindow* windowPtr = &window;
  engine::IRenderer* rendererPtr = &renderer;
  fruit::Injector<engine::Application> injector(getTestComponent, windowPtr, rendererPtr);
  engine::Application* app = injector.get<engine::Application*>();
  app->run([&](engine::IRenderer&) { ++frames; });
  EXPECT_EQ(frames, 1);
  EXPECT_EQ(app->skippedFrames(), 2U);
}

TEST(ApplicationTest, ABrowserFrameIsSkippedWhileThePageIsHidden) {
  NiceMock<MockWindow> window;
  StrictMock<MockRenderer> renderer;  // no rendering at all
  EXPECT_CALL(window, isVisible()).WillRepeatedly(Return(false));
  EXPECT_CALL(window, pollEvents()).Times(1);  // events are still taken
  engine::IWindow* windowPtr = &window;
  engine::IRenderer* rendererPtr = &renderer;
  fruit::Injector<engine::Application> injector(getTestComponent, windowPtr, rendererPtr);
  injector.get<engine::Application*>()->runFrame([](engine::IRenderer&) { FAIL() << "no frame callback"; });
}

}  // namespace
