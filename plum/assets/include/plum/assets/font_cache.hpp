// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <fruit/fruit.h>

#include "plum/assets/image_cache.hpp"  // AssetConfig
#include "plum/render/renderer.hpp"

namespace plum {

/// FontId of an empty FontHandle; the renderer skips text with it.
inline constexpr FontId kNoFont{0xFFFF};

namespace detail {
struct FontCacheCore;

// One registered font. Removes it from the renderer when the last handle lets go.
struct FontEntry {
  std::shared_ptr<FontCacheCore> core;
  mutable FontId id{kNoFont};  // another one after IFontCache::reload()
  std::shared_ptr<SlugFont> font;
  std::string key;
  mutable std::vector<std::string> askedAs;  // the paths load() found it by
  mutable std::vector<std::shared_ptr<const FontEntry>> fallbacks;  // kept alive with it

  FontEntry() = default;
  FontEntry(const FontEntry&) = delete;
  FontEntry& operator=(const FontEntry&) = delete;
  ~FontEntry();
};
}  // namespace detail

/// Shared ownership of a font registered with the renderer; the font is removed when the
/// last copy is destroyed. An empty handle has id() == kNoFont. Not thread-safe.
class FontHandle {
 public:
  FontHandle() = default;

  /// Changes when the font is loaded again (IFontCache::reload()): ask for it when drawing.
  [[nodiscard]] FontId id() const { return entry_ ? entry_->id : kNoFont; }
  /// The font (for measuring); null for an empty handle.
  [[nodiscard]] const std::shared_ptr<SlugFont>& font() const;
  [[nodiscard]] explicit operator bool() const { return entry_ != nullptr; }
  [[nodiscard]] long useCount() const { return entry_.use_count(); }

  /// Fonts for characters this one lacks, tried in order (see SlugFont::setFallbacks).
  /// The handles are kept with this font, so the fallbacks stay loaded as long as it is.
  /// Applies everywhere the font is used (it is shared). No cycles, please.
  void setFallbacks(std::vector<FontHandle> fallbacks) const;

  friend bool operator==(const FontHandle& a, const FontHandle& b) { return a.entry_ == b.entry_; }

 private:
  friend class FontCache;
  explicit FontHandle(std::shared_ptr<const detail::FontEntry> entry) : entry_(std::move(entry)) {}

  std::shared_ptr<const detail::FontEntry> entry_;
};

/// Loads fonts once and shares them through FontHandles. Fonts start with printable ASCII;
/// other characters get their glyphs on demand when text uses them. For the UI thread only.
class IFontCache {
 public:
  virtual ~IFontCache() = default;

  /// Loads `path` (relative to AssetConfig::root, or absolute) or returns the handle that
  /// is already live for it, as IImageCache::load() does. If the file
  /// cannot be loaded, logs an error and returns an empty handle (text with it is skipped).
  /// Failures are not cached.
  virtual FontHandle load(const std::filesystem::path& path) = 0;

  /// Reads `file` (as for load()) again, for development (dev::watchAssets()): the font
  /// behind its handles stays the same object with the same fallbacks, but has the file's
  /// glyphs and metrics. It and the fonts it is a fallback of (FontHandle::setFallbacks())
  /// get new ids, so layouts and pictures made with them are made again. Returns whether the
  /// file was loaded; else nothing happens. When it cannot be read, throws std::exception and
  /// leaves everything as it was. Not within a frame.
  virtual bool reload(const std::filesystem::path& file) = 0;

  /// Reads the words of a language that is written without spaces between them (WordList): lines
  /// then break between words, and fields move and select by them. `path` as for load(); PLUM's
  /// lists are "words-thai/thai.words" and so on, for programs that link Plum::words_thai (lao,
  /// khmer, burmese). It counts for all fonts of this cache, also later ones, and texts are laid
  /// out again. Returns whether the list is in use; when the file cannot be read, logs an error
  /// and changes nothing. Not within a frame.
  virtual bool loadWords(const std::filesystem::path& path) = 0;

  /// Forgets all word lists. Not within a frame.
  virtual void unloadWords() = 0;

  /// Number of loaded fonts that still have handles.
  [[nodiscard]] virtual std::size_t loadedCount() const = 0;

  /// The directory relative paths are looked up in (AssetConfig::root).
  [[nodiscard]] virtual const std::filesystem::path& root() const = 0;
};

/// The renderer must outlive every handle released while the cache exists; handles
/// released after the cache is gone no longer touch the renderer.
fruit::Component<fruit::Required<IRenderer, AssetConfig>, IFontCache> getFontCacheComponent();

}  // namespace plum
