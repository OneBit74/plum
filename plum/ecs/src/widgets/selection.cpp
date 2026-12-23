// SPDX-License-Identifier: MPL-2.0
// The selection of lists, tables and trees (selection.hpp).
#include "plum/ecs/selection.hpp"

#include <algorithm>
#include <iterator>
#include <unordered_set>
#include <utility>

namespace plum {
namespace {

// The keys from the anchor to `key` as they are listed; empty when the anchor is not listed.
std::span<const std::uint64_t> rangeTo(std::span<const std::uint64_t> order, std::uint64_t anchor, std::uint64_t key) {
  auto from = std::ranges::find(order, anchor);
  auto to = std::ranges::find(order, key);
  if (from == order.end() || to == order.end()) {
    return {};
  }
  if (to < from) {
    std::swap(from, to);
  }
  return {from, to + 1};
}

}  // namespace

SelectionGesture selectionGesture(const KeyModifiers& modifiers, ShortcutStyle style) {
  return {.toggle = primaryModifier(modifiers, style), .extend = modifiers.shift};
}

bool isSelected(const ItemSelection& selection, std::uint64_t key) { return std::ranges::contains(selection.keys, key); }

std::optional<std::uint64_t> currentItem(const ItemSelection& selection) {
  if (selection.current || selection.keys.empty()) {
    return selection.current;
  }
  return selection.keys.front();
}

bool selectItem(ItemSelection& selection, std::span<const std::uint64_t> order, std::uint64_t key,
                SelectionGesture gesture) {
  if (selection.mode == SelectionMode::None) {
    return false;
  }
  if (selection.mode == SelectionMode::Single) {
    gesture = {};
  }
  if (gesture.extend) {
    const std::uint64_t anchor = selection.anchor.value_or(currentItem(selection).value_or(key));
    if (const std::span<const std::uint64_t> range = rangeTo(order, anchor, key); !range.empty()) {
      std::vector<std::uint64_t> keys;
      if (gesture.toggle) {
        keys = selection.keys;
      }
      const std::unordered_set<std::uint64_t> had(keys.begin(), keys.end());
      std::ranges::copy_if(range, std::back_inserter(keys), [&](std::uint64_t k) { return !had.contains(k); });
      selection.anchor = anchor;
      selection.current = key;
      return std::exchange(selection.keys, keys) != selection.keys;
    }
  }
  selection.current = key;
  selection.anchor = key;
  if (gesture.toggle) {
    if (std::erase(selection.keys, key) == 0) {
      selection.keys.push_back(key);
    }
    return true;
  }
  if (selection.keys.size() == 1 && selection.keys.front() == key) {
    return false;
  }
  selection.keys.assign(1, key);
  return true;
}

bool selectAllItems(ItemSelection& selection, std::span<const std::uint64_t> order) {
  if (selection.mode != SelectionMode::Multiple || std::ranges::equal(selection.keys, order)) {
    return false;
  }
  selection.keys.assign(order.begin(), order.end());
  return true;
}

}  // namespace plum
