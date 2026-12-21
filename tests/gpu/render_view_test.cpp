// The Inspector's render view on a GPU: drawSubtree() draws a subtree elsewhere exactly as
// the scene draws it in place (rounded corners, borders, shadows, text, turned and
// translucent children, a clipping container), and the Inspector shows the selection in its
// panel. Without a window system the Inspector is a window in the page, so the test opens no
// visible window. Needs a GPU and a display, like the other GPU tests (label "gpu").
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <functional>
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
#include "plum/render/affine2d.hpp"
#include "plum/render/renderer_component.hpp"

namespace {

using namespace plum;

using Services = fruit::Injector<IRenderer, IWindow, IWindowSystem, IFontCache>;

fruit::Component<IRenderer, IWindow, IWindowSystem, IFontCache> getComponent() {
  return fruit::createComponent()
      .registerProvider([] { return WindowConfig{.title = "render view test", .width = 1200, .height = 800, .visible = false}; })
      .registerProvider([] { return AssetConfig{.root = PLUM_TEST_ASSETS_DIR}; })
      .install(getWindowComponent)
      .install(getRendererComponent)
      .install(getFontCacheComponent);
}

// Draws frames (with `extra` after the UI's draw) until a requested screenshot arrives.
Screenshot capture(IWindow& window, IRenderer& renderer, UiSystem& ui, flecs::entity root,
                   const std::function<void()>& extra = {}) {
  std::optional<Screenshot> shot;
  for (int i = 0; i < 30 && !shot; ++i) {
    window.pollEvents();
    renderer.beginFrame(window.framebufferSize(), window.contentScale());
    ui.update(root, {.seconds = static_cast<float>(i) / 60.0F}, renderer);
    ui.draw(root, renderer);
    if (extra) {
      extra();
    }
    if (i == 0) {
      renderer.requestScreenshot([&shot](const Screenshot& s) { shot = s; });
    }
    renderer.endFrame();
  }
  if (!shot) {
    throw std::runtime_error("no screenshot arrived");
  }
  return *shot;
}

int largest(glm::ivec3 v) { return std::max({v.x, v.y, v.z}); }

glm::ivec4 pixel(const Screenshot& shot, glm::vec2 logical, float scale) {
  const glm::ivec2 at{logical * scale};
  const std::size_t i = ((static_cast<std::size_t>(at.y) * shot.width) + static_cast<std::size_t>(at.x)) * 4;
  return {shot.rgba[i], shot.rgba[i + 1], shot.rgba[i + 2], shot.rgba[i + 3]};
}

TEST(RenderViewTest, ASubtreeDrawnElsewhereLooksAsInPlaceAndTheInspectorShowsIt) {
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
  const flecs::entity root = world.entity("scene").set<Transform2D>({});
  spawn(root, Transform2D{.position = {600, 400}}, BoxVisual{.size = {1200, 800}, .color = {0.1F, 0.11F, 0.14F, 1}});
  const glm::vec4 green{0.2F, 0.6F, 0.3F, 1.0F};
  // A card from its top-left corner (its border's origin), 200x140 at (860, 130).
  const flecs::entity card = spawn(
      root, Transform2D{.position = {860, 130}},
      BoxVisual{.size = {200, 140}, .color = green, .pivot = {0, 0}, .cornerRadii = CornerRadii{12.0F}},
      BorderVisual{.size = {200, 140}, .width = 2.0F, .color = {0.9F, 0.9F, 0.9F, 1}},
      ShadowVisual{.offset = {0, 4}, .blur = 8.0F, .color = glm::vec4{0, 0, 0, 0.5F}});
  spawn(card, Transform2D{.position = {15, 30}}, TextVisual{.text = "Render view", .size = 18, .color = {1, 1, 1, 1}});
  spawn(card, Transform2D{.position = {140, 90}, .rotation = 0.4F},
        BoxVisual{.size = {60, 30}, .color = {0.9F, 0.4F, 0.1F, 0.6F}});
  const flecs::entity clips = spawn(card, Transform2D{.position = {10, 70}}, ClipsChildren{.size = {50, 40}});
  spawn(clips, Transform2D{.position = {40, 30}},
        BoxVisual{.size = {60, 60}, .color = {0.3F, 0.4F, 0.9F, 1}, .cornerRadii = CornerRadii{20.0F}});
  const float scale = window.contentScale();

  // In place at x 960, and again 600 to the left through drawSubtree: the same pixels.
  glm::mat3 shift{1.0F};
  shift[2] = glm::vec3{-600.0F, 0.0F, 1.0F};
  const Screenshot shot = capture(window, renderer, ui, root, [&] {
    drawSubtree(card, renderer, {.transform = shift, .order = effectiveDrawOrder(card)});
  });
  int maxError = 0;
  std::size_t differing = 0;
  for (float y = 110; y < 300; y += 1.0F / scale) {
    for (float x = 840; x < 1080; x += 1.0F / scale) {
      const glm::ivec4 a = pixel(shot, {x, y}, scale);
      const glm::ivec4 b = pixel(shot, {x - 600, y}, scale);
      const int error = std::max(largest(glm::abs(glm::ivec3{a} - glm::ivec3{b})), std::abs(a.w - b.w));
      maxError = std::max(maxError, error);
      differing += error != 0 ? 1U : 0U;
    }
  }
  std::printf("[ gpu      ] render view, drawSubtree against in place: %zu pixels differ, max error %d\n", differing,
              maxError);
  EXPECT_LE(maxError, 1);

  // The Inspector (in the page, at the left) shows the card in its render view: the card's
  // color where its plain middle-left part lands.
  dev::setEnabled(ui, true);
  dev::setSelectMode(ui, false);
  dev::select(ui, card);
  for (int i = 0; i < 20; ++i) {
    capture(window, renderer, ui, root);
  }
  const Screenshot inspector = capture(window, renderer, ui, root);
  const std::optional<glm::mat3> view = dev::renderViewTransform(ui);
  ASSERT_TRUE(view.has_value());
  const glm::vec2 plain = transformPoint(*view, glm::vec2{860 + 80, 130 + 126});
  const glm::ivec4 shown = pixel(inspector, plain, scale);
  std::printf("[ gpu      ] render view, zoom %.2f, card at (%.0f, %.0f): %d %d %d\n", (*view)[0][0], plain.x, plain.y,
              shown.r, shown.g, shown.b);
  const glm::ivec4 expected{glm::round(green * 255.0F)};
  EXPECT_LE(largest(glm::abs(glm::ivec3{shown} - glm::ivec3{expected})), 2);
  dev::setEnabled(ui, false);
  capture(window, renderer, ui, root);
}

}  // namespace
