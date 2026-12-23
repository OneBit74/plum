// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal to the widgets: how wide a table's columns are. Worked out from the columns and the
// room alone, never from the cells there are: those change while the rows scroll.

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

}  // namespace plum::detail
