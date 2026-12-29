// SPDX-License-Identifier: MPL-2.0
#include "plum/assets/font_cache.hpp"
#include "plum/assets/library_assets.hpp"
#include "live_entries.hpp"

#include <algorithm>
#include <exception>
#include <expected>
#include <memory>
#include <stdexcept>
#include <system_error>
#include <unordered_map>

#include "plum/core/file.hpp"
#include "plum/core/message.hpp"
#include "plum/core/profiling.hpp"

namespace plum {
namespace detail {

struct FontCacheCore {
  IRenderer* renderer{};  // reset when the cache is destroyed
  LiveEntries<FontEntry> entries;
  std::vector<std::string> wordFiles;  // the files of `words`
  WordLists words;
};

FontEntry::~FontEntry() {
  if (core == nullptr) {
    return;  // never finished registering (loading failed)
  }
  if (core->renderer != nullptr) {
    core->renderer->removeFont(id);
  }
  core->entries.release(*this);
}

}  // namespace detail

const std::shared_ptr<SlugFont>& FontHandle::font() const {
  static const std::shared_ptr<SlugFont> kNone;
  return entry_ ? entry_->font : kNone;
}

void FontHandle::setFallbacks(std::vector<FontHandle> fallbacks) const {
  if (!entry_) {
    return;
  }
  std::vector<std::shared_ptr<SlugFont>> fonts;
  entry_->fallbacks.clear();
  for (FontHandle& fallback : fallbacks) {
    if (fallback.entry_ && fallback.entry_ != entry_) {
      fonts.push_back(fallback.entry_->font);
      entry_->fallbacks.push_back(std::move(fallback.entry_));
    }
  }
  entry_->font->setFallbacks(std::move(fonts));
}

class FontCache final : public IFontCache {
 public:
  INJECT(FontCache(IRenderer* renderer, AssetConfig* config))
      : core_(std::make_shared<detail::FontCacheCore>()), root_(config->root) {
    core_->renderer = renderer;
  }

  FontCache(const FontCache&) = delete;
  FontCache& operator=(const FontCache&) = delete;
  ~FontCache() override { core_->renderer = nullptr; }

  FontHandle load(const std::filesystem::path& path) override {
    PLUM_ZONE_SCOPED_N("FontCache::load");
    PLUM_ZONE_TEXT(pathText(path).c_str(), pathText(path).size());
    const std::string asked = pathText(path);
    if (auto live = core_->entries.findAsked(asked)) {
      return FontHandle{std::move(live)};
    }
    const std::filesystem::path file = fileOf(path);
    const std::string key = pathText(file);
    if (auto live = core_->entries.findFile(key)) {
      core_->entries.remember(asked, live);
      return FontHandle{std::move(live)};
    }
    auto entry = std::make_shared<detail::FontEntry>();
    try {
      std::u32string ascii;
      for (char32_t c = 0x20; c < 0x7F; ++c) {
        ascii.push_back(c);
      }
      entry->font = std::make_shared<SlugFont>(FontFace{file}, ascii);
      entry->font->setWordLists(core_->words);
      entry->id = core_->renderer->addFont(entry->font);
    } catch (const std::exception& error) {
      detail::say(MessageLevel::Warning, "font cache", "%s (text with this font is not drawn)", error.what());
      return {};
    }
    entry->core = core_;
    entry->key = key;
    std::shared_ptr<const detail::FontEntry> shared = std::move(entry);
    core_->entries.remember(asked, shared);
    return FontHandle{std::move(shared)};
  }

  bool reload(const std::filesystem::path& path) override {
    PLUM_ZONE_SCOPED_N("FontCache::reload");
    core_->entries.forgetAsked();
    const std::filesystem::path file = fileOf(path);
    const std::shared_ptr<const detail::FontEntry> entry = core_->entries.findFile(pathText(file));
    if (entry == nullptr) {
      return false;
    }
    entry->font->reload(FontFace{file});
    addAgain(*entry);
    core_->entries.each([&](const std::shared_ptr<const detail::FontEntry>& user) {
      if (std::ranges::contains(user->fallbacks, entry)) {
        user->font->setFallbacks(user->font->fallbacks());  // forgets what was shaped with the old one
        addAgain(*user);
      }
    });
    return true;
  }

  bool loadWords(const std::filesystem::path& path) override {
    PLUM_ZONE_SCOPED_N("FontCache::loadWords");
    const std::filesystem::path file = fileOf(path);
    if (std::ranges::contains(core_->wordFiles, pathText(file))) {
      return true;
    }
    try {
      std::expected<std::vector<unsigned char>, std::error_code> bytes = detail::readFile<std::vector<unsigned char>>(file);
      if (!bytes) {
        throw std::runtime_error("cannot read the file: " + bytes.error().message());
      }
      bytes->shrink_to_fit();  // the list keeps them
      core_->words.push_back(std::make_shared<const WordList>(std::move(*bytes)));
    } catch (const std::exception& error) {
      detail::say(MessageLevel::Warning, "font cache", "%s: %s (lines do not break between its words)", pathText(path).c_str(),
                  error.what());
      return false;
    }
    core_->wordFiles.push_back(pathText(file));
    passWordsOn();
    return true;
  }

  void unloadWords() override {
    if (!core_->words.empty()) {
      core_->words.clear();
      core_->wordFiles.clear();
      passWordsOn();
    }
  }

  [[nodiscard]] std::size_t loadedCount() const override { return core_->entries.size(); }

  [[nodiscard]] const std::filesystem::path& root() const override { return root_; }

 private:
  [[nodiscard]] std::filesystem::path fileOf(const std::filesystem::path& path) const {
    return detail::assetFile(root_, path);
  }

  void passWordsOn() const {
    core_->entries.each([this](const std::shared_ptr<const detail::FontEntry>& entry) {
      entry->font->setWordLists(core_->words);
      addAgain(*entry);
    });
  }

  // The same font under a new id: layouts and drawn frames remember fonts by it.
  void addAgain(const detail::FontEntry& entry) const {
    const FontId id = core_->renderer->addFont(entry.font);
    core_->renderer->removeFont(entry.id);
    entry.id = id;
  }

  std::shared_ptr<detail::FontCacheCore> core_;
  std::filesystem::path root_;
};

fruit::Component<fruit::Required<IRenderer, AssetConfig>, IFontCache> getFontCacheComponent() {
  return fruit::createComponent().bind<IFontCache, FontCache>();
}

}  // namespace plum
