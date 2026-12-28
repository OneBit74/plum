// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal to the widgets: the cells of a table and the cursor on them (TableView::cellCursor).
// The rows and most keys are list_rows.cpp's, which asks here where a row takes the focus. The
// cursor is the current item and TableView::cursorColumn; it follows the focus, wherever that
// comes from (a key, a press, Tab, a screen reader).

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/table_view.hpp"
#include "plum/platform/input.hpp"

namespace plum::detail {

/// On a row's cell: its column, and the text in it when the table made that.
struct TableCellPart {
  int column{0};
  flecs::entity text{};
};

void registerTableCells(const flecs::world& world);

/// The table a part of it belongs to; invalid: none.
[[nodiscard]] flecs::entity tableOf(flecs::entity part);
/// The cell `e` is or is in; invalid: none.
[[nodiscard]] flecs::entity cellAround(flecs::entity e);
[[nodiscard]] flecs::entity cellInRow(flecs::entity row, int column);

/// Whether the widget with the rows (a list too) is a table with a cell cursor.
[[nodiscard]] bool hasCellCursor(flecs::entity widget);
/// The number of the column the cursor is in.
[[nodiscard]] int cursorColumn(const TableView& view);
/// What takes the focus for a row: the cell in the cursor's column, without a cell cursor the row.
[[nodiscard]] flecs::entity focusOfRow(flecs::entity widget, flecs::entity row);
/// On a row whose cells take the focus: the one a press at `point` (window pixels) is on.
[[nodiscard]] flecs::entity cellAtPoint(flecs::entity row, glm::vec2 point);

/// The column Left, Right, Home or End leads to from the cursor's; `toEnds`: the arrows go as far
/// as Home and End. nullopt: another key.
[[nodiscard]] std::optional<int> cursorColumnAfter(const TableView& view, Key key, bool toEnds);
/// Tells the application when the cursor is not on `before` any more. `index`: its item's.
void tellCursor(flecs::entity table, const std::optional<TableCell>& before, std::size_t index);
/// Enter or F2 on a cell: the focus goes to the first control in it. Whether there is one.
bool enterCell(flecs::entity cell);

/// How a cell's text stands in it.
[[nodiscard]] TextAlign textAlignOf(LayoutJustify justify);

/// Draws the focus ring of something that fills a cell inside it: cells clip what is in them.
void ringInside(flecs::entity e);

/// Makes the cells what the focus goes to, or no more: one Tab stop, in the row `stop`.
void dressCells(flecs::entity table, std::span<const flecs::entity> rows, flecs::entity stop);

}  // namespace plum::detail
