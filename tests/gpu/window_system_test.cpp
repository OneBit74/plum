// The window system with several real (hidden) windows: creating and destroying them,
// placing and sizing them, converting between screen and window coordinates, close
// requests and polling. Needs a display, like the other windowed tests (label "gpu").
#include <gtest/gtest.h>

#include <memory>

#include <fruit/fruit.h>

#include "engine/platform/window_component.hpp"

namespace {

using namespace engine;

fruit::Component<IWindow, IWindowSystem> getComponent() {
  return fruit::createComponent()
      .registerProvider([] { return WindowConfig{.title = "main", .width = 320, .height = 200, .visible = false}; })
      .install(getWindowComponent);
}

TEST(WindowSystemTest, MakesMoreWindowsThatAreSizedPlacedAndPolledTogether) {
  fruit::Injector<IWindow, IWindowSystem> injector(getComponent);
  IWindow& main = *injector.get<IWindow*>();
  IWindowSystem& system = *injector.get<IWindowSystem*>();
  ASSERT_TRUE(system.supportsWindows());

  std::unique_ptr<IWindow> tool = system.createWindow(
      {.title = "tool", .width = 200, .height = 150, .visible = false, .position = glm::vec2{120, 140},
       .resizable = false, .floating = true, .owner = &main});
  ASSERT_NE(tool, nullptr);
  system.pollEvents();
  EXPECT_EQ(tool->screenPosition(), glm::vec2(120, 140));
  // Framebuffers are physical pixels: logical size x content scale.
  const float scale = tool->contentScale();
  EXPECT_EQ(tool->framebufferSize().width, static_cast<int>(200 * scale));
  EXPECT_EQ(main.framebufferSize().width, static_cast<int>(320 * main.contentScale()));

  tool->setSize({240, 100});
  tool->setScreenPosition({200, 220});
  system.pollEvents();
  EXPECT_EQ(tool->framebufferSize().width, static_cast<int>(240 * scale));
  EXPECT_EQ(tool->framebufferSize().height, static_cast<int>(100 * scale));
  EXPECT_EQ(tool->screenPosition(), glm::vec2(200, 220));

  // Screen <-> window space: the content's top-left is the window's origin.
  EXPECT_EQ(tool->toWindow(tool->screenPosition()), glm::vec2(0, 0));
  const glm::vec2 local{30, 40};
  const glm::vec2 back = tool->toWindow(tool->toScreen(local));
  EXPECT_NEAR(back.x, local.x, 1e-3F);
  EXPECT_NEAR(back.y, local.y, 1e-3F);

  EXPECT_FALSE(tool->takeCloseRequest());
  EXPECT_FALSE(tool->isVisible());
  EXPECT_FALSE(system.anyVisible());
  tool->setTitle("renamed");
  tool->wake();  // a wake reaches the system's poll like input
  system.pollEvents();
  EXPECT_TRUE(tool->hadInput());
  EXPECT_TRUE(system.hadInput());

  tool.reset();  // destroyed before the system; polling goes on with the main window
  main.pollEvents();
  EXPECT_FALSE(system.hadInput());
}

}  // namespace
