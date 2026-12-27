// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal to the widgets: how wide a table's columns are and in which order they are shown.
// Worked out from the columns and the room alone, never from the cells there are: those change
// while the rows scroll. A column's number is its place in TableView::columns everywhere; a
// `place` is where it is shown.

#include <span>
#include <vector>

#include "plum/ecs/table_view.hpp"

namespace plum::detail {

/// The columns' widths in `room` pixels. `byUser`: TableView::widths. Growing columns share by
/// weight what the others leave, in whole pixels, none less than its minimum; together the
/// columns may be wider than the room (the table scrolls sideways) or, without a growing one,
/// narrower.
[[nodiscard]] std::vector<float> tableColumnWidths(std::span<const TableColumn> columns, std::span<const float> byUser,
                                                   float room);

/// The width the user gave a column, if any.
[[nodiscard]] float userColumnWidth(std::span<const float> byUser, std::size_t column);

/// The columns by the place they are shown at: `order` (TableView::order) without what is no
/// column or repeated, then those it does not have.
[[nodiscard]] std::vector<int> shownColumns(std::size_t count, std::span<const int> order);
/// ... and the other way round: the place of each column.
[[nodiscard]] std::vector<int> columnPlaces(std::span<const int> shown);

}  // namespace plum::detail
