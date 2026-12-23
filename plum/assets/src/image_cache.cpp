// SPDX-License-Identifier: MPL-2.0
#include "plum/assets/image_cache.hpp"

#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <string_view>
#include <system_error>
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

constexpr std::string_view kDoubleScale = "@2x";

glm::uvec2 halfOf(glm::uvec2 pixels) { return (pixels + 1U) / 2U; }

}  // namespace

std::filesystem::path doubleScaleFile(const std::filesystem::path& file) {
  std::filesystem::path name = file.stem();
  name += kDoubleScale;
  name += file.extension();
  return file.parent_path() / name;
}

bool isDoubleScaleFile(const std::filesystem::path& file) {
  return pathText(file.stem()).ends_with(kDoubleScale);
}

namespace detail {

// Shared between the cache and its entries, so entries can unregister themselves.
struct ImageCacheCore {
  IRenderer* renderer{};  // reset when the cache is destroyed
  std::unordered_map<std::string, std::weak_ptr<const ImageEntry>> loaded;
  std::weak_ptr<const ImageEntry> placeholder;
};

ImageEntry::~ImageEntry() {
  if (core == nullptr) {
    return;  // never finished registering, or borrowed
  }
  if (core->renderer != nullptr) {
    for (const ImageVariant& variant : variants) {
      if (variant.state == ImageVariant::State::Loaded) {
        core->renderer->removeImage(variant.id);
      }
    }
  }
  if (!key.empty()) {
    const auto it = core->loaded.find(key);
    if (it != core->loaded.end() && it->second.expired()) {
      core->loaded.erase(it);
    }
  }
}

bool ImageEntry::loaded(std::size_t index) const {
  ImageVariant& variant = variants[index];
  if (variant.state == ImageVariant::State::Waiting && core->renderer != nullptr) {
    PLUM_ZONE_SCOPED_N("ImageCache: load a file");
    try {
      const ImageData image = loadImage(variant.file);
      variant.id = core->renderer->addImage(image);  // throws for images it cannot take
      variant.state = ImageVariant::State::Loaded;
      if (size == glm::uvec2{0}) {
        const glm::uvec2 pixels{image.width, image.height};
        size = index == 0 ? pixels : halfOf(pixels);
      }
    } catch (const std::exception& error) {
      std::fprintf(stderr, "image cache: %s\n", error.what());
      variant.state = ImageVariant::State::Failed;
    }
  }
  return variant.state == ImageVariant::State::Loaded;
}

ImageId ImageEntry::idFor(float contentScale) const {
  const std::size_t wanted = contentScale > 1.0F ? 1 : 0;
  for (const std::size_t index : {wanted, 1 - wanted}) {
    if (loaded(index)) {
      return variants[index].id;
    }
  }
  return {};
}

}  // namespace detail

ImageHandle ImageHandle::borrowed(ImageId image, glm::uvec2 size) {
  auto entry = std::make_shared<detail::ImageEntry>();  // without a core: it removes nothing
  entry->variants[0] = {.state = detail::ImageVariant::State::Loaded, .file = {}, .id = image};
  entry->size = size;
  return ImageHandle{std::move(entry)};
}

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
    auto entry = std::make_shared<detail::ImageEntry>();
    entry->core = core_;
    entry->key = key;
    findFiles(file, *entry);
    // One file at once, to know whether this is an image; the likely one, the other when a
    // window needs it.
    (void)entry->idFor(core_->renderer->contentScale());
    if (std::ranges::none_of(entry->variants, [](const detail::ImageVariant& v) { return v.state == State::Loaded; })) {
      return placeholder();  // the reason was logged
    }
    core_->loaded[key] = entry;
    return ImageHandle{std::move(entry)};
  }

  ImageHandle add(const ImageData& image) override {
    try {
      return ImageHandle{upload(image)};
    } catch (const std::exception& error) {
      std::fprintf(stderr, "image cache: %s\n", error.what());
      return placeholder();
    }
  }

  [[nodiscard]] std::size_t loadedCount() const override { return core_->loaded.size(); }

  [[nodiscard]] const std::filesystem::path& root() const override { return root_; }

 private:
  using State = detail::ImageVariant::State;

  // Which files `file` stands for, and the image's size where it takes a look at both.
  static void findFiles(const std::filesystem::path& file, detail::ImageEntry& entry) {
    if (isDoubleScaleFile(file)) {
      entry.variants[1] = {.state = State::Waiting, .file = file};
      return;
    }
    std::error_code error;
    const std::filesystem::path doubled = doubleScaleFile(file);
    const bool hasDoubled = std::filesystem::is_regular_file(doubled, error);
    if (!hasDoubled || std::filesystem::exists(file, error)) {
      entry.variants[0] = {.state = State::Waiting, .file = file};
    }
    if (!hasDoubled) {
      return;
    }
    entry.variants[1] = {.state = State::Waiting, .file = doubled};
    if (entry.variants[0].state == State::Waiting) {
      try {
        entry.size = imageFileSize(file);  // whichever of the two is loaded first
      } catch (const std::exception& unreadable) {
        std::fprintf(stderr, "image cache: %s\n", unreadable.what());
        entry.variants[0].state = State::Failed;
      }
    }
  }

  // The missing-image look, shared by every failed load while any of them is alive.
  ImageHandle placeholder() {
    if (auto live = core_->placeholder.lock()) {
      return ImageHandle{std::move(live)};
    }
    std::shared_ptr<const detail::ImageEntry> entry = upload(makeMissingImage(), true);
    core_->placeholder = entry;
    return ImageHandle{std::move(entry)};
  }

  std::shared_ptr<const detail::ImageEntry> upload(const ImageData& image, bool missing = false) {
    auto entry = std::make_shared<detail::ImageEntry>();
    entry->missing = missing;
    entry->core = core_;
    entry->variants[0] = {.state = State::Loaded, .file = {}, .id = core_->renderer->addImage(image)};
    entry->size = {image.width, image.height};
    return entry;
  }

  std::shared_ptr<detail::ImageCacheCore> core_;
  std::filesystem::path root_;
};

fruit::Component<fruit::Required<IRenderer, AssetConfig>, IImageCache> getImageCacheComponent() {
  return fruit::createComponent().bind<IImageCache, ImageCache>();
}

}  // namespace plum
