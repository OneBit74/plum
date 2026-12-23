// SPDX-License-Identifier: MPL-2.0
#include "bgfx_image_atlas.hpp"

#include <algorithm>
#include <bit>

namespace plum {

ImageAtlas::~ImageAtlas() {
  for (const Page& page : pages_) {
    bgfx::destroy(page.texture);
  }
}

std::optional<ImageAtlas::Placement> ImageAtlas::insert(const ImageData& image) {
  if (image.width > kMaxImageSize || image.height > kMaxImageSize) {
    return std::nullopt;
  }
  const ImageData padded = padImage(image, kGutter, kAlignment);

  std::optional<AtlasPacker::Rect> slot;
  std::size_t index = 0;
  for (; index < pages_.size() && !slot; ++index) {
    slot = pages_[index].packer.insert(padded.width, padded.height);
  }
  if (slot) {
    --index;  // the loop advanced past the page that took it
  } else {
    index = addPage();
    slot = pages_[index].packer.insert(padded.width, padded.height);
  }
  upload(pages_[index], *slot, padded);

  constexpr auto kSize = static_cast<float>(kPageSize);
  const glm::vec2 topLeft{static_cast<float>(slot->x + kGutter), static_cast<float>(slot->y + kGutter)};
  const glm::vec2 bottomRight = topLeft + glm::vec2{static_cast<float>(image.width),
                                                    static_cast<float>(image.height)};
  return Placement{index, glm::vec4{topLeft / kSize, bottomRight / kSize}, *slot};
}

bool ImageAtlas::remove(const Placement& placement) {
  if (placement.page >= pages_.size() || !pages_[placement.page].packer.remove(placement.slot)) {
    return false;
  }
  clear(pages_[placement.page], placement.slot);
  return true;
}

void ImageAtlas::clear(const Page& page, const AtlasPacker::Rect& slot) {
  // Same level-by-level footprint as upload(), filled with transparent black.
  const std::uint32_t levels = static_cast<std::uint32_t>(std::bit_width(std::max(slot.width, slot.height)));
  for (std::uint32_t level = 0; level < levels; ++level) {
    const std::uint32_t width = std::max(1U, slot.width >> level);
    const std::uint32_t height = std::max(1U, slot.height >> level);
    const std::uint32_t pageLevelSize = std::max(1U, kPageSize >> level);
    const std::uint32_t x = std::min(slot.x >> level, pageLevelSize - width);
    const std::uint32_t y = std::min(slot.y >> level, pageLevelSize - height);
    const bgfx::Memory* zeros = bgfx::alloc(width * height * 4);
    std::fill_n(zeros->data, zeros->size, std::uint8_t{0});
    bgfx::updateTexture2D(page.texture, 0, static_cast<std::uint8_t>(level),
                          static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(y),
                          static_cast<std::uint16_t>(width), static_cast<std::uint16_t>(height), zeros);
  }
}

std::size_t ImageAtlas::addPage() {
  // Created without data: bgfx treats textures created with data as immutable, and pages
  // are filled slot by slot with updateTexture2D. Every level starts fully transparent,
  // so unused space never shows garbage.
  const bgfx::TextureHandle texture = bgfx::createTexture2D(
      kPageSize, kPageSize, true, 1, bgfx::TextureFormat::RGBA8,
      BGFX_SAMPLER_UVW_CLAMP | (blending_ == ColorBlending::Linear ? BGFX_TEXTURE_SRGB : BGFX_TEXTURE_NONE));
  constexpr auto kLevels = static_cast<std::uint32_t>(std::bit_width(kPageSize));
  for (std::uint32_t level = 0; level < kLevels; ++level) {
    const std::uint32_t size = std::max(1U, kPageSize >> level);
    const bgfx::Memory* zeros = bgfx::alloc(size * size * 4);
    std::fill_n(zeros->data, zeros->size, std::uint8_t{0});
    bgfx::updateTexture2D(texture, 0, static_cast<std::uint8_t>(level), 0, 0,
                          static_cast<std::uint16_t>(size), static_cast<std::uint16_t>(size), zeros);
  }
  pages_.push_back({texture, AtlasPacker{kPageSize, kPageSize, kAlignment}});
  return pages_.size() - 1;
}

void ImageAtlas::upload(const Page& page, const AtlasPacker::Rect& slot,
                        const ImageData& padded) {
  // The padded image is the slot's exact size, so each of its levels maps onto the slot
  // shifted down by the level. Below level 3 the slot is no longer texel-aligned and the
  // write is rounded down, which is where slight bleeding can come from.
  for (std::uint32_t level = 0; level < padded.mipCount; ++level) {
    const std::uint32_t width = padded.levelWidth(level);
    const std::uint32_t height = padded.levelHeight(level);
    const std::uint32_t pageLevelSize = std::max(1U, kPageSize >> level);
    const std::uint32_t x = std::min(slot.x >> level, pageLevelSize - width);
    const std::uint32_t y = std::min(slot.y >> level, pageLevelSize - height);
    const std::size_t offset = padded.levelOffset(level);
    bgfx::updateTexture2D(page.texture, 0, static_cast<std::uint8_t>(level),
                          static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(y),
                          static_cast<std::uint16_t>(width), static_cast<std::uint16_t>(height),
                          bgfx::copy(&padded.pixels[offset], width * height * 4));
  }
}

}  // namespace plum
