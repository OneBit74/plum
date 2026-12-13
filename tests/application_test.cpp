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

}  // namespace
