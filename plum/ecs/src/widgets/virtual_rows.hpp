// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal to the widgets: rows only for what a scroll container shows (docs/ALGORITHMS.md,
// "Virtualized rows"). A widget has a list of items, all rows of one height, each item a slot
// of it. Items in view get a row (an entity the widget makes); spacers stand for the others,
// so rows stand where they would if all were made and the container scrolls the full height.
//
//     RowsWanted<std::uint64_t> wanted{.count = items.size(), .slots = slotsInView(list, height)...};
//     const VirtualRows made = buildVirtualRows(list, wanted, rowsNow, keyAt, makeRow, updateRow);
//     placeVirtualRows(list, made);
//
// Two updates of the widgets are enough when the height of a row is not known yet: the first
// makes kFirstRows, the next one, after their layout, measures them (measuredRowHeight()).

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

namespace plum::detail {

/// Stands for slots without rows: as high as their rows with the gaps between them.
struct RowSpacer {};

/// Rows made around the view, above and below it.
inline constexpr std::ptrdiff_t kOverscanRows = 8;
/// Rows made before their height is known.
inline constexpr std::size_t kFirstRows = 32;

/// Which slots get rows, end exclusive (not clamped to the number of items).
struct SlotRange {
  std::ptrdiff_t first{0};
  std::ptrdiff_t end{-1};  // -1: all
  [[nodiscard]] bool all() const { return end < 0; }
  friend bool operator==(const SlotRange&, const SlotRange&) = default;
};

/// The slots in view of the nearest vertical scroll container around `container`, whose
/// children the rows are, with kOverscanRows on each side; all slots outside a scroll
/// container; the first kFirstRows while `rowHeight` is unknown (0).
SlotRange slotsInView(flecs::entity container, float rowHeight);

/// The height of the first of `rows` that is laid out, or 0.
float measuredRowHeight(std::span<const flecs::entity> rows);

/// The child of `container` that has the keyboard focus or holds what has it (a text field
/// in a row); invalid: none.
flecs::entity childWithFocus(flecs::entity container);

/// What happens to the row of an item that needs none any more.
enum class RowReuse : std::uint8_t {
  Never,         // deleted: rows keep what belongs to their item (handlers, typed text)
  ForOtherItems  // shows another item, when `updateRow` sets everything a row shows; fewer
                 // entities made and deleted while scrolling
};

template <typename Key>
struct RowsWanted {
  std::size_t count{0};  // of all items
  SlotRange slots{};
  /// Items that have rows also out of view: the selected one, the one focus moves to. The row
  /// with the focus always stays.
  std::vector<Key> keep{};
  float rowHeight{0.0F};
  float gap{0.0F};
  RowReuse reuse{RowReuse::Never};
};

/// The rows there are: each with the key of its item.
template <typename Key>
using KeyedRows = std::vector<std::pair<Key, flecs::entity>>;

struct VirtualRows {
  std::vector<flecs::entity> rows;      // in order
  std::vector<flecs::entity> children;  // rows and spacers in order
  std::vector<flecs::entity> removed;   // rows and spacers no longer needed
  bool focusLost{false};                // the row with the focus is among them
};

/// Orders the children and deletes what is no longer needed.
void placeVirtualRows(flecs::entity container, const VirtualRows& made);

/// The spacers between rows: each stands for a run of slots without rows.
class SpacerRun {
 public:
  /// Uses the spacers `container` has.
  SpacerRun(flecs::entity container, float rowHeight, float gap);

  void skip() { ++skipped_; }
  /// Ends the run, if there is one, with a spacer as the next child.
  void close(std::vector<flecs::entity>& children);
  [[nodiscard]] std::span<const flecs::entity> unused() const { return std::span{spacers_}.subspan(used_); }

 private:
  flecs::entity container_;
  std::vector<flecs::entity> spacers_;
  float rowHeight_;
  float gap_;
  std::size_t used_{0};
  std::ptrdiff_t skipped_{0};
};

/// Which slots get rows: those of `wanted.slots`, and those of the items in `wanted.keep` and
/// of the focused row. `keyAt(slot)`: the item's key.
template <typename Key, typename KeyAt>
std::vector<bool> slotsWithRows(const RowsWanted<Key>& wanted, const std::optional<Key>& focused, const KeyAt& keyAt) {
  std::vector<bool> made(wanted.count, wanted.slots.all());
  if (wanted.slots.all()) {
    return made;
  }
  const std::ptrdiff_t end = std::min(wanted.slots.end, static_cast<std::ptrdiff_t>(wanted.count));
  for (std::ptrdiff_t s = wanted.slots.first; s < end; ++s) {
    made[static_cast<std::size_t>(s)] = true;
  }
  std::unordered_set<Key> kept(wanted.keep.begin(), wanted.keep.end());
  if (focused) {
    kept.insert(*focused);
  }
  for (std::size_t s = 0; s < wanted.count && !kept.empty(); ++s) {
    if (kept.erase(keyAt(s)) > 0) {
      made[s] = true;
    }
  }
  return made;
}

/// The existing rows, kept per key. With RowReuse::ForOtherItems, rows of items that need
/// none are handed out for new ones, except the row with the focus.
template <typename Key>
class RowPool {
 public:
  RowPool(const KeyedRows<Key>& existing, const std::unordered_set<Key>& needed, flecs::entity focused, RowReuse reuse) {
    for (const auto& [key, row] : existing) {
      const bool spare = reuse == RowReuse::ForOtherItems && row != focused && !needed.contains(key);
      if (spare) {
        spare_.push_back(row);
      } else if (!byKey_.emplace(key, row).second) {
        doubled_.push_back(row);  // two items with one key: the first has the row
      }
    }
  }

  /// The key's row, else a spare one, else an invalid entity: make one.
  flecs::entity take(const Key& key) {
    flecs::entity row;
    if (const auto found = byKey_.find(key); found != byKey_.end()) {
      row = found->second;
      byKey_.erase(found);
    } else if (!spare_.empty()) {
      row = spare_.back();
      spare_.pop_back();
    }
    return row;
  }

  /// The rows nobody took.
  [[nodiscard]] std::vector<flecs::entity> unused() const {
    std::vector<flecs::entity> rows = spare_;
    for (const auto& [key, row] : byKey_) {
      rows.push_back(row);
    }
    rows.insert(rows.end(), doubled_.begin(), doubled_.end());
    return rows;
  }

 private:
  std::unordered_map<Key, flecs::entity> byKey_;
  std::vector<flecs::entity> spare_;
  std::vector<flecs::entity> doubled_;
};

/// The rows for `wanted`: `keyAt(slot)` gives an item's key, `makeRow(slot)` makes a row as a
/// child of `container`, `updateRow(row, slot)` brings a new, kept or reused one up to its
/// item. Lay them out in order with placeVirtualRows() (it deletes the rest: read what is
/// needed of the removed rows before).
template <typename Key, typename KeyAt, typename MakeRow, typename UpdateRow>
VirtualRows buildVirtualRows(flecs::entity container, const RowsWanted<Key>& wanted, const KeyedRows<Key>& existing,
                             const KeyAt& keyAt, const MakeRow& makeRow, const UpdateRow& updateRow) {
  const flecs::entity focusedRow = childWithFocus(container);
  std::optional<Key> focused;
  for (const auto& [key, row] : existing) {
    if (row == focusedRow) {
      focused = key;
    }
  }
  const std::vector<bool> slots = slotsWithRows(wanted, focused, keyAt);
  std::unordered_set<Key> needed;
  if (wanted.reuse == RowReuse::ForOtherItems) {
    for (std::size_t s = 0; s < wanted.count; ++s) {
      if (slots[s]) {
        needed.insert(keyAt(s));
      }
    }
  }
  RowPool<Key> pool{existing, needed, focusedRow, wanted.reuse};
  SpacerRun gaps{container, wanted.rowHeight, wanted.gap};
  VirtualRows made;
  for (std::size_t s = 0; s < wanted.count; ++s) {
    if (!slots[s]) {
      gaps.skip();
      continue;
    }
    gaps.close(made.children);
    flecs::entity row = pool.take(keyAt(s));
    if (!row.is_valid()) {
      row = makeRow(s);
    }
    made.rows.push_back(row);
    made.children.push_back(row);
    updateRow(row, s);
  }
  gaps.close(made.children);
  made.removed = pool.unused();
  for (const flecs::entity row : made.removed) {
    made.focusLost = made.focusLost || row == focusedRow;
  }
  made.removed.insert(made.removed.end(), gaps.unused().begin(), gaps.unused().end());
  return made;
}

}  // namespace plum::detail
