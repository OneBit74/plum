// SPDX-License-Identifier: MPL-2.0
#pragma once

// The live entries of a cache by their files and by the paths that led to them (internal to
// image_cache.cpp and font_cache.cpp).

#include <algorithm>
#include <cstddef>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>

namespace plum::detail {

/// What a cache has loaded: `Entry::key` names an entry's file, `Entry::askedAs` lists the paths
/// load() was asked for that led to it, so that both go with it. Finding the file behind a path
/// looks at the disk where a library's assets may be meant (assetFile()), too slow for every
/// entity that shows the same icon: ask findAsked() first.
template <typename Entry>
class LiveEntries {
 public:
  using Shared = std::shared_ptr<const Entry>;

  /// The entry that a path led to before; nullptr when it is not known or gone.
  [[nodiscard]] Shared findAsked(const std::string& asked) const { return find(asked_, asked); }
  [[nodiscard]] Shared findFile(const std::string& file) const { return find(files_, file); }
  /// `asked` leads to `entry`, which has its key.
  void remember(const std::string& asked, const Shared& entry) {
    files_[entry->key] = entry;
    asked_[asked] = entry;
    if (!std::ranges::contains(entry->askedAs, asked)) {
      entry->askedAs.push_back(asked);
    }
  }
  /// From an entry's destructor. What leads to another entry by now stays.
  void release(const Entry& entry) {
    for (const std::string& path : entry.askedAs) {
      eraseExpired(asked_, path);
    }
    eraseExpired(files_, entry.key);
  }
  /// Nothing leads to `entry` any more, although it lives.
  void forget(const Entry& entry) {
    std::erase_if(asked_, [&entry](const auto& item) { return item.second.lock().get() == &entry; });
    std::erase_if(files_, [&entry](const auto& item) { return item.second.lock().get() == &entry; });
  }
  /// Files came or went: paths are looked up again.
  void forgetAsked() { asked_.clear(); }

  /// Calls `visit` with every entry.
  template <typename F>
  void each(const F& visit) const {
    for (const auto& [file, weak] : files_) {
      if (const Shared entry = weak.lock()) {
        visit(entry);
      }
    }
  }
  [[nodiscard]] std::size_t size() const { return files_.size(); }

 private:
  using Map = std::unordered_map<std::string, std::weak_ptr<const Entry>>;

  static Shared find(const Map& map, const std::string& path) {
    const auto it = map.find(path);
    return it != map.end() ? it->second.lock() : nullptr;
  }
  static void eraseExpired(Map& map, const std::string& path) {
    if (const auto it = map.find(path); it != map.end() && it->second.expired()) {
      map.erase(it);
    }
  }

  Map files_;
  Map asked_;
};

}  // namespace plum::detail
