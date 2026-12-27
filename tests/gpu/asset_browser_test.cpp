// SPDX-License-Identifier: MPL-2.0
// The Inspector's Assets panel on a GPU: a previewed image is drawn over its checkered
// backdrop, a previewed font as text. The Inspector is a window in the page (no window
// system), so no visible window opens. PLUM_ASSET_BROWSER_SHOTS=<directory> keeps the
// pictures (PPM). Needs a GPU and a display, like the other GPU tests (label "gpu").
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <string>

#include <flecs.h>

#include "plum/dev/dev_mode.hpp"
#include "plum/dev/inspector_parts.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/render/affine2d.hpp"
#include "gpu_app.hpp"

namespace {

using namespace plum;

// How many pixels of `area` (logical) differ from the pixel at its top-left corner.
int differing(const Screenshot& shot, const ClipRect& area, float scale) {
  const auto at = [&](int x, int y) { return &shot.rgba[((static_cast<std::size_t>(y) * shot.width) + static_cast<std::size_t>(x)) * 4]; };
  const glm::ivec2 lo{area.min * scale};
  const glm::ivec2 hi{area.max * scale};
  int count = 0;
  for (int y = lo.y; y < hi.y; ++y) {
    for (int x = lo.x; x < hi.x; ++x) {
      count += std::equal(at(x, y), at(x, y) + 3, at(lo.x, lo.y)) ? 0 : 1;
    }
  }
  return count;
}

class AssetBrowserGpuTest : public testing_support::GpuAppTest {
 protected:
  AssetBrowserGpuTest() : GpuAppTest("asset browser test", 1200, 800) {}

  // The picture once the panel is laid out and the preview fitted.
  Screenshot settled(const char* name) {
    for (int i = 0; i < 6; ++i) {
      frame();
    }
    const Screenshot shot = capture();
    if (const char* directory = std::getenv("PLUM_ASSET_BROWSER_SHOTS"); directory != nullptr) {
      std::ofstream file{std::string{directory} + "/" + name + ".ppm", std::ios::binary};
      file << "P6 " << shot.width << ' ' << shot.height << " 255\n";
      for (std::size_t i = 0; i + 3 < shot.rgba.size(); i += 4) {
        file.write(reinterpret_cast<const char*>(&shot.rgba[i]), 3);
      }
    }
    return shot;
  }
};

TEST_F(AssetBrowserGpuTest, PreviewsAnImageAndAFont) {
  const float scale = window->contentScale();
  dev::setEnabled(*ui, true);
  dev::selectAsset(*ui, "images/icon-128.png");
  static_cast<void>(settled("entities"));
  dev::inspectorWindow(*ui).world().each([](flecs::entity e, Tabs& tabs) {
    if (const auto assets = std::ranges::find(tabs.labels, std::string{"Assets"}); assets != tabs.labels.end()) {
      tabs.selected = static_cast<int>(assets - tabs.labels.begin());
      e.modified<Tabs>();
    }
  });
  const Screenshot image = settled("image");
  const flecs::entity pane = dev::assetPreview(*ui);
  flecs::entity shown;
  pane.world().each([&](flecs::entity e, const ImageVisual&) { shown = e; });
  ASSERT_TRUE(shown.is_valid());
  const glm::vec2 half = shown.get<ImageVisual>().size * 0.5F;
  const ClipRect at = transformedBounds(shown.get<WorldTransform2D>().matrix, -half, half);
  const int pixels = differing(image, at, scale);
  std::printf("[ gpu      ] asset browser, image preview %.0f px wide: %d pixels drawn\n", static_cast<double>(half.x * 2.0F), pixels);
  EXPECT_GT(pixels, 1000);

  dev::selectAsset(*ui, "fonts/NotoSansHebrew-Regular.ttf");
  const Screenshot font = settled("hebrew");
  const ClipRect lines = transformedBounds(pane.get<WorldTransform2D>().matrix, {20.0F, 80.0F},
                                           pane.get<LayoutRect>().size - 20.0F);
  EXPECT_GT(differing(font, lines, scale), 500);
  // The lines wrap at the pane's width: the largest takes several.
  flecs::entity largest;
  pane.world().each([&](flecs::entity e, const TextVisual& text) {
    if (text.size > 50.0F) {
      largest = e;
    }
  });
  ASSERT_TRUE(largest.is_valid());
  EXPECT_LE(largest.get<LayoutRect>().size.x, pane.get<LayoutRect>().size.x);
  EXPECT_GT(largest.get<LayoutRect>().size.y, 2.0F * largest.get<TextVisual>().size);
  dev::selectAsset(*ui, "fonts/Inter-Regular.ttf");
  static_cast<void>(settled("inter"));
  dev::selectAsset(*ui, "fonts/NotoSansCJK-Regular.otf");
  static_cast<void>(settled("cjk"));
}

}  // namespace
