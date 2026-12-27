// SPDX-License-Identifier: MPL-2.0
#include "plum/assets/font_cache.hpp"
#include "plum/assets/library_assets.hpp"
#include "asked_paths.hpp"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <memory>
#include <stdexcept>
#include <unordered_map>

#include "plum/core/file.hpp"
#include "plum/core/message.hpp"
#include "plum/core/profiling.hpp"

namespace plum {
namespace detail {

struct FontCacheCore {
  IRenderer* renderer{};  // reset when the cache is destroyed
  std::unordered_map<std::string, std::weak_ptr<const FontEntry>> loaded;  // by file
  AskedPaths<FontEntry> asked;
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
  core->asked.release(*this);
  const auto it = core->loaded.find(key);
  if (it != core->loaded.end() && it->second.expired()) {
    core->loaded.erase(it);
  }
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
    if (auto live = core_->asked.find(asked)) {
      return FontHandle{std::move(live)};
    }
    const std::filesystem::path file = fileOf(path);
    const std::string key = pathText(file);
    if (const auto it = core_->loaded.find(key); it != core_->loaded.end()) {
      if (auto live = it->second.lock()) {
        core_->asked.remember(asked, live);
        return FontHandle{std::move(live)};
      }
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
    core_->loaded[key] = shared;
    core_->asked.remember(asked, shared);
    return FontHandle{std::move(shared)};
  }

  bool reload(const std::filesystem::path& path) override {
    PLUM_ZONE_SCOPED_N("FontCache::reload");
    core_->asked.clear();
    const std::filesystem::path file = fileOf(path);
    const auto it = core_->loaded.find(pathText(file));
    const std::shared_ptr<const detail::FontEntry> entry = it != core_->loaded.end() ? it->second.lock() : nullptr;
    if (entry == nullptr) {
      return false;
    }
    entry->font->reload(FontFace{file});
    addAgain(*entry);
    for (const auto& [key, weak] : core_->loaded) {
      const std::shared_ptr<const detail::FontEntry> user = weak.lock();
      if (user != nullptr && std::ranges::contains(user->fallbacks, entry)) {
        user->font->setFallbacks(user->font->fallbacks());  // forgets what was shaped with the old one
        addAgain(*user);
      }
    }
    return true;
  }

  bool loadWords(const std::filesystem::path& path) override {
    PLUM_ZONE_SCOPED_N("FontCache::loadWords");
    const std::filesystem::path file = fileOf(path);
    if (std::ranges::contains(core_->wordFiles, pathText(file))) {
      return true;
    }
    try {
      core_->words.push_back(std::make_shared<const WordList>(readFile(file)));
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

  [[nodiscard]] std::size_t loadedCount() const override { return core_->loaded.size(); }

  [[nodiscard]] const std::filesystem::path& root() const override { return root_; }

 private:
  [[nodiscard]] std::filesystem::path fileOf(const std::filesystem::path& path) const {
    return detail::assetFile(root_, path);
  }
  static std::vector<unsigned char> readFile(const std::filesystem::path& file) {
    const std::unique_ptr<std::FILE, int (*)(std::FILE*)> opened{openFile(file, "rb"), std::fclose};
    if (opened == nullptr) {
      throw std::runtime_error("cannot open the file");
    }
    std::vector<unsigned char> bytes;
    unsigned char part[16384];
    while (const std::size_t count = std::fread(part, 1, sizeof(part), opened.get())) {
      bytes.insert(bytes.end(), part, part + count);
    }
    bytes.shrink_to_fit();
    return bytes;
  }

  void passWordsOn() const {
    for (const auto& [key, weak] : core_->loaded) {
      if (const std::shared_ptr<const detail::FontEntry> entry = weak.lock()) {
        entry->font->setWordLists(core_->words);
        addAgain(*entry);
      }
    }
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
