// SPDX-License-Identifier: MPL-2.0
#include "plum/render/image_data.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <expected>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

#include <bimg/decode.h>
#include <bx/allocator.h>
#include <bx/error.h>

#include "plum/core/file.hpp"

namespace plum {
namespace {

std::uint32_t mipCountFor(std::uint32_t width, std::uint32_t height) {
  return static_cast<std::uint32_t>(std::bit_width(std::max(width, height)));
}

// sRGB bytes to light and back, as tables: mipmaps convert every pixel.
struct LightTables {
  static constexpr std::size_t kSteps = 16384;  // a quarter of a byte step at the steep dark end
  std::array<float, 256> light{};
  std::array<std::uint8_t, kSteps + 1> byte{};

  LightTables() {
    for (std::size_t i = 0; i < light.size(); ++i) {
      light[i] = srgbToLinear(static_cast<float>(i) / 255.0F);
    }
    for (std::size_t i = 0; i < byte.size(); ++i) {
      byte[i] = static_cast<std::uint8_t>(std::lround(linearToSrgb(static_cast<float>(i) / static_cast<float>(kSteps)) * 255.0F));
    }
  }
  [[nodiscard]] std::uint8_t toByte(float value) const {
    return byte[static_cast<std::size_t>(std::lround(std::clamp(value, 0.0F, 1.0F) * static_cast<float>(kSteps)))];
  }
};

const LightTables& lightTables() {
  static const LightTables tables;
  return tables;
}

// Appends the next mip level by averaging 2x2 blocks of the previous one (premultiplied,
// so the average is correct for color and alpha alike). Odd edges reuse the last texel.
void appendHalfLevel(std::vector<std::uint8_t>& pixels, std::size_t sourceOffset,
                     std::uint32_t sourceWidth, std::uint32_t sourceHeight, ColorBlending blending) {
  const LightTables* const tables = blending == ColorBlending::Linear ? &lightTables() : nullptr;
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
        const std::array<std::uint32_t, 4> four{at(2 * x, 2 * y, c), at((2 * x) + 1, 2 * y, c),
                                                at(2 * x, (2 * y) + 1, c), at((2 * x) + 1, (2 * y) + 1, c)};
        std::uint8_t& out = pixels[destination + ((std::size_t{y} * width + x) * 4) + c];
        if (tables != nullptr && c < 3) {
          const std::array<float, 256>& light = tables->light;
          out = tables->toByte((light[four[0]] + light[four[1]] + light[four[2]] + light[four[3]]) * 0.25F);
        } else {
          out = static_cast<std::uint8_t>((four[0] + four[1] + four[2] + four[3] + 2) / 4);
        }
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

namespace {

void checkSize(std::uint32_t width, std::uint32_t height, std::size_t bytes) {
  if (width == 0 || height == 0 || bytes != std::size_t{width} * height * 4) {
    throw std::invalid_argument("image: pixel data does not match width * height * 4");
  }
}

// Takes premultiplied level-0 pixels and appends the mip chain.
ImageData withMips(std::uint32_t width, std::uint32_t height, std::vector<std::uint8_t> level0,
                   ColorBlending blending = ColorBlending::Srgb) {
  ImageData image{.width = width, .height = height, .mipCount = mipCountFor(width, height), .pixels = std::move(level0), .blending = blending};
  image.pixels.reserve((image.pixels.size() * 4 / 3) + 4);
  for (std::uint32_t level = 1; level < image.mipCount; ++level) {
    appendHalfLevel(image.pixels, image.levelOffset(level - 1), image.levelWidth(level - 1),
                    image.levelHeight(level - 1), blending);
  }
  return image;
}

}  // namespace

ImageData makeImage(std::uint32_t width, std::uint32_t height,
                    std::span<const std::uint8_t> straightRgba) {
  checkSize(width, height, straightRgba.size());
  std::vector<std::uint8_t> premultiplied(straightRgba.size());
  for (std::size_t i = 0; i < straightRgba.size(); i += 4) {
    const std::uint32_t alpha = straightRgba[i + 3];
    for (std::size_t c = 0; c < 3; ++c) {
      premultiplied[i + c] = static_cast<std::uint8_t>((straightRgba[i + c] * alpha + 127) / 255);
    }
    premultiplied[i + 3] = static_cast<std::uint8_t>(alpha);
  }
  return withMips(width, height, std::move(premultiplied));
}

ImageData makePremultipliedImage(std::uint32_t width, std::uint32_t height,
                                 std::span<const std::uint8_t> premultipliedRgba) {
  checkSize(width, height, premultipliedRgba.size());
  return withMips(width, height, {premultipliedRgba.begin(), premultipliedRgba.end()});
}

ImageData padImage(const ImageData& image, std::uint32_t gutter, std::uint32_t alignment) {
  if (alignment == 0) {
    throw std::invalid_argument("padImage: alignment must be positive");
  }
  auto roundUp = [alignment](std::uint32_t v) { return ((v + alignment - 1) / alignment) * alignment; };
  const std::uint32_t width = roundUp(image.width + (2 * gutter));
  const std::uint32_t height = roundUp(image.height + (2 * gutter));
  std::vector<std::uint8_t> pixels(std::size_t{width} * height * 4);
  for (std::uint32_t y = 0; y < height; ++y) {
    const std::uint32_t sy = std::min(image.height - 1, y > gutter ? y - gutter : 0U);
    for (std::uint32_t x = 0; x < width; ++x) {
      const std::uint32_t sx = std::min(image.width - 1, x > gutter ? x - gutter : 0U);
      const std::size_t from = (std::size_t{sy} * image.width + sx) * 4;
      std::copy_n(&image.pixels[from], 4, &pixels[(std::size_t{y} * width + x) * 4]);
    }
  }
  return withMips(width, height, std::move(pixels), image.blending);
}

ImageData forLinearBlending(const ImageData& image) {
  if (image.blending == ColorBlending::Linear) {
    return image;
  }
  const LightTables& tables = lightTables();
  std::vector<std::uint8_t> level0(image.pixels.begin(),
                                   image.pixels.begin() + static_cast<std::ptrdiff_t>(std::size_t{image.width} * image.height * 4));
  for (std::size_t i = 0; i < level0.size(); i += 4) {
    const std::uint32_t alpha = level0[i + 3];
    if (alpha == 0 || alpha == 255) {
      continue;
    }
    for (std::size_t c = 0; c < 3; ++c) {
      const std::uint32_t straight = std::min(((level0[i + c] * 255U) + (alpha / 2)) / alpha, 255U);
      level0[i + c] = tables.toByte(tables.light[straight] * static_cast<float>(alpha) / 255.0F);
    }
  }
  return withMips(image.width, image.height, std::move(level0), ColorBlending::Linear);
}

namespace {

// For OpenEXR files: bimg's decoder for them (tinyexr) fills tables on first use, without a lock.
// The other decoders write to nothing shared.
std::unique_lock<std::mutex> lockForDecoding(std::span<const std::byte> encoded) {
  static std::mutex mutex;
  constexpr std::array kExr{std::byte{0x76}, std::byte{0x2f}, std::byte{0x31}, std::byte{0x01}};
  return std::ranges::starts_with(encoded, kExr) ? std::unique_lock{mutex} : std::unique_lock<std::mutex>{};
}

}  // namespace

ImageData decodeImage(std::span<const std::byte> encoded) {
  if (encoded.empty()) {  // bimg reads from it all the same
    throw std::runtime_error("decodeImage: no data (an empty file?)");
  }
  bx::DefaultAllocator allocator;
  std::unique_lock<std::mutex> lock = lockForDecoding(encoded);
  bimg::ImageContainer* container = bimg::imageParse(
      &allocator, encoded.data(), static_cast<std::uint32_t>(encoded.size()),
      bimg::TextureFormat::RGBA8);
  lock = {};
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
  const std::expected<std::vector<char>, std::error_code> bytes = detail::readFile<std::vector<char>>(path);
  if (!bytes) {
    throw std::runtime_error("cannot read image: " + pathText(path) + ": " + bytes.error().message());
  }
  try {
    return decodeImage(std::as_bytes(std::span{*bytes}));
  } catch (const std::runtime_error& error) {
    throw std::runtime_error(pathText(path) + ": " + error.what());
  }
}

namespace {

// C stdio rather than iostreams: smaller in WebAssembly, and libc++'s basic_filebuf
// trapped there ("null function") when constructed inside exception handling.
using File = std::unique_ptr<std::FILE, int (*)(std::FILE*)>;

// What a file's header says, if this much of the file has all of it.
std::optional<glm::uvec2> sizeFromHeader(std::span<const std::byte> start) {
  if (start.empty()) {
    return std::nullopt;
  }
  bx::DefaultAllocator allocator;
  bx::Error error;
  bimg::ImageContainer header{};
  const std::unique_lock<std::mutex> lock = lockForDecoding(start);
  if (!bimg::imageParseInfo(&allocator, header, start.data(), static_cast<std::uint32_t>(start.size()), &error) ||
      header.m_width == 0 || header.m_height == 0) {
    return std::nullopt;
  }
  return glm::uvec2{header.m_width, header.m_height};
}

}  // namespace

glm::uvec2 imageFileSize(const std::filesystem::path& path) {
  std::vector<std::byte> start(std::size_t{64} * 1024);
  {
    const File file{openFile(path, "rb"), &std::fclose};
    if (file == nullptr) {
      throw std::runtime_error("cannot read image: " + pathText(path) + ": " + std::generic_category().message(errno));
    }
    start.resize(std::fread(start.data(), 1, start.size(), file.get()));
  }
  if (const std::optional<glm::uvec2> size = sizeFromHeader(start)) {
    return *size;
  }
  // A photo's header can be behind a preview larger than that, and some formats want the whole file.
  const std::expected<std::vector<char>, std::error_code> bytes = detail::readFile<std::vector<char>>(path);
  if (!bytes) {
    throw std::runtime_error("cannot read image: " + pathText(path) + ": " + bytes.error().message());
  }
  if (const std::optional<glm::uvec2> size = sizeFromHeader(std::as_bytes(std::span{*bytes}))) {
    return *size;
  }
  throw std::runtime_error(pathText(path) + ": not a readable image");
}

}  // namespace plum
