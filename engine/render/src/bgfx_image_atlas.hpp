#pragma once

#include <cstddef>
#include <optional>
#include <vector>

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>

#include "engine/render/atlas_packer.hpp"
#include "engine/render/image_data.hpp"

namespace engine {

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
    glm::vec4 uv{};  // the image's (left, top, right, bottom) in page texture coordinates
  };

  ImageAtlas() = default;
  ~ImageAtlas();
  ImageAtlas(const ImageAtlas&) = delete;
  ImageAtlas& operator=(const ImageAtlas&) = delete;

  /// nullopt if the image is larger than kMaxImageSize in either direction.
  std::optional<Placement> insert(const ImageData& image);

  [[nodiscard]] std::size_t pageCount() const { return pages_.size(); }
  [[nodiscard]] bgfx::TextureHandle page(std::size_t index) const { return pages_[index].texture; }

 private:
  struct Page {
    bgfx::TextureHandle texture;
    AtlasPacker packer;
  };

  std::size_t addPage();
  void upload(const Page& page, const AtlasPacker::Rect& slot, const ImageData& padded) const;

  std::vector<Page> pages_;
};

}  // namespace engine
