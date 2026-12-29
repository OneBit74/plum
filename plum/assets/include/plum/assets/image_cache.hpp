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
  /// Images are read and decoded on a thread of the image cache's while the program goes on
  /// (IImageCache::load()). False: load() returns when the image is there, as always in a
  /// browser, which gives the program one thread. For tests and tools that look at a frame
  /// they have just drawn.
  bool imagesInBackground{true};
};

namespace detail {
struct ImageCacheCore;
struct ImageJob;

// One file of an image, uploaded when it is first drawn from.
struct ImageVariant {
  enum class State : std::uint8_t { None,
                                    Waiting,  // nobody has needed it yet
                                    Loading,  // `job` is under way
                                    Loaded,
                                    Failed };
  State state{State::None};
  std::filesystem::path file{};
  ImageId id{kNoImage};
  std::shared_ptr<ImageJob> job{};
};

// One image: its file and the one with twice the pixels, if there is one. Removes them from
// the renderer when the last handle lets go.
struct ImageEntry {
  std::shared_ptr<ImageCacheCore> core;
  mutable std::array<ImageVariant, 2> variants;  // one pixel per logical pixel, two
  mutable glm::uvec2 size{0};  // logical pixels; zero until known
  std::string key;  // cache key for loaded files; empty for added images
  mutable std::vector<std::string> askedAs;  // the paths load() found it by
  mutable bool missing{false};  // could not be loaded (the placeholder too)
  mutable std::shared_ptr<const ImageEntry> placeholder;  // shown instead, when that came out late

  ImageEntry() = default;
  ImageEntry(const ImageEntry&) = delete;
  ImageEntry& operator=(const ImageEntry&) = delete;
  ~ImageEntry();

  // The variant for a window of that scale, else the other one; kNoImage while neither is there. Starts
  // loading what is missing.
  [[nodiscard]] ImageId idFor(float contentScale) const;
  [[nodiscard]] bool loading() const;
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
  /// The first call for a file that was not needed before starts loading it, although it is const;
  /// until it is there, the other file's image if that is loaded, else kNoImage, which draws
  /// nothing.
  [[nodiscard]] ImageId id(float contentScale = 1.0F) const { return entry_ ? entry_->idFor(contentScale) : kNoImage; }
  /// Size of the image in logical pixels: the pixels of the file, half those of an "@2x" one.
  /// Known at once, also while the image is loading.
  [[nodiscard]] glm::uvec2 size() const { return entry_ ? entry_->size : glm::uvec2{0}; }
  [[nodiscard]] explicit operator bool() const { return entry_ != nullptr; }
  /// True while there is nothing to show yet: the file is being read. Then the image is drawn, or
  /// isMissing() says that it could not be loaded.
  [[nodiscard]] bool isLoading() const { return entry_ && entry_->loading(); }
  /// True when the file could not be loaded and a placeholder is shown. For a file that is not
  /// there or no image load() knows it at once, for one with damaged pixels only the worker finds
  /// out: it is false while isLoading().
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
  ///
  /// It returns before the pixels are there (AssetConfig::imagesInBackground): it looks at the
  /// start of the file for the size, and a worker reads and decodes the rest. Until the image is
  /// uploaded, by the start of a later frame, it is drawn as nothing (ImageHandle::isLoading()).
  ///
  /// If the file cannot be read or decoded, or the renderer rejects it (too large for the
  /// GPU, out of image slots), logs an error and returns the shared placeholder (a
  /// magenta/black checkerboard, isMissing() true). Failures are not cached: a later
  /// load() tries the file again. What fails after load() has returned shows the placeholder in
  /// the image's own size. Throws only if the placeholder itself cannot be uploaded.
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

  /// Waits until every image asked for so far is there or has failed: before a first frame that
  /// must be complete, or a picture of the window.
  virtual void finishLoading() {}
  /// Whether images are on their way.
  [[nodiscard]] virtual bool isLoading() const { return false; }
  /// Uploads images that the worker has finished: one, and more until they take 16 MB together, so
  /// that a frame does not wait for a whole folder of them. Returns whether there were any, and with
  /// that whether another frame is needed. UiSystem::update() calls it and asks for frames while
  /// isLoading(); a program without UiSystem calls it once per frame.
  virtual bool uploadLoaded() { return false; }

  /// Number of loaded files that still have handles.
  [[nodiscard]] virtual std::size_t loadedCount() const = 0;

  /// The directory relative paths are looked up in (AssetConfig::root).
  [[nodiscard]] virtual const std::filesystem::path& root() const = 0;
};

/// The renderer must outlive every handle that is released while the cache exists;
/// handles released after the cache is gone no longer touch the renderer.
fruit::Component<fruit::Required<IRenderer, AssetConfig>, IImageCache> getImageCacheComponent();

}  // namespace plum
