#include <fruit/fruit.h>
#include <gtest/gtest.h>

#include "engine/app/application.hpp"
#include "mocks.hpp"

namespace {

using ::testing::NiceMock;
using ::testing::Return;
using ::testing::StrictMock;
using engine::testing_support::MockRenderer;
using engine::testing_support::MockWindow;

// Test composition root: same Application, mocks instead of GLFW and bgfx.
fruit::Component<engine::Application> getTestComponent(engine::IWindow& window,
                                                       engine::IRenderer& renderer) {
  return fruit::createComponent().bindInstance(window).bindInstance(renderer);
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
  EXPECT_CALL(renderer, beginFrame(size)).Times(2);
  EXPECT_CALL(renderer, endFrame()).Times(2);

  engine::IWindow& windowRef = window;
  engine::IRenderer& rendererRef = renderer;
  fruit::Injector<engine::Application> injector(getTestComponent, windowRef, rendererRef);
  injector.get<engine::Application*>()->run();
}

TEST(ApplicationTest, DoesNotRenderWhenWindowIsAlreadyClosed) {
  NiceMock<MockWindow> window;
  StrictMock<MockRenderer> renderer;  // any renderer call fails the test

  EXPECT_CALL(window, shouldClose()).WillOnce(Return(true));

  engine::IWindow& windowRef = window;
  engine::IRenderer& rendererRef = renderer;
  fruit::Injector<engine::Application> injector(getTestComponent, windowRef, rendererRef);
  injector.get<engine::Application*>()->run();
}

}  // namespace
