// SPDX-License-Identifier: MPL-2.0
// Images through the whole path (cache, scene, atlas, shader) on a GPU: the file with twice
// the pixels in a window of that scale, nine slices, files that change while they are shown
// (and fonts). Needs a GPU and a display, like the other GPU tests
// (label "gpu").
#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

#include "plum/core/message.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/render/image_data.hpp"
#include "gpu_app.hpp"

namespace {

using namespace plum;

class ImagesGpuTest : public testing_support::GpuAppTest {
 protected:
  ImagesGpuTest() : GpuAppTest("images test", 400, 300) {}

  // The color at a place in logical pixels.
  [[nodiscard]] glm::ivec3 at(const Screenshot& shot, glm::vec2 place) const {
    const glm::uvec2 pixel{place * contentScale.value_or(window->contentScale())};
    const std::uint8_t* p = &shot.rgba[((std::size_t{pixel.y} * shot.width) + pixel.x) * 4];
    return {p[0], p[1], p[2]};
  }
};

TEST_F(ImagesGpuTest, AWindowDrawsTheFileForItsScale) {
  spawn(root, Transform2D{.position = {10, 10}}, ImageVisual{.path = "images/density.png", .pivot = {0, 0}});
  const glm::vec2 left{13, 34};  // the tile's left edge, outside its text
  const glm::ivec3 ordinary{62, 92, 170};
  const glm::ivec3 fine{38, 140, 104};
  contentScale = 1.0F;
  frame();
  EXPECT_EQ(at(capture(), left), ordinary);
  contentScale = 2.0F;
  frame();  // needs the other file, for the first time
  const Screenshot shot = capture();
  EXPECT_EQ(at(shot, left), fine);
  EXPECT_NE(at(shot, {59, 34}), fine);  // as large as before: 48 pixels from 10 on
  EXPECT_EQ(at(shot, {55, 34}), fine);
  contentScale = 1.0F;
  frame();
  EXPECT_EQ(at(capture(), left), ordinary);
}

TEST_F(ImagesGpuTest, ASlicedImageKeepsItsCorners) {
  // frame.png: 32 x 32, a rivet at (5.5, 5.5) in each corner, a dark plate from 8 on.
  spawn(root, Transform2D{.position = {10, 10}},
        ImageVisual{.path = "images/frame.png", .size = {200, 120}, .pivot = {0, 0}, .slices = {11, 11, 11, 11}});
  // A quarter turn and in a wide window: its corners stay as they are, too.
  spawn(root, Transform2D{.position = {390, 10}, .rotation = std::numbers::pi_v<float> / 2.0F},
        ImageVisual{.path = "images/frame.png", .size = {120, 60}, .pivot = {0, 0}, .slices = {11, 11, 11, 11}});
  const auto isRivet = [](glm::ivec3 c) { return c.r < 145 && c.r > c.b + 40; };
  const glm::ivec3 plate{38, 42, 54};
  for (const float scale : {1.0F, 2.0F}) {
    contentScale = scale;
    frame();
    const Screenshot shot = capture();
    const float right = static_cast<float>(shot.width) / scale;  // at 1 the window is more logical pixels wide
    ASSERT_GE(right, 200.0F);
    // The far corners of the first (200 x 120 at 10, 10), as in the image.
    EXPECT_TRUE(isRivet(at(shot, {15.5F, 15.5F}))) << scale;
    EXPECT_TRUE(isRivet(at(shot, {15.5F, 124.5F}))) << scale;
    EXPECT_FALSE(isRivet(at(shot, {15.5F, 70}))) << scale;
    EXPECT_EQ(at(shot, {110, 70}), plate) << scale;
    EXPECT_EQ(at(shot, {21.5F, 21.5F}), plate) << scale;
    if (right >= 390.0F) {
      EXPECT_TRUE(isRivet(at(shot, {204.5F, 15.5F})));
      EXPECT_TRUE(isRivet(at(shot, {384.5F, 15.5F})));
      EXPECT_TRUE(isRivet(at(shot, {335.5F, 124.5F})));
      EXPECT_EQ(at(shot, {360, 70}), plate);
    }
  }
}

TEST_F(ImagesGpuTest, AnotherScaleDrawsTheSameQuadsAnew) {
  spawn(root, Transform2D{.position = {60, 60}}, BoxVisual{.size = {80, 80}, .color = {1, 0, 0, 1}});
  contentScale = 1.0F;
  frame();
  frame();
  EXPECT_EQ(at(capture(), {95, 95}).r, 255);
  contentScale = 2.0F;  // in a framebuffer of the same size
  frame();
  EXPECT_EQ(at(capture(), {95, 95}).r, 255);
}

TEST_F(ImagesGpuTest, RepeatedCopiesMeetWithoutASeam) {
  // 12 x 12: a red border of 4 around a blue middle, which would shine through where copies meet.
  std::vector<std::uint8_t> pixels;
  for (int y = 0; y < 12; ++y) {
    for (int x = 0; x < 12; ++x) {
      const bool middle = x >= 4 && x < 8 && y >= 4 && y < 8;
      const std::array<std::uint8_t, 4> color = middle ? std::array<std::uint8_t, 4>{0, 40, 250, 255} : std::array<std::uint8_t, 4>{250, 40, 0, 255};
      pixels.insert(pixels.end(), color.begin(), color.end());
    }
  }
  const ImageHandle picture = ImageHandle::borrowed(renderer->addImage(makeImage(12, 12, pixels)), {12, 12});
  const flecs::entity e = spawn(root, ImageVisual{.image = picture, .size = {101, 90}, .slices = {4, 4, 4, 4}});
  for (const ImageRepeat repeat : {ImageRepeat::Repeat, ImageRepeat::Round}) {
    e.ensure<ImageVisual>().repeatX = repeat;
    e.ensure<ImageVisual>().repeatY = repeat;
    for (const float turned : {0.0F, 0.4F}) {
      for (const float scale : {0.8F, 1.0F, 1.5F, 2.0F}) {
        e.set<Transform2D>({.position = {70.3F, 70}, .rotation = turned});
        contentScale = scale;
        frame();
        const Screenshot shot = capture();
        int reddish = 0;
        for (float y = 44; y < 96; y += 1.0F / scale) {
          for (float x = 44; x < 96; x += 1.0F / scale) {
            reddish += at(shot, {x + 0.1F, y + 0.1F}).r > 3 ? 1 : 0;
          }
        }
        EXPECT_EQ(reddish, 0) << "scale " << scale << ", turned by " << turned;
      }
    }
  }
}

TEST_F(ImagesGpuTest, ARoundedImageShowsWhatIsBehindItsCorners) {
  const ImageHandle red = ImageHandle::borrowed(renderer->addImage(makeImage(1, 1, std::array<std::uint8_t, 4>{200, 30, 40, 255})), {1, 1});
  const glm::ivec3 color{200, 30, 40};
  spawn(root, Transform2D{.position = {60, 60}}, ImageVisual{.image = red, .size = {80, 80}, .cornerRadii = glm::vec4{40}});
  // A quarter turn clockwise: its rounded top left corner is at the top right.
  spawn(root, Transform2D{.position = {160, 60}, .rotation = std::numbers::pi_v<float> / 2.0F},
        ImageVisual{.image = red, .size = {80, 80}, .cornerRadii = {40, 0, 0, 0}});
  for (const float scale : {1.0F, 2.0F}) {
    contentScale = scale;
    frame();
    const Screenshot shot = capture();
    const glm::ivec3 behind = at(shot, {110, 130});
    ASSERT_NE(behind, color);
    EXPECT_EQ(at(shot, {60, 60}), color);
    EXPECT_EQ(at(shot, {60, 22}), color) << "a circle reaches its sides";
    for (const glm::vec2 corner : {glm::vec2{28, 28}, glm::vec2{92, 28}, glm::vec2{28, 92}, glm::vec2{92, 92}}) {
      EXPECT_EQ(at(shot, corner), behind) << corner.x << ", " << corner.y;
    }
    EXPECT_EQ(at(shot, {192, 28}), behind);
    EXPECT_EQ(at(shot, {128, 28}), color);
    EXPECT_EQ(at(shot, {192, 92}), color);
  }
}

// Files that change under what shows them, with partial redraws and kept frames: what is on
// the screen must be as if they had been so from the start.
class ChangedFilesGpuTest : public ImagesGpuTest {
 protected:
  void SetUp() override {
    ImagesGpuTest::SetUp();
    folder = std::filesystem::path{::testing::TempDir()} /
             ("plum_changed_files_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(folder);
  }
  void TearDown() override { std::filesystem::remove_all(folder); }

  // A TGA file in one color.
  void paint(const std::string& name, int size, glm::ivec3 color) const {
    std::string bytes(18, '\0');
    bytes[2] = 2;
    bytes[12] = static_cast<char>(size);
    bytes[14] = static_cast<char>(size);
    bytes[16] = 24;
    for (int i = 0; i < size * size; ++i) {
      bytes += {static_cast<char>(color.b), static_cast<char>(color.g), static_cast<char>(color.r)};
    }
    std::ofstream{folder / name, std::ios::binary} << bytes;
  }
  [[nodiscard]] std::string file(const std::string& name) const { return (folder / name).string(); }
  // Frames until nothing changes any more: kept ones.
  void rest() {
    for (int i = 0; i < 4; ++i) {
      frame();
    }
  }

  std::filesystem::path folder;
};

TEST_F(ChangedFilesGpuTest, AnImageReadAgainIsDrawnAnew) {
  paint("tile.tga", 40, {200, 30, 40});
  spawn(root, Transform2D{.position = {10, 10}}, ImageVisual{.path = file("tile.tga"), .pivot = {0, 0}});
  spawn(root, Transform2D{.position = {200, 10}}, BoxVisual{.size = {40, 40}});
  rest();
  EXPECT_FALSE(renderer->stats().presented) << "nothing changed: the frame was kept";
  EXPECT_EQ(at(capture(), {30, 30}), glm::ivec3(200, 30, 40));
  // The same size and place, other pixels: what a hash of the quads alone would not see.
  paint("tile.tga", 40, {20, 160, 220});
  const flecs::world world = root.world();
  EXPECT_TRUE(imageCache(world)->reload(file("tile.tga")));
  rest();
  const Screenshot partly = capture();
  EXPECT_EQ(at(partly, {30, 30}), glm::ivec3(20, 160, 220));
  renderer->setPartialRedraw(false);
  frame();
  EXPECT_EQ(capture().rgba, partly.rgba);
}

TEST_F(ChangedFilesGpuTest, AFontReadAgainIsDrawnAnew) {
  const std::filesystem::path fonts = std::filesystem::path{PLUM_TEST_ASSETS_DIR} / "fonts";
  constexpr auto kOver = std::filesystem::copy_options::overwrite_existing;
  std::filesystem::copy_file(fonts / "Inter-Regular.ttf", folder / "text.ttf");
  const auto text = [&](float y, const std::string& path) {
    return spawn(root, Transform2D{.position = {10, y}}, TextVisual{.fontPath = path, .text = "Hello 123", .size = 30});
  };
  const flecs::entity changing = text(10, file("text.ttf"));
  rest();
  const Screenshot before = capture();
  std::filesystem::copy_file(fonts / "NotoSansCJK-Regular.otf", folder / "text.ttf", kOver);
  const flecs::world world = root.world();
  EXPECT_TRUE(fontCache(world)->reload(file("text.ttf")));
  rest();
  const Screenshot after = capture();
  EXPECT_NE(after.rgba, before.rgba);
  // As the same text in the other font from its own file.
  changing.destruct();
  text(10, "fonts/NotoSansCJK-Regular.otf");
  rest();
  EXPECT_EQ(capture().rgba, after.rgba);
}

TEST_F(ImagesGpuTest, PartsOfATextHaveTheirOwnColors) {
  const FontId font = renderer->addFont(std::make_shared<SlugFont>(FontFace{std::filesystem::path{PLUM_TEST_ASSETS_DIR} / "fonts/Inter-Regular.ttf"}));
  const std::array colors{TextColorRange{.begin = 1, .end = 3, .color = {1, 0, 0, 1}}, TextColorRange{.begin = 2, .end = 3, .color = {0, 0, 1, 1}}};
  const Screenshot shot = capture({}, [&] {
    renderer->drawText({.font = font, .utf8 = "||||", .position = {20, 80}, .size = 60, .color = {0, 1, 0, 1}, .colors = colors});
  });
  std::vector<glm::ivec3> bars;  // the color of each bar's middle, from left to right
  bool inside = false;
  for (float x = 10.5F; x < 200.0F; x += 0.5F) {
    const glm::ivec3 c = at(shot, {x, 60.0F});
    const bool full = std::max({c.r, c.g, c.b}) > 250 && c.r + c.g + c.b < 300;
    if (full && !inside) {
      bars.push_back(c);
    }
    inside = full;
  }
  ASSERT_EQ(bars.size(), 4U);
  EXPECT_GT(bars[0].g, 250);
  EXPECT_GT(bars[1].r, 250);
  EXPECT_GT(bars[2].b, 250);  // the last range over it counts
  EXPECT_GT(bars[3].g, 250);
}

TEST_F(ImagesGpuTest, PartsOfATextHaveTheirOwnFonts) {
  const std::filesystem::path fonts = std::filesystem::path{PLUM_TEST_ASSETS_DIR} / "fonts";
  const FontId inter = renderer->addFont(std::make_shared<SlugFont>(FontFace{fonts / "Inter-Regular.ttf"}));
  const FontId other = renderer->addFont(std::make_shared<SlugFont>(FontFace{fonts / "NotoSansArabic-Regular.ttf"}));  // has digits
  const auto draw = [&](FontId font, std::vector<TextFontRange> parts) {
    return capture({}, [&] {
      renderer->drawText({.font = font, .utf8 = "247", .position = {20, 80}, .size = 40, .color = {1, 1, 1, 1}, .fonts = parts});
    });
  };
  const Screenshot plain = draw(inter, {});
  const Screenshot whole = draw(inter, {{.begin = 0, .end = 3, .font = other}});
  EXPECT_NE(whole.rgba, plain.rgba);
  EXPECT_NE(draw(inter, {{.begin = 1, .end = 2, .font = other}}).rgba, whole.rgba);
  // An unknown font: the text's.
  EXPECT_EQ(draw(inter, {{.begin = 0, .end = 3, .font = static_cast<FontId>(9999)}}).rgba, plain.rgba);
}

TEST_F(ImagesGpuTest, EveryWarningIsGivenOnceAndNoneHidesAnother) {
  std::vector<std::string> said;
  setMessageHandler([&said](const Message& message) {
    if (message.source == "renderer") {
      said.emplace_back(message.text);
    }
  });
  const FontId font = renderer->addFont(std::make_shared<SlugFont>(FontFace{std::filesystem::path{PLUM_TEST_ASSETS_DIR} / "fonts/Inter-Regular.ttf"}));
  const std::vector<std::uint8_t> pixel{255, 255, 255, 255};
  const ImageId image = renderer->addImage(makeImage(1, 1, pixel));
  ASSERT_TRUE(renderer->removeFont(font));
  ASSERT_TRUE(renderer->removeImage(image));
  for (int i = 0; i < 2; ++i) {
    (void)capture({}, [&] {
      renderer->drawText({.font = font, .utf8 = "H", .position = {10, 60}, .size = 40, .color = {1, 1, 1, 1}});
      renderer->drawImage({.image = image, .center = {50, 50}, .size = {20, 20}});
    });
  }
  setMessageHandler({});
  EXPECT_EQ(said, (std::vector<std::string>{"text with unknown or removed font skipped", "image with unknown or removed id skipped"}));
}

// What the renderer itself does (the caches call it when the last handle goes).
TEST_F(ImagesGpuTest, ARemovedFontDrawsWhatIsQueuedAndThenNothing) {
  const std::filesystem::path fonts = std::filesystem::path{PLUM_TEST_ASSETS_DIR} / "fonts";
  const FontId first = renderer->addFont(std::make_shared<SlugFont>(FontFace{fonts / "Inter-Regular.ttf"}));
  const FontId kept = renderer->addFont(std::make_shared<SlugFont>(FontFace{fonts / "Inter-Regular.ttf"}));
  const auto draw = [&](FontId font, float y) {
    renderer->drawText({.font = font, .utf8 = "HHHH", .position = {10, y}, .size = 40, .color = {1, 1, 1, 1}});
  };
  const auto lit = [&](const Screenshot& shot, int from, int to) {
    int count = 0;
    for (int y = from; y < to; ++y) {
      for (int x = 10; x < 120; ++x) {
        count += at(shot, {(static_cast<float>(x) + 0.5F), static_cast<float>(y) + 0.5F}).r > 200 ? 1 : 0;
      }
    }
    return count;
  };
  const int before = lit(capture({}, [&] { draw(first, 60); }), 20, 70);
  ASSERT_GT(before, 100);
  bool removed = false;
  const Screenshot queued = capture({}, [&] {
    if (!removed) {
      draw(first, 60);
      removed = renderer->removeFont(first);
    }
  });
  EXPECT_TRUE(removed);
  EXPECT_EQ(lit(queued, 20, 70), before) << "text queued before still draws";
  EXPECT_EQ(renderer->font(first), nullptr);
  EXPECT_FALSE(renderer->removeFont(first)) << "once";
  const Screenshot after = capture({}, [&] {
    draw(first, 60);
    draw(kept, 160);
  });
  EXPECT_EQ(lit(after, 20, 70), 0);
  EXPECT_EQ(lit(after, 120, 170), before) << "the other font stays";
}

}  // namespace
