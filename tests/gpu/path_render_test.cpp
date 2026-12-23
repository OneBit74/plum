// SPDX-License-Identifier: MPL-2.0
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
#include "test_windows.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/render/image_data.hpp"
#include "plum/render/renderer_component.hpp"

namespace {

using namespace plum;
namespace ref = plum::curve_reference;

fruit::Component<IRenderer, IWindow, IWindowSystem> getComponent() {
  return fruit::createComponent()
      .registerProvider([] { return WindowConfig{.title = "path render test", .width = 320, .height = 240, .visible = testing_support::testWindowsShown()}; })
      .install(getWindowComponent)
      .install(getRendererComponentWith, ColorBlending::Srgb);  // what the expected colors are mixed with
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

// Fills drawn with the text pipeline: inside, outside, holes, a stroke over its fill, and
// the same shape twice (one glyph).
TEST(PathRenderTest, FillsCoverTheirInsideUnderTheirStroke) {
  std::unique_ptr<fruit::Injector<IRenderer, IWindow, IWindowSystem>> injector;
  try {
    injector = std::make_unique<fruit::Injector<IRenderer, IWindow, IWindowSystem>>(getComponent);
  } catch (const std::exception& error) {
    GTEST_SKIP() << "no GPU or display: " << error.what();
  }
  IRenderer& renderer = injector->get<IRenderer&>();
  IWindow& window = injector->get<IWindow&>();
  Path ring;
  ring.addCircle({80, 120}, 60);
  ring.moveTo({80, 90}).lineTo({50, 120}).lineTo({80, 150}).lineTo({110, 120}).close();  // opposite: a hole
  Path star;
  for (int i = 0; i < 10; ++i) {
    const float angle = (static_cast<float>(i) * 0.6283F) - 1.5708F;
    const float radius = i % 2 == 0 ? 50.0F : 22.0F;
    const glm::vec2 p{230.0F + (radius * std::cos(angle)), 90.0F + (radius * std::sin(angle))};
    i == 0 ? star.moveTo(p) : star.lineTo(p);
  }
  star.close();

  std::optional<Screenshot> shot;
  for (int i = 0; i < 30 && !shot; ++i) {
    window.pollEvents();
    renderer.beginFrame(window.framebufferSize(), window.contentScale());
    renderer.drawBox({.center = {160, 120}, .size = {320, 240}, .color = {0, 0, 0, 1}, .z = -1});
    renderer.drawPath({.path = &ring, .fill = glm::vec4{1, 0, 0, 1}, .stroke = Stroke{.width = 8, .color = {0, 0, 1, 1}}});
    renderer.drawPath({.path = &star, .fill = glm::vec4{0, 1, 0, 1}});
    renderer.drawPath({.path = &star, .fill = glm::vec4{1, 1, 0, 1}, .transform = affine2D({0, 110})});
    if (i == 0) {
      renderer.requestScreenshot([&shot](const Screenshot& s) { shot = s; });
    }
    renderer.endFrame();
  }
  ASSERT_TRUE(shot.has_value());
  const float scale = static_cast<float>(shot->width) / 320.0F;
  const auto at = [&](float x, float y) {
    const std::size_t i = ((static_cast<std::size_t>(y * scale) * shot->width) + static_cast<std::size_t>(x * scale)) * 4;
    return glm::ivec3{shot->rgba[i], shot->rgba[i + 1], shot->rgba[i + 2]};
  };
  EXPECT_EQ(at(40, 120), glm::ivec3(255, 0, 0));    // inside the ring
  EXPECT_EQ(at(80, 120), glm::ivec3(0, 0, 0));      // the hole
  EXPECT_EQ(at(20, 120), glm::ivec3(0, 0, 255));    // the stroke over the fill's edge
  EXPECT_EQ(at(23, 120), glm::ivec3(0, 0, 255));   // (the stroke spans x 16..24)
  EXPECT_EQ(at(15, 120), glm::ivec3(0, 0, 0));      // outside
  EXPECT_EQ(at(230, 90), glm::ivec3(0, 255, 0));    // the star's middle
  EXPECT_EQ(at(230, 45), glm::ivec3(0, 255, 0));    // near its top tip
  EXPECT_EQ(at(250, 60), glm::ivec3(0, 0, 0));      // between two tips
  EXPECT_EQ(at(230, 200), glm::ivec3(255, 255, 0));  // the moved copy
  // Antialiased: some pixel along the star's edge is partly covered.
  int partial = 0;
  for (float x = 180; x < 280; x += 0.5F) {
    const glm::ivec3 c = at(x, 90);
    partial += c.g > 10 && c.g < 245 ? 1 : 0;
  }
  EXPECT_GT(partial, 0);
}

// An image bent along a path: copies repeat along it, the image's top on the left of travel.
TEST(PathRenderTest, ImagesBendAlongPaths) {
  std::unique_ptr<fruit::Injector<IRenderer, IWindow, IWindowSystem>> injector;
  try {
    injector = std::make_unique<fruit::Injector<IRenderer, IWindow, IWindowSystem>>(getComponent);
  } catch (const std::exception& error) {
    GTEST_SKIP() << "no GPU or display: " << error.what();
  }
  IRenderer& renderer = injector->get<IRenderer&>();
  IWindow& window = injector->get<IWindow&>();
  // 16 x 8: left half red, right half blue; the top row green.
  std::vector<std::uint8_t> pixels;
  for (int y = 0; y < 8; ++y) {
    for (int x = 0; x < 16; ++x) {
      const bool top = y == 0;
      pixels.insert(pixels.end(), {static_cast<std::uint8_t>(!top && x < 8 ? 255 : 0), static_cast<std::uint8_t>(top ? 255 : 0),
                                   static_cast<std::uint8_t>(!top && x >= 8 ? 255 : 0), 255});
    }
  }
  const ImageId image = renderer.addImage(makeImage(16, 8, pixels));
  Path straight;
  straight.moveTo({20, 60}).lineTo({300, 60});
  Path arc;
  arc.moveTo({20, 200}).quadTo({160, 80}, {300, 200});

  std::optional<Screenshot> shot;
  for (int i = 0; i < 30 && !shot; ++i) {
    window.pollEvents();
    renderer.beginFrame(window.framebufferSize(), window.contentScale());
    renderer.drawBox({.center = {160, 120}, .size = {320, 240}, .color = {0, 0, 0, 1}, .z = -1});
    renderer.drawPathImage({.path = &straight, .image = image, .width = 32, .repeat = 40});
    renderer.drawPathImage({.path = &arc, .image = image, .width = 20});  // repeat 0: every 40 (2:1 image)
    if (i == 0) {
      renderer.requestScreenshot([&shot](const Screenshot& s) { shot = s; });
    }
    renderer.endFrame();
  }
  ASSERT_TRUE(shot.has_value());
  const float scale = static_cast<float>(shot->width) / 320.0F;
  const auto at = [&](glm::vec2 p) {
    const std::size_t i = ((static_cast<std::size_t>(p.y * scale) * shot->width) + static_cast<std::size_t>(p.x * scale)) * 4;
    return glm::ivec3{shot->rgba[i], shot->rgba[i + 1], shot->rgba[i + 2]};
  };
  EXPECT_EQ(at({30, 62}), glm::ivec3(255, 0, 0));   // distance 10 of 40: the left half
  EXPECT_EQ(at({50, 62}), glm::ivec3(0, 0, 255));   // 30 of 40: the right half
  EXPECT_EQ(at({70, 62}), glm::ivec3(255, 0, 0));   // the next copy
  EXPECT_EQ(at({50, 45}), glm::ivec3(0, 255, 0));   // the top row, above the path
  EXPECT_EQ(at({50, 40}), glm::ivec3(0, 0, 0));     // outside the strip
  const FlatSubpath curve = flattenPath(arc)[0];
  for (const float distance : {10.0F, 30.0F, 90.0F, 110.0F}) {
    const PathSample sample = samplePath(curve, distance);
    const glm::vec2 below = sample.position - (glm::vec2{sample.tangent.y, -sample.tangent.x} * 3.0F);
    EXPECT_EQ(at(below), std::fmod(distance, 40.0F) < 20.0F ? glm::ivec3(255, 0, 0) : glm::ivec3(0, 0, 255)) << distance;
  }
}

}  // namespace
