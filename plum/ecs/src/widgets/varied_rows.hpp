// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal to the widgets: rows of different heights in lists and tables (docs/ALGORITHMS.md, "Rows
// of different heights"). Either the program gives the heights (rowHeights()), then every place is
// exact, or a row is as high as its content: then the rows that were laid out are measured, their
// heights kept by their items' keys, and the others count as an estimate. When a height turns out
// to be another one the scroll container moves along, so that what is in view stays where it is.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "item_keys.hpp"
#include "row_offsets.hpp"
#include "virtual_rows.hpp"

namespace plum::detail {

/// What a scroll container shows of rows, as it was laid out last. (VariedRows moves it when it
/// scrolls.)
struct RowsPlace {
  flecs::entity container{};  // that has the rows
  flecs::entity scroller{};  // invalid: there is none, every item has a row
  std::optional<glm::vec2> span{};  // of y, from where the first row begins; nullopt: not laid out
};
/// `firstChild`: the first row or spacer `container` has (invalid: none yet).
RowsPlace placeOfRows(flecs::entity container, flecs::entity firstChild);

/// A row with its item's slot and what the item is known by.
struct MeasuredRow {
  std::size_t slot{0};
  ItemId id{};
  float height{0.0F};
};

/// Where a list is scrolled to, to be found again when heights are others: an item, and how far its
/// row is scrolled out at the top.
struct RowPlace {
  std::uint64_t key{0};
  float into{0.0F};
};

class VariedRows {
 public:
  /// `given`: the program gives the heights, else they are measured.
  explicit VariedRows(bool given) : given_(given) {}

  [[nodiscard]] bool given() const { return given_; }
  [[nodiscard]] const RowOffsets& offsets() const { return offsets_; }

  /// At the start of each update, after the last layout and before anything else here.
  void begin(const RowsPlace& place);

  /// The list has other items now, or others in between. `heights`: as given, else none: rows known
  /// by their keys keep theirs.
  void setItems(const ItemKeys& keys, std::vector<float> heights);
  /// The program gives the same items other heights. Whether they are.
  bool give(RowsPlace& place, std::vector<float> heights);
  void setGap(float gap) { offsets_.setGap(gap); }

  /// The heights rows have with other widths or another text size than before: those known hold no
  /// more. measure() forgets them when the rows are laid out anew.
  void restyle() { stale_ = true; }
  /// Takes the heights of the rows there are. `estimate`: what the others count as, 0: the average
  /// of the first ones. Whether spacers have another height now.
  bool measure(RowsPlace& place, std::span<const MeasuredRow> rows, float estimate);
  /// Whether the last measure() found something new: another one may follow.
  [[nodiscard]] bool settling() const { return settling_; }

  /// Which slots get rows and which is the first shown whole.
  [[nodiscard]] RowsInView view(const RowsPlace& place) const;
  /// The slot a page further, or back: one row stays to go by.
  [[nodiscard]] std::size_t slotPageAfter(std::size_t slot, bool down) const;

  /// Whether a row is in view where the container is scrolling to.
  [[nodiscard]] bool willShow(const RowsPlace& place, std::size_t slot) const;

  /// At the end of each update: where it was scrolled to by then.
  void remember(const RowsPlace& place);

  /// The place to keep between runs; nullopt: at the top.
  [[nodiscard]] std::optional<RowPlace> scrolledTo(const RowsPlace& place, const ItemKeys& keys) const;
  /// Scrolls to where `to` is now. False: not yet, no height is known.
  bool scrollTo(RowsPlace& place, const ItemKeys& keys, const RowPlace& to);

 private:
  // An offset of the scroll container as the last update left it.
  struct Seen {
    float offset{0.0F};
    bool end{false};  // as far down as it went
  };
  // What stays in its place while heights change.
  struct Anchor {
    std::size_t slot{0};
    double top{0.0};
    float offset{0.0F};  // where the container was scrolled to, before layout clamped it
    bool end{false};     // it was meant to be at the end
    double out{0.0};       // how much of the slot's row is above the view
    double height{0.0};    // of that row
  };
  [[nodiscard]] std::size_t anchorSlot(double top, double height) const;
  [[nodiscard]] Anchor anchorOf(const RowsPlace& place, float offset, const Seen& seen) const;
  // What `change` does to the heights known.
  enum class Heights : std::uint8_t { Corrected,  // of some rows
                                      Found,      // of rows that had none, or the estimate
                                      Anew };     // of all: they were laid out in another width
  /// Runs `change`, which changes heights, and scrolls the container along.
  template <typename Change>
  void keepingPlace(RowsPlace& place, Heights what, const Change& change);

  bool given_;
  RowOffsets offsets_;
  std::unordered_map<ItemId, float> measured_;  // also of items that are gone: a filter may bring them back
  bool stale_{false};
  bool settling_{false};
  float viewHeight_{0.0F};
  Seen offset_;
  Seen target_;
  bool offsetEnds_{false};  // as this update found it: Seen::end to be
  bool targetEnds_{false};
  std::optional<std::size_t> pinned_;  // the anchor while a place is being gone to
};

}  // namespace plum::detail
