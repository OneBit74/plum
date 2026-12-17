// Strokes through the real renderer, compared with the CPU port of the curve shader
// (curve_reference.hpp). Needs a GPU and a display, like the other GPU tests (label "gpu").
#include <gtest/gtest.h>

#include <cmath>
#include <cstdio>
#include <exception>
#include <memory>
#include <optional>
#include <vector>

#include <fruit/fruit.h>

#include "curve_reference.hpp"
#include "engine/platform/window_component.hpp"
#include "engine/render/affine2d.hpp"
#include "engine/render/renderer_component.hpp"

namespace {

using namespace engine;
namespace ref = engine::curve_reference;

fruit::Component<IRenderer, IWindow, IWindowSystem> getComponent() {
  return fruit::createComponent()
      .registerProvider([] { return WindowConfig{.title = "path render test", .width = 320, .height = 240, .visible = false}; })
      .install(getWindowComponent)
      .install(getRendererComponent);
}

// Strokes with every feature: joins, caps, dashes, stops, a turned transform.
std::vector<PathDraw> scene(const std::vector<Path>& paths) {
  std::vector<PathDraw> draws;
  draws.push_back({.path = &paths[0], .stroke = Stroke{.width = 14, .color = {1, 0.4F, 0.1F, 0.6F}, .join = LineJoin::Miter}});
  draws.push_back({.path = &paths[1],
                   .stroke = Stroke{.width = 10, .color = {0.2F, 0.6F, 1, 0.7F}, .cap = LineCap::Round},
                   .z = 1});
  draws.push_back({.path = &paths[2],
                   .stroke = Stroke{.width = 6, .cap = LineCap::Round, .dashes = {12, 8}, .dashOffset = 3},
                   .transform = rotationAround({160, 120}, 0.4F),
                   .z = 2});
  draws.push_back({.path = &paths[3],
                   .stroke = Stroke{.width = 1,
                                    .colors = {{0, {1, 0, 0, 1}}, {1, {0, 1, 0, 1}}},
                                    .widths = {{0, 2}, {0.5F, 16}, {1, 2}}},
                   .z = 3});
  return draws;
}

std::vector<Path> paths() {
  std::vector<Path> result(4);
  result[0].moveTo({20, 200}).lineTo({70, 40}).lineTo({120, 200}).lineTo({150, 120});
  const std::vector<glm::vec2> control{{150, 30}, {200, 120}, {250, 10}, {300, 90}, {260, 140}};
  result[1].bspline(control, 3);
  result[2].addCircle({230, 180}, 40);
  result[3].moveTo({20, 225}).cubicTo({100, 150}, {200, 300}, {300, 215});
  return result;
}

TEST(PathRenderTest, StrokesMatchTheCpuReference) {
  std::unique_ptr<fruit::Injector<IRenderer, IWindow, IWindowSystem>> injector;
  try {
    injector = std::make_unique<fruit::Injector<IRenderer, IWindow, IWindowSystem>>(getComponent);
  } catch (const std::exception& error) {
    GTEST_SKIP() << "no GPU or display: " << error.what();
  }
  IRenderer& renderer = injector->get<IRenderer&>();
  IWindow& window = injector->get<IWindow&>();
  const std::vector<Path> shapes = paths();
  const std::vector<PathDraw> draws = scene(shapes);

  std::optional<Screenshot> shot;
  for (int i = 0; i < 30 && !shot; ++i) {
    window.pollEvents();
    renderer.beginFrame(window.framebufferSize(), window.contentScale());
    renderer.drawBox({.center = {160, 120}, .size = {320, 240}, .color = {0, 0, 0, 1}, .z = -1});
    for (const PathDraw& draw : draws) {
      renderer.drawPath(draw);
    }
    if (i == 0) {
      renderer.requestScreenshot([&shot](const Screenshot& s) { shot = s; });
    }
    renderer.endFrame();
  }
  ASSERT_TRUE(shot.has_value());

  DrawList list;
  for (const PathDraw& draw : draws) {
    list.addStroke(draw);
  }
  list.build();
  const float scale = static_cast<float>(shot->width) / 320.0F;
  const auto expected = ref::render(list, static_cast<int>(shot->width), static_cast<int>(shot->height), scale);

  int off = 0;
  float worst = 0.0F;
  for (std::uint32_t y = 0; y < shot->height; ++y) {
    for (std::uint32_t x = 0; x < shot->width; ++x) {
      const glm::vec4 want = expected.at(static_cast<int>(x), static_cast<int>(y));  // over black
      const std::size_t at = (std::size_t{y} * shot->width + x) * 4;
      float diff = 0.0F;
      for (int c = 0; c < 3; ++c) {
        diff = std::max(diff, std::abs((static_cast<float>(shot->rgba[at + c]) / 255.0F) - want[c]));
      }
      worst = std::max(worst, diff);
      if (diff > 3.0F / 255.0F) {
        ++off;
      }
    }
  }
  const int total = static_cast<int>(shot->width * shot->height);
  std::printf("[ gpu      ] path strokes: %d of %d pixels off by more than 3/255 (worst %.3f), scale %.1f\n", off,
              total, static_cast<double>(worst), static_cast<double>(scale));
  EXPECT_LT(off, total / 1000);
}

}  // namespace
