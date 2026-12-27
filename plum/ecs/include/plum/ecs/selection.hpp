// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <concepts>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "plum/platform/input.hpp"

namespace plum {

/// Which items of a list, a table or a tree are chosen, by their keys, and how a click or a key
/// changes that. Plain data and functions: widgets keep an ItemSelection in their component
/// (ListView::selection) and call these from their handlers; application code may as well.

/// The key widgets know an item by, from the application's own: a number or an enum is itself,
/// a text its 64-bit hash (the same in every run and on every system, so it can be saved),
/// anything else its std::hash (which may differ in the next run: not to be saved).
template <typename K>
[[nodiscard]] constexpr std::uint64_t itemKey(const K& key) {
  if constexpr (std::is_enum_v<K>) {
    return static_cast<std::uint64_t>(std::to_underlying(key));
  } else if constexpr (std::convertible_to<const K&, std::string_view>) {
    std::uint64_t hash = 0xcbf29ce484222325ULL;  // FNV-1a
    for (const char c : std::string_view{key}) {
      hash = (hash ^ static_cast<unsigned char>(c)) * 0x100000001b3ULL;
    }
    return hash;
  } else if constexpr (!std::floating_point<K> && std::convertible_to<const K&, std::uint64_t>) {
    return static_cast<std::uint64_t>(key);
  } else {
    return std::hash<K>{}(key);
  }
}

enum class SelectionMode : std::uint8_t {
  None,      // nothing can be selected: rows are the application's alone
  Single,    // one item
  Multiple,  // any number: Ctrl (Cmd on a Mac) adds and removes one, Shift takes a range
};

/// The chosen items. Set it from code as you like; keys of items that are not (yet, any more)
/// in the list do no harm and stay.
struct ItemSelection {
  SelectionMode mode{SelectionMode::None};
  std::vector<std::uint64_t> keys{};       // in the order they were chosen (a range: as listed)
  std::optional<std::uint64_t> current{};  // where the user is: the keyboard goes on from here
  std::optional<std::uint64_t> anchor{};   // the other end of a range taken with Shift

  friend bool operator==(const ItemSelection&, const ItemSelection&) = default;
};

/// What a click or key does to the selection besides choosing one item instead of the others.
struct SelectionGesture {
  bool toggle{false};  // adds the item, or removes it; the others stay
  bool extend{false};  // all items from the anchor to this one (with `toggle`: and the others stay)

  friend bool operator==(const SelectionGesture&, const SelectionGesture&) = default;
};
/// Shift extends, the platform's primary modifier (Cmd on a Mac, else Ctrl) toggles.
[[nodiscard]] SelectionGesture selectionGesture(const KeyModifiers& modifiers, ShortcutStyle style);

/// Whether `key` is chosen.
[[nodiscard]] bool isSelected(const ItemSelection& selection, std::uint64_t key);
/// The current item, else the first chosen one.
[[nodiscard]] std::optional<std::uint64_t> currentItem(const ItemSelection& selection);
/// Chooses `key` as `gesture` says and makes it the current item. `order`: the keys of all
/// items as they are listed (ranges need it). Gestures count in Multiple only. Returns whether
/// `keys` changed.
bool selectItem(ItemSelection& selection, std::span<const std::uint64_t> order, std::uint64_t key,
                SelectionGesture gesture = {});
/// Chooses all of `order` (Multiple only). Returns whether `keys` changed.
bool selectAllItems(ItemSelection& selection, std::span<const std::uint64_t> order);

}  // namespace plum
