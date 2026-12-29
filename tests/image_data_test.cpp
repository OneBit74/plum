// SPDX-License-Identifier: MPL-2.0
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "plum/render/image_data.hpp"
#include "test_paths.hpp"

namespace {

const std::filesystem::path kImages = plum::testing_support::testAssets() / "images";

std::array<int, 4> pixelAt(const plum::ImageData& image, std::uint32_t level, std::uint32_t x,
                           std::uint32_t y) {
  const std::size_t i = image.levelOffset(level) + ((std::size_t{y} * image.levelWidth(level) + x) * 4);
  return {image.pixels[i], image.pixels[i + 1], image.pixels[i + 2], image.pixels[i + 3]};
}

int premultiply(int channel, int alpha) { return ((channel * alpha) + 127) / 255; }

TEST(ImageDataTest, PremultipliesAndBuildsAFullMipChain) {
  // 4x2: level 0 4x2, level 1 2x1, level 2 1x1.
  const std::array<std::uint8_t, 32> pixels{
      255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255,
      255, 0, 0, 128, 0, 0, 0, 0, 10, 20, 30, 40, 200, 100, 50, 255};
  const plum::ImageData image = plum::makeImage(4, 2, pixels);

  ASSERT_EQ(image.mipCount, 3U);
  EXPECT_EQ(image.pixels.size(), (std::size_t{8} + 2 + 1) * 4);
  EXPECT_EQ(pixelAt(image, 0, 0, 1), (std::array<int, 4>{premultiply(255, 128), 0, 0, 128}));
  EXPECT_EQ(pixelAt(image, 0, 1, 1), (std::array<int, 4>{0, 0, 0, 0}));

  // Level 1, left texel: average of the premultiplied 2x2 block at the left.
  const int red = (255 + 0 + premultiply(255, 128) + 0 + 2) / 4;
  const int green = (0 + 255 + 0 + 0 + 2) / 4;
  const int alpha = (255 + 255 + 128 + 0 + 2) / 4;
  EXPECT_EQ(pixelAt(image, 1, 0, 0), (std::array<int, 4>{red, green, 0, alpha}));
  EXPECT_EQ(image.levelWidth(2), 1U);
  EXPECT_EQ(image.levelHeight(2), 1U);
}

TEST(ImageDataTest, SeveralThreadsCanDecodeAtOnce) {
  const plum::ImageData expected = plum::forLinearBlending(plum::loadImage(kImages / "icon-128.png"));
  std::vector<plum::ImageData> decoded(4);
  {
    std::vector<std::jthread> threads;
    for (plum::ImageData& image : decoded) {
      threads.emplace_back([&image] { image = plum::forLinearBlending(plum::loadImage(kImages / "icon-128.png")); });
    }
  }
  for (const plum::ImageData& image : decoded) {
    EXPECT_EQ(image.pixels, expected.pixels);
  }
}

TEST(ImageDataTest, ForLinearBlendingAlphaAndMipmapsWorkOnLight) {
  const std::array<std::uint8_t, 16> pixels{255, 255, 255, 255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255, 255};
  const plum::ImageData plain = plum::makeImage(2, 2, pixels);
  const plum::ImageData linear = plum::forLinearBlending(plain);
  EXPECT_EQ(plain.blending, plum::ColorBlending::Srgb);
  EXPECT_EQ(linear.blending, plum::ColorBlending::Linear);
  EXPECT_EQ(pixelAt(linear, 0, 0, 0), pixelAt(plain, 0, 0, 0));  // opaque pixels stay
  EXPECT_EQ(pixelAt(plain, 1, 0, 0), (std::array<int, 4>{128, 128, 128, 255}));
  EXPECT_EQ(pixelAt(linear, 1, 0, 0), (std::array<int, 4>{188, 188, 188, 255}));  // half the light

  const std::array<std::uint8_t, 4> orange{255, 128, 26, 128};
  const plum::ImageData glass = plum::forLinearBlending(plum::makeImage(1, 1, orange));
  for (std::size_t c = 0; c < 3; ++c) {
    const float light = plum::srgbToLinear(static_cast<float>(orange[c]) / 255.0F) * 128.0F / 255.0F;
    EXPECT_NEAR(static_cast<float>(glass.pixels[c]), plum::linearToSrgb(light) * 255.0F, 1.6F);
  }
  EXPECT_EQ(glass.pixels[3], 128);
  // Again, and with an atlas's margin: it stays what it is.
  EXPECT_EQ(plum::forLinearBlending(glass).pixels, glass.pixels);
  const plum::ImageData padded = plum::padImage(linear, 1, 4);
  EXPECT_EQ(padded.blending, plum::ColorBlending::Linear);
  EXPECT_EQ(pixelAt(padded, 1, 0, 0)[3], 255);
  // The 2x2 block at (2, 2): one texel of the image, white, and three repeats of it.
  EXPECT_EQ(pixelAt(padded, 1, 1, 1), (std::array<int, 4>{255, 255, 255, 255}));
}

TEST(ImageDataTest, RejectsMismatchedPixelData) {
  const std::array<std::uint8_t, 8> pixels{};
  EXPECT_THROW((void)plum::makeImage(4, 2, pixels), std::invalid_argument);
  EXPECT_THROW((void)plum::makeImage(0, 0, {}), std::invalid_argument);
}

TEST(ImageDataTest, DecodesPngToPremultipliedRgba) {
  // tools/make_test_images.py writes these straight-alpha values.
  const plum::ImageData image = plum::loadImage(kImages / "pixels-4x2.png");
  ASSERT_EQ(image.width, 4U);
  ASSERT_EQ(image.height, 2U);
  EXPECT_EQ(pixelAt(image, 0, 0, 0), (std::array<int, 4>{255, 0, 0, 255}));
  EXPECT_EQ(pixelAt(image, 0, 3, 0), (std::array<int, 4>{255, 255, 255, 255}));
  EXPECT_EQ(pixelAt(image, 0, 2, 1),
            (std::array<int, 4>{premultiply(10, 40), premultiply(20, 40), premultiply(30, 40), 40}));
  EXPECT_EQ(pixelAt(image, 0, 3, 1), (std::array<int, 4>{200, 100, 50, 255}));
}

// As a program that is still writing the file leaves it.
TEST(ImageDataTest, UnfinishedFilesDoNotCrash) {
  EXPECT_THROW((void)plum::decodeImage({}), std::runtime_error);
  std::ifstream file{kImages / "pixels-4x2.png", std::ios::binary};
  const std::string whole{std::istreambuf_iterator<char>{file}, {}};
  ASSERT_GT(whole.size(), 50U);
  for (std::size_t length = 0; length < whole.size() / 2; ++length) {
    const std::vector<char> start(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(length));  // of its own, for the sanitizer
    EXPECT_THROW((void)plum::decodeImage(std::as_bytes(std::span{start})), std::runtime_error) << length;
  }
}

// A folder opens like a file on macOS and Linux, and fails when it is read.
TEST(ImageDataTest, SaysWhenAFileCannotBeRead) {
  try {
    (void)plum::loadImage(kImages);
    FAIL() << "a folder is no image";
  } catch (const std::runtime_error& error) {
    EXPECT_THAT(error.what(), ::testing::HasSubstr("cannot read image"));
  }
}

TEST(ImageDataTest, FailsOnMissingFilesAndGarbage) {
  EXPECT_THROW((void)plum::loadImage(kImages / "does-not-exist.png"), std::runtime_error);
  const std::array<std::byte, 16> garbage{};
  EXPECT_THROW((void)plum::decodeImage(garbage), std::runtime_error);
  EXPECT_THROW((void)plum::imageFileSize(kImages / "does-not-exist.png"), std::runtime_error);
}

TEST(ImageDataTest, TellsAFilesSizeAlsoWhenItIsNoPng) {
  EXPECT_EQ(plum::imageFileSize(kImages / "pixels-4x2.png"), glm::uvec2(4, 2));
  // A TGA of 3 x 1 pixels: an 18-byte header (uncompressed true color, 32 bits), the pixels.
  std::array<char, 18 + 12> tga{};
  tga[2] = 2;
  tga[12] = 3;
  tga[14] = 1;
  tga[16] = 32;
  const std::filesystem::path file = std::filesystem::path{::testing::TempDir()} / "plum-size-test.tga";
  std::ofstream{file, std::ios::binary}.write(tga.data(), tga.size());
  EXPECT_EQ(plum::imageFileSize(file), glm::uvec2(3, 1));
  std::filesystem::remove(file);
}

// Files that end with their header: the pixels are not looked at.
TEST(ImageDataTest, TellsASizeFromTheHeaderAlone) {
  const std::filesystem::path file = std::filesystem::path{::testing::TempDir()} / "plum-header-test";
  const auto sizeOf = [&file](const std::vector<unsigned char>& bytes) {
    std::ofstream{file, std::ios::binary}.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return plum::imageFileSize(file);
  };
  std::ifstream png{kImages / "pixels-4x2.png", std::ios::binary};
  std::vector<unsigned char> pngStart(40);
  png.read(reinterpret_cast<char*>(pngStart.data()), 40);
  EXPECT_EQ(sizeOf(pngStart), glm::uvec2(4, 2));

  // BMP: 14 bytes for the file, 40 for the image; 300 x 200 pixels of 24 bits.
  std::vector<unsigned char> bmp(54);
  bmp[0] = 'B', bmp[1] = 'M', bmp[10] = 54, bmp[14] = 40;
  bmp[18] = 300 % 256, bmp[19] = 300 / 256, bmp[22] = 200, bmp[26] = 1, bmp[28] = 24;
  EXPECT_EQ(sizeOf(bmp), glm::uvec2(300, 200));

  // JPEG: the frame header (SOF0) of 640 x 480 pixels, three components.
  const std::vector<unsigned char> frame{0xFF, 0xC0, 0, 17, 8, 480 / 256, 480 % 256, 640 / 256, 640 % 256, 3, 1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1};
  std::vector<unsigned char> jpeg{0xFF, 0xD8};
  jpeg.insert(jpeg.end(), frame.begin(), frame.end());
  EXPECT_EQ(sizeOf(jpeg), glm::uvec2(640, 480));
  // As cameras write it: previews before it, more than what is read at first.
  jpeg = {0xFF, 0xD8};
  for (int i = 0; i < 2; ++i) {
    jpeg.insert(jpeg.end(), {0xFF, 0xE1, 0xFF, 0xFF});
    jpeg.resize(jpeg.size() + 0xFFFD);
  }
  jpeg.insert(jpeg.end(), frame.begin(), frame.end());
  EXPECT_EQ(sizeOf(jpeg), glm::uvec2(640, 480));

  EXPECT_THROW((void)sizeOf({'n', 'o', ' ', 'i', 'm', 'a', 'g', 'e'}), std::runtime_error);
  std::filesystem::remove(file);
}

}  // namespace
