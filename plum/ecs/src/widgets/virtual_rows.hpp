// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal to the widgets: rows only for what a scroll container shows (docs/ALGORITHMS.md,
// "Virtualized rows"). A widget has a list of items, all rows of one height (or of heights that
// varied_rows.hpp knows), each item a slot of it. Items in view get a row (an entity the widget makes); spacers stand for the others,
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
#include <functional>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "../layout_transition.hpp"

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

/// What a scroll container shows of rows.
struct RowsInView {
  SlotRange slots{};     // these get rows (kOverscanRows on each side included)
  std::size_t first{0};  // the first slot that is shown whole
  std::size_t page{1};   // as many are shown whole at once, at least one
  friend bool operator==(const RowsInView&, const RowsInView&) = default;
};
/// As slotsInView(), for a container that may scroll itself and may have other children before
/// its rows: `firstChild` is the first row or spacer it has (invalid: none yet), and where that
/// stands tells where the slots are. While nothing is laid out, also in a page that is not
/// shown, the first kFirstRows.
RowsInView rowsInView(flecs::entity container, flecs::entity firstChild, float rowHeight);

/// The part of `container` that the nearest vertical scroll container around it shows, as a span of
/// y in the container's own coordinates; nullopt outside one, or before it is laid out.
std::optional<glm::vec2> viewedSpan(flecs::entity container);
/// The nearest vertical scroll container, `container` itself included; invalid: none.
flecs::entity rowScroller(flecs::entity container);

/// The height of the first of `rows` that is laid out, or 0.
float measuredRowHeight(std::span<const flecs::entity> rows);

/// The child of `container` that has the keyboard focus or holds what has it (a text field
/// in a row); invalid: none.
flecs::entity childWithFocus(flecs::entity container);
/// ... that has the tag `tag` or holds an entity with it. `holder`: gets that entity.
flecs::entity childWith(flecs::entity container, flecs::id_t tag, flecs::entity* holder = nullptr);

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
  /// Finds a key's slot. Without it the items are looked through for those in `keep` and for
  /// the focused one, which costs O(count).
  std::function<std::optional<std::size_t>(const Key&)> slotOf{};
  float rowHeight{0.0F};
  float gap{0.0F};
  RowReuse reuse{RowReuse::Never};
  /// Rows of different heights: how high those from slot `first` to before `end` are with the gaps
  /// between them, instead of by `rowHeight` and `gap`.
  std::function<float(std::size_t first, std::size_t end)> heightOf{};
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

/// The spacers of a container: each stands for a run of slots without rows.
class Spacers {
 public:
  /// Uses the spacers `container` has.
  explicit Spacers(flecs::entity container);

  /// Adds a spacer `height` high as the next child.
  void add(std::vector<flecs::entity>& children, float height);
  [[nodiscard]] std::span<const flecs::entity> unused() const { return std::span{spacers_}.subspan(used_); }

 private:
  flecs::entity container_;
  std::vector<flecs::entity> spacers_;
  std::size_t used_{0};
};

/// Which slots get rows, in order: those of `wanted.slots`, and those of the items in
/// `wanted.keep` and of the focused row. `keyAt(slot)`: the item's key.
template <typename Key, typename KeyAt>
std::vector<std::size_t> slotsWithRows(const RowsWanted<Key>& wanted, const std::optional<Key>& focused, const KeyAt& keyAt) {
  const auto count = static_cast<std::ptrdiff_t>(wanted.count);
  const std::ptrdiff_t first = wanted.slots.all() ? 0 : std::min(wanted.slots.first, count);
  const std::ptrdiff_t end = wanted.slots.all() ? count : std::clamp(wanted.slots.end, first, count);
  std::vector<std::size_t> slots;
  slots.reserve(static_cast<std::size_t>(end - first) + wanted.keep.size() + 1);
  for (std::ptrdiff_t s = first; s < end; ++s) {
    slots.push_back(static_cast<std::size_t>(s));
  }
  if (wanted.slots.all()) {
    return slots;
  }
  std::unordered_set<Key> kept(wanted.keep.begin(), wanted.keep.end());
  if (focused) {
    kept.insert(*focused);
  }
  if (wanted.slotOf) {
    for (const Key& key : kept) {
      if (const std::optional<std::size_t> slot = wanted.slotOf(key)) {
        slots.push_back(*slot);
      }
    }
  } else {
    for (std::size_t s = 0; s < wanted.count && !kept.empty(); ++s) {
      if (kept.erase(keyAt(s)) > 0) {
        slots.push_back(s);
      }
    }
  }
  std::ranges::sort(slots);
  const auto twice = std::ranges::unique(slots);
  slots.erase(twice.begin(), twice.end());
  return slots;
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
      forgetLayoutPlace(row);  // it does not ease from another item's place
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
  const std::vector<std::size_t> slots = slotsWithRows(wanted, focused, keyAt);
  std::unordered_set<Key> needed;
  if (wanted.reuse == RowReuse::ForOtherItems) {
    for (const std::size_t s : slots) {
      needed.insert(keyAt(s));
    }
  }
  RowPool<Key> pool{existing, needed, focusedRow, wanted.reuse};
  Spacers spacers{container};
  VirtualRows made;
  std::size_t next = 0;  // the slot after the last row
  const auto skipTo = [&](std::size_t slot) {
    if (slot > next) {
      const std::size_t rows = slot - next;
      spacers.add(made.children, wanted.heightOf ? wanted.heightOf(next, slot)
                                                 : (static_cast<float>(rows) * wanted.rowHeight) + (static_cast<float>(rows - 1) * wanted.gap));
    }
  };
  for (const std::size_t s : slots) {
    skipTo(s);
    next = s + 1;
    flecs::entity row = pool.take(keyAt(s));
    if (!row.is_valid()) {
      row = makeRow(s);
    }
    made.rows.push_back(row);
    made.children.push_back(row);
    updateRow(row, s);
  }
  skipTo(wanted.count);
  made.removed = pool.unused();
  for (const flecs::entity row : made.removed) {
    made.focusLost = made.focusLost || row == focusedRow;
  }
  made.removed.insert(made.removed.end(), spacers.unused().begin(), spacers.unused().end());
  return made;
}

}  // namespace plum::detail
