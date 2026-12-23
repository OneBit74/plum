// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstddef>
#include <optional>
#include <vector>

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>

#include "plum/render/atlas_packer.hpp"
#include "plum/render/image_data.hpp"

namespace plum {

/// Packs small images into shared RGBA8 atlas pages so that images on one page draw in one
/// batch. Each image gets an edge-repeating gutter and an 8-texel-aligned slot, so linear
/// filtering and mip levels 0-3 never mix neighbours; levels below that (drawn at under
/// 1/16 scale) may bleed slightly. bgfx must be initialized for the object's lifetime.
class ImageAtlas {
 public:
  static constexpr std::uint32_t kPageSize = 2048;
  static constexpr std::uint32_t kAlignment = 8;  // 2^3: levels 0..3 stay separated
  static constexpr std::uint32_t kGutter = kAlignment;
  static constexpr std::uint32_t kMaxImageSize = 512;  // larger images get their own texture

  struct Placement {
    std::size_t page{};
    glm::vec4 uv{};           // the image's (left, top, right, bottom) in page coordinates
    AtlasPacker::Rect slot{};  // texels reserved on the page, gutter included
  };

  /// `blending`: what the images inserted are made for (ImageData::blending).
  explicit ImageAtlas(ColorBlending blending = ColorBlending::Srgb) : blending_(blending) {}
  ~ImageAtlas();
  ImageAtlas(const ImageAtlas&) = delete;
  ImageAtlas& operator=(const ImageAtlas&) = delete;

  /// nullopt if the image is larger than kMaxImageSize in either direction.
  std::optional<Placement> insert(const ImageData& image);
  /// Frees the slot and clears it to transparent; it can be reused by later inserts.
  bool remove(const Placement& placement);
  /// Fraction of a page's area in use.
  [[nodiscard]] double occupancy(std::size_t page) const { return pages_[page].packer.occupancy(); }

  [[nodiscard]] std::size_t pageCount() const { return pages_.size(); }
  [[nodiscard]] bgfx::TextureHandle page(std::size_t index) const { return pages_[index].texture; }

 private:
  struct Page {
    bgfx::TextureHandle texture;
    AtlasPacker packer;
  };

  std::size_t addPage();
  static void upload(const Page& page, const AtlasPacker::Rect& slot, const ImageData& padded);
  static void clear(const Page& page, const AtlasPacker::Rect& slot);

  ColorBlending blending_;
  std::vector<Page> pages_;
};

}  // namespace plum
