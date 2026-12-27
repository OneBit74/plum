// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal to the widgets: editing in the cells of a table (editable(), table_view.hpp). One cell
// of a table is edited at a time: a TextField in it, over the text it shows. Events only change what
// is known of the editing; the field is made and deleted in the table's step.

#include <cstdint>
#include <optional>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/render/renderer.hpp"

namespace plum::detail {

void registerTableEditing(const flecs::world& world);

/// Whether some column of the widget with the rows (a list too) is edited.
[[nodiscard]] bool hasEditableCells(flecs::entity widget);
/// Whether the cell's column is.
[[nodiscard]] bool isEditable(flecs::entity cell);
/// Whether `e` is the field of a cell that is edited.
[[nodiscard]] bool isCellEditor(flecs::entity e);
/// The item whose cell is edited: its row has to stay.
[[nodiscard]] std::optional<std::uint64_t> editedItem(flecs::entity widget);

/// Starts editing a cell, whether it has a row yet or not. False: its column is not edited.
bool startEditing(flecs::entity table, std::uint64_t key, int column);
/// F2 on a row that has the focus itself: its first cell that is edited, as the columns are shown.
bool startEditingRow(flecs::entity table, std::uint64_t key);
/// A double click on a row: the cell at `point` (window pixels).
bool startEditingAt(flecs::entity table, flecs::entity row, glm::vec2 point);

/// The table's step, after its rows are placed: makes the field, deletes one that is done with,
/// shows why a text was not taken.
void updateEditing(flecs::entity table, const IRenderer& renderer);

}  // namespace plum::detail
