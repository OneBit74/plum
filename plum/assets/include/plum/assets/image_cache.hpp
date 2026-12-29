// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <fruit/fruit.h>
#include <glm/glm.hpp>

#include "plum/render/image_data.hpp"
#include "plum/render/renderer.hpp"

namespace plum {

/// Where asset files are found. Provided by the composition root.
struct AssetConfig {
  std::filesystem::path root;
};

namespace detail {
struct ImageCacheCore;

// One file of an image, uploaded when it is first drawn from.
struct ImageVariant {
  enum class State : std::uint8_t { None,
                                    Waiting,
                                    Loaded,
                                    Failed };
  State state{State::None};
  std::filesystem::path file{};
  ImageId id{};
};

// One image: its file and the one with twice the pixels, if there is one. Removes them from
// the renderer when the last handle lets go.
struct ImageEntry {
  std::shared_ptr<ImageCacheCore> core;
  mutable std::array<ImageVariant, 2> variants;  // one pixel per logical pixel, two
  mutable glm::uvec2 size{0};  // logical pixels; zero until known
  std::string key;  // cache key for loaded files; empty for added images
  mutable std::vector<std::string> askedAs;  // the paths load() found it by
  bool missing{false};  // the placeholder shown for files that could not be loaded

  ImageEntry() = default;
  ImageEntry(const ImageEntry&) = delete;
  ImageEntry& operator=(const ImageEntry&) = delete;
  ~ImageEntry();

  // The variant for a window of that scale, else the other one; 0 when neither can be loaded.
  [[nodiscard]] ImageId idFor(float contentScale) const;

 private:
  bool loaded(std::size_t index) const;  // loads it if it is waiting
};
}  // namespace detail

/// The file with twice the pixels that belongs to `file`: "images/a.png" -> "images/a@2x.png".
[[nodiscard]] std::filesystem::path doubleScaleFile(const std::filesystem::path& file);

/// Whether `file` is named as one of those.
[[nodiscard]] bool isDoubleScaleFile(const std::filesystem::path& file);

/// Shared ownership of an image in the renderer: copies share it, and the image is removed
/// when the last copy is destroyed. An empty handle refers to nothing. Not thread-safe.
class ImageHandle {
 public:
  ImageHandle() = default;
  /// A handle to an image that someone else keeps in the renderer, `size` logical pixels
  /// large (a UiTexture's): letting go of it removes nothing. Once the image is removed it
  /// draws nothing.
  [[nodiscard]] static ImageHandle borrowed(ImageId image, glm::uvec2 size);

  /// The image to draw in a window with this many physical pixels per logical one
  /// (IRenderer::contentScale()): above 1 the file with twice the pixels, if there is one.
  /// The first call for a file that was not needed before loads it: it may read and decode the
  /// file and upload it, although it is const.
  [[nodiscard]] ImageId id(float contentScale = 1.0F) const { return entry_ ? entry_->idFor(contentScale) : ImageId{}; }
  /// Size of the image in logical pixels: the pixels of the file, half those of an "@2x" one.
  [[nodiscard]] glm::uvec2 size() const { return entry_ ? entry_->size : glm::uvec2{0}; }
  [[nodiscard]] explicit operator bool() const { return entry_ != nullptr; }
  /// True for the placeholder that stands in for a file that could not be loaded.
  [[nodiscard]] bool isMissing() const { return entry_ && entry_->missing; }
  /// Number of handles sharing this image (for tests and debugging).
  [[nodiscard]] long useCount() const { return entry_.use_count(); }

  friend bool operator==(const ImageHandle& a, const ImageHandle& b) { return a.entry_ == b.entry_; }

 private:
  friend class ImageCache;
  explicit ImageHandle(std::shared_ptr<const detail::ImageEntry> entry) : entry_(std::move(entry)) {}

  std::shared_ptr<const detail::ImageEntry> entry_;
};

/// Loads images once and shares them through ImageHandles. For the UI thread only, the handles
/// included; a worker makes an ImageData and posts it to add().
class IImageCache {
 public:
  virtual ~IImageCache() = default;

  /// Loads `path` (relative to AssetConfig::root, or absolute) or returns the handle that
  /// is already live for it; paths that normalize to the same file share one image.
  /// While it is live, its path is not looked up on the disk again, until a reload().
  /// "name@2x.png" beside "name.png" is the same image with twice the pixels: drawn where a
  /// window has more than one physical pixel per logical one, and loaded when that is first
  /// the case (as is "name.png" itself). The size stays that of "name.png"; with only the
  /// "@2x" file there, or asked for by name, it is half that file's.
  /// If the file cannot be read or decoded, or the renderer rejects it (too large for the
  /// GPU, out of image slots), logs an error and returns the shared placeholder (a
  /// magenta/black checkerboard, isMissing() true). Failures are not cached: a later
  /// load() tries the file again. Throws only if the placeholder itself cannot be uploaded.
  virtual ImageHandle load(const std::filesystem::path& path) = 0;

  /// Uploads a generated image. Not cached: every call makes a new image. If the renderer
  /// rejects it, logs an error and returns the placeholder, like load().
  virtual ImageHandle add(const ImageData& image) = 0;

  /// Reads `file` (as for load()) again, for development (dev::watchAssets()): handles made
  /// from it show what it says now, in windows that are drawn again. Their size() can
  /// change. A "name@2x.png" that was not there before joins "name.png". Returns whether a
  /// live image needed it; else nothing happens. When it cannot be read or uploaded, throws
  /// std::exception and leaves everything as it was. Not within a frame.
  virtual bool reload(const std::filesystem::path& file) = 0;

  /// Number of loaded files that still have handles.
  [[nodiscard]] virtual std::size_t loadedCount() const = 0;

  /// The directory relative paths are looked up in (AssetConfig::root).
  [[nodiscard]] virtual const std::filesystem::path& root() const = 0;
};

/// The renderer must outlive every handle that is released while the cache exists;
/// handles released after the cache is gone no longer touch the renderer.
fruit::Component<fruit::Required<IRenderer, AssetConfig>, IImageCache> getImageCacheComponent();

}  // namespace plum
