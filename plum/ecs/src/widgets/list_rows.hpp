// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal to the widgets: the rows of ListView and TableView. A row per item of a ListSource
// for what is in view (virtual_rows.hpp), selected by pointer and keyboard as the ItemSelection
// of the widget's component says, with one Tab stop. The `widget` is the entity with that
// component; its rows are its own children (a list) or those of a part of it, the `container`
// (a table, whose header stands beside them). In a table with a cell cursor (table_cells.hpp) a cell
// of a row takes the focus in the row's place.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include <flecs.h>

#include "varied_rows.hpp"

#include "plum/ecs/focus.hpp"

namespace plum::detail {

/// Adds or removes a tag when that changes something.
void setTag(flecs::entity e, flecs::id_t tag, bool wanted);

void registerListRows(const flecs::world& world);
/// Once per container: its keys. `container` != `widget`: a part of the widget.
void setUpListRows(flecs::entity widget, flecs::entity container);

/// How high the rows are, unless the program gave a height for each (rowHeights()).
struct RowSizing {
  /// Of all rows, 0: as high as the first ones are. With `fit`: what rows not seen yet count as.
  float height{0.0F};
  bool fit{false};  // each as high as its content
  /// The widget gives rows other widths or another text size in this step: their heights are others
  /// after the next layout.
  bool restyled{false};
};
/// Makes, keeps and deletes rows as the items, the view and the selection now are. Returns whether
/// anything was looked at anew: then there may be new rows.
bool updateListRows(flecs::entity widget, const RowSizing& sizing);

/// Where the rows are scrolled to, by an item and not by pixels: where rows fit their content, the
/// pixels above an item depend on which rows were seen. nullopt: at the top, or pixels will do.
[[nodiscard]] std::optional<RowPlace> rowsScrolledTo(flecs::entity widget);
/// Whether the rows are as high as their content.
[[nodiscard]] bool rowsFitContent(flecs::entity widget);
/// Whether a place given to scrollRowsTo() still waits for its item.
[[nodiscard]] bool rowsScrollPending(flecs::entity widget);
/// Scrolls there as soon as the heights of some rows are known.
void scrollRowsTo(flecs::entity widget, const RowPlace& place);

/// Makes an item the current one, scrolls it into view and gives its row the focus.
void goToItem(flecs::entity widget, std::uint64_t key);

/// Selects an item as an arrow key that leads to it would: it is the only one selected, has the focus,
/// and the application is told.
void selectItemByUser(flecs::entity widget, std::uint64_t key);
/// The item `step` places after the one with `key`, in the order the rows have; nullopt: there is none.
[[nodiscard]] std::optional<std::uint64_t> itemBeside(flecs::entity widget, std::uint64_t key, int step);
/// Where an item is in the list as that is now.
[[nodiscard]] std::optional<std::size_t> itemPlace(flecs::entity widget, std::uint64_t key);
/// An item has another key now: what is selected follows it.
void renameItem(flecs::entity widget, std::uint64_t from, std::uint64_t to);

/// Typing in a list whose items have a text: goes to the next item that starts with it.
void goToTyped(flecs::entity list, TextInput& input);

/// The rows there are now, in order.
[[nodiscard]] std::vector<flecs::entity> listRowsOf(flecs::entity widget);
/// The row Tab stops at; invalid: none, as nothing can be gone to with the keys.
[[nodiscard]] flecs::entity listTabStop(flecs::entity widget);
/// How many items the widget shows, those without a row included.
[[nodiscard]] std::size_t listItemCount(flecs::entity widget);

/// Whether something in the row (or cell) can be operated by itself: then screen readers get
/// nodes for what is in it.
[[nodiscard]] bool holdsControls(flecs::entity row);

}  // namespace plum::detail
