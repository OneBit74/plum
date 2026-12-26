// SPDX-License-Identifier: MPL-2.0
#pragma once

// Which live entry of a cache a path led to (internal to image_cache.cpp and font_cache.cpp).

#include <algorithm>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace plum::detail {

/// Paths as load() was asked for them -> the live entry each led to. Finding the file behind a
/// path looks at the disk where a library's assets may be meant (assetFile()), too slow for
/// every entity that shows the same icon. `Entry::askedAs` lists its paths, so that they go
/// with it.
template <typename Entry>
class AskedPaths {
 public:
  [[nodiscard]] std::shared_ptr<const Entry> find(const std::string& path) const {
    const auto it = entries_.find(path);
    return it != entries_.end() ? it->second.lock() : nullptr;
  }
  void remember(const std::string& path, const std::shared_ptr<const Entry>& entry) {
    entries_[path] = entry;
    if (!std::ranges::contains(entry->askedAs, path)) {
      entry->askedAs.push_back(path);
    }
  }
  /// From an entry's destructor. A path that leads to another entry by now stays.
  void release(const Entry& entry) {
    for (const std::string& path : entry.askedAs) {
      if (const auto it = entries_.find(path); it != entries_.end() && it->second.expired()) {
        entries_.erase(it);
      }
    }
  }
  /// Files came or went: paths are looked up again.
  void clear() { entries_.clear(); }

 private:
  std::unordered_map<std::string, std::weak_ptr<const Entry>> entries_;
};

}  // namespace plum::detail
