// SPDX-License-Identifier: MPL-2.0
// The cell cursor of tables (table_cells.hpp).
#include "table_cells.hpp"

#include <algorithm>
#include <utility>
#include <vector>

#include "../focus_search.hpp"
#include "list_rows.hpp"
#include "table_columns.hpp"
#include "widget_parts.hpp"

#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"

namespace plum::detail {
namespace {

// The cursor goes to the cell that has, or holds what has, the focus now.
void followFocus(flecs::entity focused) {
  // (The observer's entity belongs to a stage that must not be kept.)
  const flecs::entity cell = cellAround(flecs::entity{focused.world().get_world(), focused.id()});
  const flecs::entity table = cell.is_valid() ? tableOf(cell) : flecs::entity{};
  if (!hasCellCursor(table) || !cell.parent().has<ListRow>()) {
    return;
  }
  const auto [key, index] = cell.parent().get<ListRow>();
  const int column = cell.get<TableCellPart>().column;
  const std::optional<TableCell> before = tableCursor(table);
  if (before == TableCell{key, column}) {
    return;
  }
  TableView& view = table.ensure<TableView>();
  if (!view.selection.anchor) {
    view.selection.anchor = currentItem(view.selection);  // for a click with Shift
  }
  view.selection.current = key;
  view.cursorColumn = column;
  table.modified<TableView>();
  tellCursor(table, before, index);
}

}  // namespace

flecs::entity tableOf(flecs::entity part) {
  flecs::entity e = part;
  while (alive(e) && !e.has<TableView>()) {
    e = e.parent();
  }
  return e;
}

flecs::entity cellAround(flecs::entity e) {
  while (alive(e) && !e.has<TableCellPart>()) {
    e = e.parent();
  }
  return alive(e) ? e : flecs::entity{};
}

flecs::entity cellInRow(flecs::entity row, int column) {
  flecs::entity found;
  row.children([&](flecs::entity child) {
    if (const TableCellPart* part = child.try_get<TableCellPart>(); part != nullptr && part->column == column) {
      found = child;
    }
  });
  return found;
}

bool hasCellCursor(flecs::entity widget) {
  const TableView* view = alive(widget) ? widget.try_get<TableView>() : nullptr;
  return view != nullptr && view->cellCursor;
}

int cursorColumn(const TableView& view) {
  if (itemAt(view.columns, view.cursorColumn) != nullptr) {
    return view.cursorColumn;
  }
  const std::vector<int> shown = shownColumns(view.columns.size(), view.order);
  return shown.empty() ? 0 : shown.front();
}

flecs::entity focusOfRow(flecs::entity widget, flecs::entity row) {
  if (!hasCellCursor(widget)) {
    return row;
  }
  const flecs::entity cell = cellInRow(row, cursorColumn(widget.get<TableView>()));
  return cell.is_valid() ? cell : row;
}

flecs::entity cellAtPoint(flecs::entity row, glm::vec2 point) {
  flecs::entity found;
  row.children([&](flecs::entity cell) {
    if (found.is_valid() || !cell.has<TableCellPart>() || cell.has<Hidden>()) {
      return;  // (frozen columns come first: they hide what is under them)
    }
    const LayoutRect* rect = cell.try_get<LayoutRect>();
    const std::optional<glm::vec2> local = rect != nullptr ? toLocal(cell, point) : std::nullopt;
    if (local && glm::all(glm::greaterThanEqual(*local, glm::vec2{0.0F})) && glm::all(glm::lessThan(*local, rect->size))) {
      found = cell;
    }
  });
  return found;
}

std::optional<int> cursorColumnAfter(const TableView& view, Key key, bool toEnds) {
  const bool sideways = key == Key::Left || key == Key::Right;
  if ((!sideways && key != Key::Home && key != Key::End) || view.columns.empty()) {
    return std::nullopt;
  }
  const std::vector<int> shown = shownColumns(view.columns.size(), view.order);
  const bool forward = key == Key::Right || key == Key::End;
  if (!sideways || toEnds) {
    return forward ? shown.back() : shown.front();
  }
  const int at = columnPlaces(shown)[static_cast<std::size_t>(cursorColumn(view))];
  const int to = std::clamp(at + (forward ? 1 : -1), 0, static_cast<int>(shown.size()) - 1);
  return shown[static_cast<std::size_t>(to)];
}

void tellCursor(flecs::entity table, const std::optional<TableCell>& before, std::size_t index) {
  if (!alive(table)) {
    return;  // a handler ended it
  }
  if (const std::optional<TableCell> now = tableCursor(table); now && now != before) {
    table.emit<TableCursorMoved>({.key = now->key, .index = index, .column = now->column});
  }
}

bool enterCell(flecs::entity cell) {
  std::vector<flecs::entity> controls;
  collectFocusable(cell, controls);
  std::erase_if(controls, [&](flecs::entity e) { return e == cell || e.has<OutOfTabOrder>(); });
  if (controls.empty()) {
    return false;
  }
  requestFocus(cell.world(), controls.front());
  requestFrame(cell.world());
  return true;
}

TextAlign textAlignOf(LayoutJustify justify) {
  switch (justify) {
    case LayoutJustify::End:
      return TextAlign::Right;
    case LayoutJustify::Center:
      return TextAlign::Center;
    default:
      return TextAlign::Start;
  }
}

void ringInside(flecs::entity e) {
  const flecs::world world = e.world();
  const FocusRingStyle ring = world.has<FocusRingStyle>() ? world.get<FocusRingStyle>() : FocusRingStyle{};
  e.set<FocusRingMargin>({glm::vec2{-(ring.gap + ring.width)}});
}

void dressCells(flecs::entity table, std::span<const flecs::entity> rows, flecs::entity stop) {
  const flecs::world world = table.world();
  const TableView& view = table.get<TableView>();
  const bool cursor = view.cellCursor;
  const std::size_t columns = view.columns.size();
  const int column = cursorColumn(view);
  flecs::entity refocus;
  for (const flecs::entity row : rows) {
    if (cursor && row.has<Focused>()) {
      refocus = focusOfRow(table, row);  // there was no cursor before
    }
    std::vector<flecs::entity> cells;
    row.children([&](flecs::entity child) {
      if (child.has<TableCellPart>()) {
        cells.push_back(child);
      }
    });
    for (const flecs::entity cell : cells) {
      const int own = cell.get<TableCellPart>().column;
      const bool takes = cursor && std::cmp_less(own, columns);
      if (!takes && cell.has<Focused>() && alive(stop)) {
        refocus = focusOfRow(table, stop);  // its column is gone, or the cursor
      }
      setTag(cell, world.id<Focusable>(), takes);
      setTag(cell, world.id<HoldsTabStops>(), takes);
      setTag(cell, world.id<OutOfTabOrder>(), takes && (row != stop || own != column));
      if (!takes) {
        cell.remove<FocusRingMargin>();
      } else if (!cell.has<FocusRingMargin>()) {
        ringInside(cell);
      }
    }
  }
  if (refocus.is_valid()) {
    requestFocus(world, refocus);
    requestFrame(world);
  }
}

void registerTableCells(const flecs::world& world) {
  world.component<TableCellPart>();
  world.component<TableCursorMoved>();
  world.observer().with<Focused>().event(flecs::OnAdd).each([](flecs::entity focused) { followFocus(focused); });
}

}  // namespace plum::detail

namespace plum {

std::optional<TableCell> tableCursor(flecs::entity table) {
  if (!detail::hasCellCursor(table)) {
    return std::nullopt;
  }
  const TableView& view = table.get<TableView>();
  const std::optional<std::uint64_t> current = currentItem(view.selection);
  return current ? std::optional{TableCell{*current, detail::cursorColumn(view)}} : std::nullopt;
}

void goToTableCell(flecs::entity table, std::uint64_t key, int column) {
  if (detail::hasCellCursor(table)) {
    table.ensure<TableView>().cursorColumn = column;
    detail::goToItem(table, key);
  }
}

}  // namespace plum
