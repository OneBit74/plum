// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "plum/render/color_blending.hpp"

// Nothing here keeps state: every function may be called from any thread, also at once.

namespace plum {

/// RGBA8 pixels with premultiplied alpha, rows top to bottom, followed by a full mipmap
/// chain down to 1x1 (each level max(1, w >> i) by max(1, h >> i)), ready for upload.
/// Premultiplied so filtering and blending match boxes and text without dark fringes.
struct ImageData {
  std::uint32_t width{};
  std::uint32_t height{};
  std::uint32_t mipCount{};
  std::vector<std::uint8_t> pixels;  // all levels, level 0 first
  /// What alpha multiplied and the levels are averages of: the sRGB values, or light (see
  /// forLinearBlending()). The pixels are sRGB values either way.
  ColorBlending blending{ColorBlending::Srgb};

  /// Byte offset and size of a mip level within `pixels`.
  [[nodiscard]] std::size_t levelOffset(std::uint32_t level) const;
  [[nodiscard]] std::uint32_t levelWidth(std::uint32_t level) const;
  [[nodiscard]] std::uint32_t levelHeight(std::uint32_t level) const;
};

/// Builds an image from straight-alpha RGBA8 pixels (width * height * 4 bytes, rows top to
/// bottom): premultiplies and generates mipmaps. Throws std::invalid_argument on bad sizes.
[[nodiscard]] ImageData makeImage(std::uint32_t width, std::uint32_t height,
                                  std::span<const std::uint8_t> straightRgba);

/// Same, for pixels that are already premultiplied.
[[nodiscard]] ImageData makePremultipliedImage(std::uint32_t width, std::uint32_t height,
                                               std::span<const std::uint8_t> premultipliedRgba);

/// Copy of `image` surrounded by `gutter` texels that repeat its edge texels, then grown on
/// the right and bottom to a multiple of `alignment` (also edge-repeated), with a fresh mip
/// chain. In a texture atlas, this keeps filtering and the first log2(alignment) mip levels
/// from mixing neighbouring images. The original sits at (gutter, gutter).
[[nodiscard]] ImageData padImage(const ImageData& image, std::uint32_t gutter,
                                 std::uint32_t alignment);

/// `image` for a renderer that blends in linear light (it converts what it is given itself):
/// the light multiplied by alpha, and mipmaps that average light, so that fine light and dark
/// patterns keep their brightness when they are drawn small. Opaque pixels of level 0 stay.
[[nodiscard]] ImageData forLinearBlending(const ImageData& image);

/// Decodes PNG, JPEG, TGA, BMP and the other formats bimg understands. Throws
/// std::runtime_error if the data is not a readable image.
[[nodiscard]] ImageData decodeImage(std::span<const std::byte> encoded);

/// Reads and decodes an image file. Throws std::runtime_error on failure.
[[nodiscard]] ImageData loadImage(const std::filesystem::path& path);

/// The width and height of an image file, from its header: the pixels are not decoded. Throws
/// std::runtime_error on failure.
[[nodiscard]] glm::uvec2 imageFileSize(const std::filesystem::path& path);

}  // namespace plum
