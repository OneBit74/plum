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
#include <vector>

#include <flecs.h>

#include "plum/ecs/focus.hpp"

namespace plum::detail {

/// Adds or removes a tag when that changes something.
void setTag(flecs::entity e, flecs::id_t tag, bool wanted);

void registerListRows(const flecs::world& world);
/// Once per container: its keys. `container` != `widget`: a part of the widget.
void setUpListRows(flecs::entity widget, flecs::entity container);
/// Makes, keeps and deletes rows as the items, the view and the selection now are. `rowHeight`:
/// of all rows, 0: as high as the first ones are. Returns whether anything was looked at anew:
/// then there may be new rows.
bool updateListRows(flecs::entity widget, float rowHeight);

/// Makes an item the current one, scrolls it into view and gives its row the focus.
void goToItem(flecs::entity widget, std::uint64_t key);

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
