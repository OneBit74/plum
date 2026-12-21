// The Inspector's overlays (the selection's outline and handles, the hover outline) under
// partial redraws and kept frames: they are drawn from the Inspector's world into the
// application's surface after the application, so their quads must take part in damage
// like the application's. After frames in which the hover moves, the selection changes and
// a handle drag turns an entity, the window must show what a full redraw shows, and
// unchanged frames must not be presented. Without a window system the Inspector is a
// window in the page, so the test opens no visible window. Needs a GPU and a display, like
// the other GPU tests (label "gpu").
#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>

#include <flecs.h>
#include <fruit/fruit.h>

#include "plum/assets/font_cache.hpp"
#include "plum/dev/dev_mode.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/render/renderer_component.hpp"

namespace {

using namespace plum;

using Services = fruit::Injector<IRenderer, IWindow, IWindowSystem, IFontCache>;

fruit::Component<IRenderer, IWindow, IWindowSystem, IFontCache> getComponent() {
  return fruit::createComponent()
      .registerProvider([] { return WindowConfig{.title = "dev overlay test", .width = 1100, .height = 640, .visible = false}; })
      .registerProvider([] { return AssetConfig{.root = PLUM_TEST_ASSETS_DIR}; })
      .install(getWindowComponent)
      .install(getRendererComponent)
      .install(getFontCacheComponent);
}

class Frames {
 public:
  Frames(IWindow& window, IRenderer& renderer, UiSystem& ui, flecs::entity root)
      : window_(window), renderer_(renderer), ui_(ui), root_(root) {}

  void draw(PointerState pointer = {}) {
    window_.pollEvents();
    renderer_.beginFrame(window_.framebufferSize(), window_.contentScale());
    seconds_ += 1.0F / 60.0F;
    ui_.update(root_, {.pointer = pointer, .seconds = seconds_}, renderer_);
    ui_.draw(root_, renderer_);
    renderer_.endFrame();
  }

  // Draws the same frame until a requested screenshot arrives.
  Screenshot capture(PointerState pointer) {
    std::optional<Screenshot> shot;
    for (int i = 0; i < 30 && !shot; ++i) {
      window_.pollEvents();
      renderer_.beginFrame(window_.framebufferSize(), window_.contentScale());
      ui_.update(root_, {.pointer = pointer, .seconds = seconds_}, renderer_);
      ui_.draw(root_, renderer_);
      if (i == 0) {
        renderer_.requestScreenshot([&shot](const Screenshot& s) { shot = s; });
      }
      renderer_.endFrame();
    }
    if (!shot) {
      throw std::runtime_error("no screenshot arrived");
    }
    return *shot;
  }

 private:
  IWindow& window_;
  IRenderer& renderer_;
  UiSystem& ui_;
  flecs::entity root_;
  float seconds_{0.0F};
};

TEST(DevOverlayTest, OverlaysTakePartInPartialRedrawsAndKeptFrames) {
  std::unique_ptr<Services> services;
  try {
    services = std::make_unique<Services>(getComponent);
  } catch (const std::exception& error) {
    GTEST_SKIP() << "no GPU or display: " << error.what();
  }
  IWindow& window = *services->get<IWindow*>();
  IRenderer& renderer = *services->get<IRenderer*>();
  flecs::world world;  // after the services, so it goes first
  UiSystem ui{world};
  registerFontAssets(world, *services->get<IFontCache*>(), "fonts/Inter-Regular.ttf");
  // The application, right of where the in-page Inspector opens.
  const flecs::entity root = world.entity("scene").set<Transform2D>({});
  spawn(root, Transform2D{.position = {550, 320}}, BoxVisual{.size = {1100, 640}, .color = {0.1F, 0.11F, 0.14F, 1}});
  const flecs::entity panel =
      spawn(root, Transform2D{.position = {950, 300}}, BoxVisual{.size = {160, 120}, .color = {0.25F, 0.3F, 0.4F, 1}});
  const flecs::entity badge =
      spawn(panel, Transform2D{.position = {30, 20}}, BoxVisual{.size = {40, 30}, .color = {0.9F, 0.5F, 0.2F, 1}});
  renderer.setPartialRedraw(true);
  Frames frames{window, renderer, ui, root};

  dev::setEnabled(ui, true);
  dev::setSelectMode(ui, true);
  dev::select(ui, panel);
  for (int i = 0; i < 30; ++i) {  // the Inspector opens and settles
    frames.draw();
  }
  ASSERT_TRUE(dev::handlePosition(ui, dev::Handle::Rotate));

  // The hover outline comes, moves to another entity and goes; the selection changes; the
  // panel is turned with its round handle.
  float redrawn = 0.0F;
  const auto at = [](glm::vec2 p, bool down = false) { return PointerState{.position = p, .primaryDown = down, .inside = true}; };
  const glm::vec2 badgeAt{950 + 30, 300 + 20};
  frames.draw(at({900, 270}));
  redrawn = std::max(redrawn, renderer.stats().redrawnFraction);
  frames.draw(at(badgeAt));
  redrawn = std::max(redrawn, renderer.stats().redrawnFraction);
  EXPECT_EQ(dev::hovered(ui), badge);
  dev::select(ui, badge);
  frames.draw(at(badgeAt));
  dev::select(ui, panel);
  frames.draw(at({1050, 600}));
  const glm::vec2 rotate = *dev::handlePosition(ui, dev::Handle::Rotate);
  frames.draw(at(rotate, true));
  frames.draw(at(rotate + glm::vec2{40, 10}, true));
  frames.draw(at(rotate + glm::vec2{60, 30}, true));
  frames.draw(at(rotate + glm::vec2{60, 30}));
  redrawn = std::max(redrawn, renderer.stats().redrawnFraction);
  EXPECT_NE(panel.get<Transform2D>().rotation, 0.0F);
  EXPECT_LT(redrawn, 0.6F) << "the overlays' changes should have been drawn partly";

  // The pointer rests: once the hover settled, nothing changes and nothing is presented.
  const PointerState resting = at({1080, 620});
  for (int i = 0; i < 5; ++i) {
    frames.draw(resting);
  }
  int kept = 0;
  for (int i = 0; i < 10; ++i) {
    frames.draw(resting);
    kept += renderer.stats().presented ? 0 : 1;
  }
  EXPECT_GE(kept, 8) << "unchanged frames with the overlays should not be presented";

  const Screenshot partial = frames.capture(resting);
  renderer.setPartialRedraw(false);
  const Screenshot full = frames.capture(resting);
  ASSERT_EQ(partial.width, full.width);
  ASSERT_EQ(partial.height, full.height);
  int maxError = 0;
  std::size_t differing = 0;
  for (std::size_t i = 0; i < full.rgba.size(); ++i) {
    const int error = std::abs(static_cast<int>(partial.rgba[i]) - static_cast<int>(full.rgba[i]));
    maxError = std::max(maxError, error);
    differing += error != 0 ? 1U : 0U;
  }
  std::printf("[ gpu      ] dev overlays, partial redraw: %zu of %zu channel values differ, max error %d\n", differing,
              full.rgba.size(), maxError);
  EXPECT_EQ(maxError, 0);
  // The picture has the overlays: the rotate handle's white middle is where it is drawn.
  const glm::vec2 handleAt = *dev::handlePosition(ui, dev::Handle::Rotate) * window.contentScale();
  const std::size_t pixel =
      ((static_cast<std::size_t>(handleAt.y) * full.width) + static_cast<std::size_t>(handleAt.x)) * 4;
  ASSERT_LT(pixel + 2, full.rgba.size());
  EXPECT_GT(full.rgba[pixel], 240);
  EXPECT_GT(full.rgba[pixel + 1], 240);
  EXPECT_GT(full.rgba[pixel + 2], 240);
  dev::setEnabled(ui, false);
  frames.draw(resting);
}

}  // namespace
