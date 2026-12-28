// SPDX-License-Identifier: MPL-2.0
#include "item_keys.hpp"

#include <algorithm>
#include <functional>
#include <utility>

namespace plum::detail {

bool ItemKeys::set(std::vector<std::uint64_t> keys) {
  if (keys == keys_) {
    return false;  // an item changed, not the list: everything is where it was
  }
  keys_ = std::move(keys);
  first_.clear();
  doubled_.clear();
  rising_ = std::ranges::adjacent_find(keys_, std::ranges::greater_equal{}) == keys_.end();
  if (rising_) {
    return true;
  }
  first_.reserve(keys_.size());
  for (std::size_t slot = 0; slot < keys_.size(); ++slot) {
    if (const auto [at, added] = first_.emplace(keys_[slot], slot); !added) {
      std::vector<std::size_t>& slots = doubled_[keys_[slot]];
      if (slots.empty()) {
        slots.push_back(at->second);
      }
      slots.push_back(slot);
    }
  }
  return true;
}

std::optional<std::size_t> ItemKeys::find(std::uint64_t key) const {
  if (rising_) {
    const auto at = std::ranges::lower_bound(keys_, key);
    return at != keys_.end() && *at == key ? std::optional{static_cast<std::size_t>(at - keys_.begin())} : std::nullopt;
  }
  const auto at = first_.find(key);
  return at != first_.end() ? std::optional{at->second} : std::nullopt;
}

std::optional<std::size_t> ItemKeys::find(const ItemId& id) const {
  if (id.nth == 0) {
    return find(id.key);
  }
  const auto at = doubled_.find(id.key);
  return at != doubled_.end() && id.nth < at->second.size() ? std::optional{at->second[id.nth]} : std::nullopt;
}

ItemId ItemKeys::idAt(std::size_t slot) const {
  const auto at = doubled_.find(keys_[slot]);
  if (at == doubled_.end()) {
    return {.key = keys_[slot], .nth = 0};
  }
  return {.key = keys_[slot], .nth = static_cast<std::size_t>(std::ranges::lower_bound(at->second, slot) - at->second.begin())};
}

}  // namespace plum::detail
