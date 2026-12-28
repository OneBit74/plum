// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal to the widgets: the keys of a long list's items in order, and where each is. Built
// when the list changes (O(items)); a look-up costs O(log items) in a list whose keys rise
// (ids in the order they were given out), else one hash look-up.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace plum::detail {

/// Tells items with equal keys apart: the `nth` one with `key`, from 0.
struct ItemId {
  std::uint64_t key{0};
  std::size_t nth{0};
  friend bool operator==(const ItemId&, const ItemId&) = default;
};

class ItemKeys {
 public:
  /// Whether they differ from those until now.
  bool set(std::vector<std::uint64_t> keys);

  [[nodiscard]] std::size_t size() const { return keys_.size(); }
  [[nodiscard]] std::uint64_t operator[](std::size_t slot) const { return keys_[slot]; }
  [[nodiscard]] std::span<const std::uint64_t> all() const { return keys_; }
  /// The slot of the first item with `key`.
  [[nodiscard]] std::optional<std::size_t> find(std::uint64_t key) const;
  [[nodiscard]] std::optional<std::size_t> find(const ItemId& id) const;
  [[nodiscard]] ItemId idAt(std::size_t slot) const;

 private:
  std::vector<std::uint64_t> keys_;
  bool rising_{true};
  std::unordered_map<std::uint64_t, std::size_t> first_;                // unless rising_
  std::unordered_map<std::uint64_t, std::vector<std::size_t>> doubled_;  // all slots of keys used twice
};

}  // namespace plum::detail

template <>
struct std::hash<plum::detail::ItemId> {
  std::size_t operator()(const plum::detail::ItemId& id) const noexcept {
    return std::hash<std::uint64_t>{}(id.key ^ (static_cast<std::uint64_t>(id.nth) * 0x9e3779b97f4a7c15ULL));
  }
};
