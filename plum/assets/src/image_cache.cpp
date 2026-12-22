// SPDX-License-Identifier: MPL-2.0
#include "plum/assets/image_cache.hpp"

#include <cstdio>
#include <stdexcept>
#include <vector>

#include "plum/core/file.hpp"
#include "plum/core/profiling.hpp"

namespace plum {
namespace {

// 16x16 magenta/black checkerboard in 4 px squares: the classic "texture missing" look.
ImageData makeMissingImage() {
  constexpr std::uint32_t kSize = 16;
  std::vector<std::uint8_t> pixels(std::size_t{kSize} * kSize * 4);
  for (std::uint32_t y = 0; y < kSize; ++y) {
    for (std::uint32_t x = 0; x < kSize; ++x) {
      const bool magenta = ((x / 4) + (y / 4)) % 2 == 0;
      std::uint8_t* p = &pixels[(std::size_t{y} * kSize + x) * 4];
      p[0] = magenta ? 255 : 0;
      p[1] = 0;
      p[2] = magenta ? 255 : 0;
      p[3] = 255;
    }
  }
  return makeImage(kSize, kSize, pixels);
}

}  // namespace

namespace detail {

// Shared between the cache and its entries, so entries can unregister themselves.
struct ImageCacheCore {
  IRenderer* renderer{};  // reset when the cache is destroyed
  std::unordered_map<std::string, std::weak_ptr<const ImageEntry>> loaded;
  std::weak_ptr<const ImageEntry> placeholder;
};

ImageEntry::~ImageEntry() {
  if (core == nullptr) {
    return;  // never finished registering
  }
  if (core->renderer != nullptr) {
    core->renderer->removeImage(id);
  }
  if (!key.empty()) {
    const auto it = core->loaded.find(key);
    if (it != core->loaded.end() && it->second.expired()) {
      core->loaded.erase(it);
    }
  }
}

}  // namespace detail

class ImageCache final : public IImageCache {
 public:
  INJECT(ImageCache(IRenderer* renderer, AssetConfig* config))
      : core_(std::make_shared<detail::ImageCacheCore>()), root_(config->root) {
    core_->renderer = renderer;
  }

  ImageCache(const ImageCache&) = delete;
  ImageCache& operator=(const ImageCache&) = delete;
  ~ImageCache() override { core_->renderer = nullptr; }

  ImageHandle load(const std::filesystem::path& path) override {
    PLUM_ZONE_SCOPED_N("ImageCache::load");
    PLUM_ZONE_TEXT(pathText(path).c_str(), pathText(path).size());
    const std::filesystem::path file = (path.is_absolute() ? path : root_ / path).lexically_normal();
    const std::string key = pathText(file);
    if (const auto it = core_->loaded.find(key); it != core_->loaded.end()) {
      if (auto live = it->second.lock()) {
        return ImageHandle{std::move(live)};
      }
    }
    std::shared_ptr<const detail::ImageEntry> entry;
    try {
      entry = upload(loadImage(file), key);
    } catch (const std::exception& error) {
      return failed(error);
    }
    core_->loaded[key] = entry;
    return ImageHandle{std::move(entry)};
  }

  ImageHandle add(const ImageData& image) override {
    try {
      return ImageHandle{upload(image, {})};
    } catch (const std::exception& error) {
      return failed(error);
    }
  }

  [[nodiscard]] std::size_t loadedCount() const override { return core_->loaded.size(); }

  [[nodiscard]] const std::filesystem::path& root() const override { return root_; }

 private:
  // Reading, decoding or uploading failed (the renderer throws for images it cannot take).
  ImageHandle failed(const std::exception& error) {
    std::fprintf(stderr, "image cache: %s (showing the missing-image placeholder)\n",
                 error.what());
    return placeholder();
  }

  // Shared by every failed load while any of them is alive.
  ImageHandle placeholder() {
    if (auto live = core_->placeholder.lock()) {
      return ImageHandle{std::move(live)};
    }
    std::shared_ptr<const detail::ImageEntry> entry = upload(makeMissingImage(), {}, true);
    core_->placeholder = entry;
    return ImageHandle{std::move(entry)};
  }

  std::shared_ptr<const detail::ImageEntry> upload(const ImageData& image, std::string key,
                                                   bool missing = false) {
    auto entry = std::make_shared<detail::ImageEntry>();
    entry->missing = missing;
    entry->core = core_;
    entry->id = core_->renderer->addImage(image);
    entry->size = {image.width, image.height};
    entry->key = std::move(key);
    return entry;
  }

  std::shared_ptr<detail::ImageCacheCore> core_;
  std::filesystem::path root_;
};

fruit::Component<fruit::Required<IRenderer, AssetConfig>, IImageCache> getImageCacheComponent() {
  return fruit::createComponent().bind<IImageCache, ImageCache>();
}

}  // namespace plum
