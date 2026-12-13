#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>

#include <fruit/fruit.h>
#include <glm/glm.hpp>

#include "engine/render/image_data.hpp"
#include "engine/render/renderer.hpp"

namespace engine {

/// Where asset files are found. Provided by the composition root.
struct AssetConfig {
  std::filesystem::path root;
};

namespace detail {
struct ImageCacheCore;

// One uploaded image. Removes it from the renderer when the last handle lets go.
struct ImageEntry {
  std::shared_ptr<ImageCacheCore> core;
  ImageId id{};
  glm::uvec2 size{0};
  std::string key;  // cache key for loaded files; empty for added images

  ImageEntry() = default;
  ImageEntry(const ImageEntry&) = delete;
  ImageEntry& operator=(const ImageEntry&) = delete;
  ~ImageEntry();
};
}  // namespace detail

/// Shared ownership of an image in the renderer: copies share it, and the image is removed
/// when the last copy is destroyed. An empty handle refers to nothing. Not thread-safe.
class ImageHandle {
 public:
  ImageHandle() = default;

  [[nodiscard]] ImageId id() const { return entry_ ? entry_->id : ImageId{}; }
  /// Size of the image in pixels.
  [[nodiscard]] glm::uvec2 size() const { return entry_ ? entry_->size : glm::uvec2{0}; }
  [[nodiscard]] explicit operator bool() const { return entry_ != nullptr; }
  /// Number of handles sharing this image (for tests and debugging).
  [[nodiscard]] long useCount() const { return entry_.use_count(); }

  friend bool operator==(const ImageHandle& a, const ImageHandle& b) { return a.entry_ == b.entry_; }

 private:
  friend class ImageCache;
  explicit ImageHandle(std::shared_ptr<const detail::ImageEntry> entry) : entry_(std::move(entry)) {}

  std::shared_ptr<const detail::ImageEntry> entry_;
};

/// Loads images once and shares them through ImageHandles.
class IImageCache {
 public:
  virtual ~IImageCache() = default;

  /// Loads `path` (relative to AssetConfig::root, or absolute) or returns the handle that
  /// is already live for it; paths that normalize to the same file share one image.
  /// Throws std::runtime_error if the file cannot be read or decoded.
  virtual ImageHandle load(const std::filesystem::path& path) = 0;

  /// Uploads a generated image. Not cached: every call makes a new image.
  virtual ImageHandle add(const ImageData& image) = 0;

  /// Number of loaded files that still have handles.
  [[nodiscard]] virtual std::size_t loadedCount() const = 0;
};

/// The renderer must outlive every handle that is released while the cache exists;
/// handles released after the cache is gone no longer touch the renderer.
fruit::Component<fruit::Required<IRenderer, AssetConfig>, IImageCache> getImageCacheComponent();

}  // namespace engine
