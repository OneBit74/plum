#include "engine/render/image_data.hpp"

#include <algorithm>
#include <bit>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

#include <bimg/decode.h>
#include <bx/allocator.h>

namespace engine {
namespace {

std::uint32_t mipCountFor(std::uint32_t width, std::uint32_t height) {
  return static_cast<std::uint32_t>(std::bit_width(std::max(width, height)));
}

// Appends the next mip level by averaging 2x2 blocks of the previous one (premultiplied,
// so the average is correct for color and alpha alike). Odd edges reuse the last texel.
void appendHalfLevel(std::vector<std::uint8_t>& pixels, std::size_t sourceOffset,
                     std::uint32_t sourceWidth, std::uint32_t sourceHeight) {
  const std::uint32_t width = std::max(1U, sourceWidth >> 1U);
  const std::uint32_t height = std::max(1U, sourceHeight >> 1U);
  const std::size_t destination = pixels.size();
  pixels.resize(destination + (std::size_t{width} * height * 4));

  auto at = [&](std::uint32_t x, std::uint32_t y, std::uint32_t channel) {
    x = std::min(x, sourceWidth - 1);
    y = std::min(y, sourceHeight - 1);
    return static_cast<std::uint32_t>(
        pixels[sourceOffset + ((std::size_t{y} * sourceWidth + x) * 4) + channel]);
  };
  for (std::uint32_t y = 0; y < height; ++y) {
    for (std::uint32_t x = 0; x < width; ++x) {
      for (std::uint32_t c = 0; c < 4; ++c) {
        const std::uint32_t sum = at(2 * x, 2 * y, c) + at((2 * x) + 1, 2 * y, c) +
                                  at(2 * x, (2 * y) + 1, c) + at((2 * x) + 1, (2 * y) + 1, c);
        pixels[destination + ((std::size_t{y} * width + x) * 4) + c] =
            static_cast<std::uint8_t>((sum + 2) / 4);
      }
    }
  }
}

}  // namespace

std::uint32_t ImageData::levelWidth(std::uint32_t level) const {
  return std::max(1U, width >> level);
}

std::uint32_t ImageData::levelHeight(std::uint32_t level) const {
  return std::max(1U, height >> level);
}

std::size_t ImageData::levelOffset(std::uint32_t level) const {
  std::size_t offset = 0;
  for (std::uint32_t i = 0; i < level; ++i) {
    offset += std::size_t{levelWidth(i)} * levelHeight(i) * 4;
  }
  return offset;
}

ImageData makeImage(std::uint32_t width, std::uint32_t height,
                    std::span<const std::uint8_t> straightRgba) {
  if (width == 0 || height == 0 || straightRgba.size() != std::size_t{width} * height * 4) {
    throw std::invalid_argument("makeImage: pixel data does not match width * height * 4");
  }
  ImageData image{.width = width, .height = height, .mipCount = mipCountFor(width, height),
                  .pixels = {}};
  image.pixels.reserve(std::size_t{width} * height * 4 * 4 / 3 + 4);
  image.pixels.resize(straightRgba.size());
  for (std::size_t i = 0; i < straightRgba.size(); i += 4) {
    const std::uint32_t alpha = straightRgba[i + 3];
    for (std::size_t c = 0; c < 3; ++c) {
      image.pixels[i + c] = static_cast<std::uint8_t>((straightRgba[i + c] * alpha + 127) / 255);
    }
    image.pixels[i + 3] = static_cast<std::uint8_t>(alpha);
  }
  for (std::uint32_t level = 1; level < image.mipCount; ++level) {
    appendHalfLevel(image.pixels, image.levelOffset(level - 1), image.levelWidth(level - 1),
                    image.levelHeight(level - 1));
  }
  return image;
}

ImageData decodeImage(std::span<const std::byte> encoded) {
  bx::DefaultAllocator allocator;
  bimg::ImageContainer* container = bimg::imageParse(
      &allocator, encoded.data(), static_cast<std::uint32_t>(encoded.size()),
      bimg::TextureFormat::RGBA8);
  if (container == nullptr) {
    throw std::runtime_error("decodeImage: not a readable image");
  }
  const std::uint32_t width = container->m_width;
  const std::uint32_t height = container->m_height;
  const std::span<const std::uint8_t> level0{static_cast<const std::uint8_t*>(container->m_data),
                                             std::size_t{width} * height * 4};
  ImageData image;
  try {
    image = makeImage(width, height, level0);
  } catch (...) {
    bimg::imageFree(container);
    throw;
  }
  bimg::imageFree(container);
  return image;
}

ImageData loadImage(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    throw std::runtime_error("cannot open image: " + path.string());
  }
  const std::vector<char> bytes{std::istreambuf_iterator<char>(file), {}};
  try {
    return decodeImage(std::as_bytes(std::span{bytes}));
  } catch (const std::runtime_error& error) {
    throw std::runtime_error(path.string() + ": " + error.what());
  }
}

}  // namespace engine
