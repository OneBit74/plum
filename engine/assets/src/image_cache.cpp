#include "engine/assets/image_cache.hpp"

#include "engine/core/profiling.hpp"

namespace engine {
namespace detail {

// Shared between the cache and its entries, so entries can unregister themselves.
struct ImageCacheCore {
  IRenderer* renderer{};  // reset when the cache is destroyed
  std::unordered_map<std::string, std::weak_ptr<const ImageEntry>> loaded;
};

ImageEntry::~ImageEntry() {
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
    ENGINE_ZONE_SCOPED;
    const std::filesystem::path file = (path.is_absolute() ? path : root_ / path).lexically_normal();
    const std::string key = file.string();
    if (const auto it = core_->loaded.find(key); it != core_->loaded.end()) {
      if (auto live = it->second.lock()) {
        return ImageHandle{std::move(live)};
      }
    }
    std::shared_ptr<const detail::ImageEntry> entry = upload(loadImage(file), key);
    core_->loaded[key] = entry;
    return ImageHandle{std::move(entry)};
  }

  ImageHandle add(const ImageData& image) override { return ImageHandle{upload(image, {})}; }

  [[nodiscard]] std::size_t loadedCount() const override { return core_->loaded.size(); }

 private:
  std::shared_ptr<const detail::ImageEntry> upload(const ImageData& image, std::string key) {
    auto entry = std::make_shared<detail::ImageEntry>();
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

}  // namespace engine
