// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <flecs.h>

#include "plum/core/state.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/selection.hpp"

namespace plum {

/// A column of a TableView.
struct TableColumn {
  std::string title{};
  /// Fixed pixels, percent of the table's width, grow: a share of what the others leave, by weight;
  /// or fit: as wide as its title and the widest content seen so far, without wrapping. Rows are seen
  /// when they come into view, so the column may grow while the table scrolls; it does not get narrower
  /// again (until the text size, the columns or the items bound to the table are others, or the user
  /// double clicks the divider after it).
  SizeRule width{SizeRule::grow()};
  float minWidth{40.0F};
  bool resizable{true};  // the user may drag the divider at its right edge
  bool sortable{false};  // its header asks for sorting (TableSortRequested)
  LayoutJustify align{LayoutJustify::Start};  // of the title and the cells: End for numbers
  /// What Persist knows the column by; empty: its title.
  std::string key{};

  friend bool operator==(const TableColumn&, const TableColumn&) = default;
};

/// Which column a table shows as the one its rows are sorted by, and which way.
struct TableSort {
  int column{-1};  // -1: none
  bool descending{false};

  friend bool operator==(const TableSort&, const TableSort&) = default;
};

/// A cell of a table: by its item's key (itemKey()) and its column's number.
struct TableCell {
  std::uint64_t key{0};
  int column{0};

  friend bool operator==(const TableCell&, const TableCell&) = default;
};

/// A table: one row per item of a State<std::vector<T>> with a cell per column, under a header
/// that stays while the rows scroll and follows them sideways. Bind its items with
/// bindTable(). Rows exist only for what is in view, all of one height unless `fitRows` or
/// rowHeights() says otherwise, and are selected in as in a ListView, which says more about both; the
/// events are the list's too
/// (ListSelectionChanged, ListActivated, on the table), and so are ListRow and RowSelected on
/// its rows, listRow() and scrollToItem().
///
/// The table scrolls in itself, so it needs a height from its LayoutItem, fixed or grow (without
/// a LayoutItem it is as wide as its container and 200 pixels high); one that fits its content
/// has a row for every item. It clips to its rounded corners, and has no box of its own: give it
/// one (surface()).
///
/// The header is one Tab stop in which Left, Right, Home and End move; a click, Enter or Space
/// on a sortable column asks for sorting. The user sets a column's width by dragging the divider
/// after it or with Shift+Left and Shift+Right in the header, and gives it back its own by a
/// double click on the divider. Growing columns before it keep the width they have then, so the
/// divider stays under the pointer.
///
/// With `reorderable` the user moves a column by dragging its header, or with Alt+Left and
/// Alt+Right in the header (Escape ends a drag without a move). That changes `order` only: a
/// column's number, in `sort`, `widths`, the events, tableHeader(), tableCell() and the functions
/// of bindTable(), is always its place in `columns`. With `frozenColumns` the first columns shown,
/// whichever they are then, stay in view while the others scroll sideways.
///
/// With `cellCursor` the keyboard goes from cell to cell and the focus is on a cell, not on a row:
/// Left and Right go to the cells beside it as they are shown, Home and End to the ends of the row,
/// Ctrl+Home and Ctrl+End to those of the table; the other keys move and select as in a list, in the
/// same column. The rows are still one Tab stop: Tab passes over the controls in the cells. Enter or
/// F2 goes from a cell to the control in it, Escape back; arrows the control does not use go on
/// from its cell. In columns bound with editable() the user edits the cells' texts, with or without
/// a cursor.
struct TableView {
  std::vector<TableColumn> columns{};
  ItemSelection selection{};  // by itemKey(); a new current item set from code is scrolled into view
  TableSort sort{};           // shown in the header; sorting the items is the application's
  /// The rows' height in pixels; 0: as high as the first rows turn out.
  float rowHeight{0.0F};
  /// Each row is as high as its highest cell, as with ListView::fitRows. Texts wrap in their columns
  /// (not in one with a width by `fit`), and the cells' contents stand at the top.
  bool fitRows{false};
  float textSize{0.0F};  // of the titles and the text cells; 0: the theme's text size
  /// The widths the user gave columns, by column; 0 or missing: the column's own rule. Kept by
  /// Persist.
  std::vector<float> widths{};
  /// Gives columns their widths, by number, for a table `room` pixels wide; 0: the column's own
  /// rule. What the user set and `minWidth` go before. Asked whenever the table is updated: keep it
  /// short.
  std::function<float(int column, float room)> columnWidth{};
  /// The order the columns are shown in, by their numbers; empty: as in `columns`. Columns it does
  /// not have come last, and what is no column or repeated does not count, so it may be older than
  /// `columns`. Kept by Persist.
  std::vector<int> order{};
  bool reorderable{false};  // the user may move columns
  /// How many of the first columns shown stay at the left while the others scroll sideways. Fewer
  /// do in a table so narrow that hardly anything would be left for the others.
  int frozenColumns{0};
  /// The keyboard goes from cell to cell. Works without a selection too.
  bool cellCursor{false};
  /// The column the cursor is in, by its number; its row is `selection.current`. What is no column
  /// counts as the first one shown. See tableCursor() and goToTableCell().
  int cursorColumn{-1};
};

/// Emitted on a TableView when the user asks to sort by a column (its header clicked or
/// activated): by `sort.column`, descending when the table shows it ascending already. Sort the
/// items and set TableView::sort to `sort`; nothing changes by itself.
struct TableSortRequested {
  TableSort sort{};
};
/// Emitted on a TableView when the user set the width of a column; TableView::widths has it.
/// `width` 0: it has its own rule again.
struct TableColumnResized {
  int column{0};
  float width{0.0F};
};
/// Emitted on a TableView when the user moved a column; TableView::order has it. `from` and `to`
/// count the columns as they are shown.
struct TableColumnMoved {
  int column{0};
  int from{0};
  int to{0};
};
/// Emitted on a TableView with a `cellCursor` when the user went to another cell, by a key, a press
/// or a screen reader; tableCursor() has it. `index`: the item's place in the list.
struct TableCursorMoved {
  std::uint64_t key{0};
  std::size_t index{0};
  int column{0};
};

/// Emitted on a TableView when the user edited a cell (editable()) and its function took the text:
/// the item has it already. `index`: the item's place in the list. Sort or save now, if you like.
struct TableCellEdited {
  std::uint64_t key{0};
  std::size_t index{0};
  int column{0};
};

/// The header of a column (for a Tooltip, say); invalid before the table's first update.
[[nodiscard]] flecs::entity tableHeader(flecs::entity table, int column);
/// The cell of the (first) item with `key`; invalid while it has no row.
[[nodiscard]] flecs::entity tableCell(flecs::entity table, std::uint64_t key, int column);
/// Where the cursor is; nullopt without a `cellCursor`, and until the user or goToTableCell() was in
/// a row.
[[nodiscard]] std::optional<TableCell> tableCursor(flecs::entity table);
/// Puts the cursor on a cell, whether its item has a row now or not, scrolls it into view and gives
/// it the focus. What is selected stays, and no event comes. Nothing happens without a `cellCursor`.
/// (Setting `selection.current` and `cursorColumn` moves the cursor and leaves the focus where it is.)
void goToTableCell(flecs::entity table, std::uint64_t key, int column);
/// Starts editing a cell as F2 does (a new item's name, say), whether its item has a row now or not;
/// it is scrolled into view. Nothing happens in a column that is not editable().
void editTableCell(flecs::entity table, std::uint64_t key, int column);

/// What editable() makes.
template <typename Get, typename Set>
struct EditableCell {
  Get get;
  Set set;
};

/// For bindTable(): a cell that shows a text the user can edit.
///
///     editable([](const File& f) { return std::to_string(f.size); },
///              [](File& f, const std::string& typed) { return parseSize(typed, f.size); })
///
/// `get(item)` gives the text, as a text cell's function does. `set(item, typed)` puts what the user
/// typed into the item, which goes into the list. It may refuse: a `bool` false, or a std::string that
/// says why (empty: taken). Then the item stays as it was, whatever `set` did to it, and the cell stays
/// open and shows the reason. `set` is not called when the user changed nothing.
///
/// F2, a double click, or Enter with the cell cursor on it opens a cell; with the cursor, typing does
/// too and replaces the text. Enter takes the text and goes a row down (Shift+Enter up), Tab and
/// Shift+Tab take it and open the next or previous editable cell, in the next row after the last
/// column; leaving the field takes it too, Escape does not. TableCellEdited says so.
template <typename Get, typename Set>
[[nodiscard]] EditableCell<Get, Set> editable(Get get, Set set) {
  return {std::move(get), std::move(set)};
}
/// The same for a member that is a text and may be any.
template <typename T>
[[nodiscard]] auto editable(std::string T::* member) {
  return editable(member, [member](T& item, const std::string& typed) { item.*member = typed; });
}

namespace detail {

/// The text of an editable cell in a row.
class CellValue {
 public:
  CellValue() = default;
  CellValue(const CellValue&) = delete;
  CellValue& operator=(const CellValue&) = delete;
  virtual ~CellValue() = default;
  [[nodiscard]] virtual std::string text() const = 0;
  /// Puts `typed` into the row's item. Empty, or why not.
  virtual std::string take(const std::string& typed) = 0;
};

/// What the user reads when a function only says no.
inline constexpr const char* kNotAccepted = "This value is not accepted.";

template <typename T, typename Get, typename Set>
class ItemCellValue final : public CellValue {
 public:
  ItemCellValue(EditableCell<Get, Set> cell, State<T> item) : cell_(std::move(cell)), item_(std::move(item)) {}

  [[nodiscard]] std::string text() const override { return std::string{std::invoke(cell_.get, item_.peek())}; }

  std::string take(const std::string& typed) override {
    T changed = item_.peek();  // a refused one leaves no trace
    using Answer = std::invoke_result_t<const Set&, T&, const std::string&>;
    if constexpr (std::is_void_v<Answer>) {
      std::invoke(std::as_const(cell_.set), changed, typed);
    } else if constexpr (std::same_as<Answer, bool>) {
      if (!std::invoke(std::as_const(cell_.set), changed, typed)) {
        return kNotAccepted;
      }
    } else {
      if (std::string reason{std::invoke(std::as_const(cell_.set), changed, typed)}; !reason.empty()) {
        return reason;
      }
    }
    item_.set(std::move(changed));
    return {};
  }

 private:
  EditableCell<Get, Set> cell_;
  State<T> item_;
};

/// Which columns of a table are edited; forgets what was edited before.
void setEditableColumns(flecs::entity table, std::vector<bool> columns);
void makeCellEditable(flecs::entity cell, std::shared_ptr<CellValue> value);

/// An empty row of a table, and a cell in it for `column`.
flecs::entity makeTableRow(flecs::entity rows);
flecs::entity makeTableCell(flecs::entity row, int column);
/// The text in a cell that shows one.
flecs::entity makeTableText(flecs::entity cell);

/// A cell function that gives the cell's text.
template <typename Cell, typename T>
concept TableText = std::invocable<const Cell&, const T&> &&
                    std::convertible_to<std::invoke_result_t<const Cell&, const T&>, std::string>;
/// One made with editable().
template <typename Cell, typename T>
struct IsEditableCell : std::false_type {};
template <typename Get, typename Set, typename T>
  requires TableText<Get, T> && std::invocable<const Set&, T&, const std::string&> &&
           (std::is_void_v<std::invoke_result_t<const Set&, T&, const std::string&>> ||
            std::same_as<std::invoke_result_t<const Set&, T&, const std::string&>, bool> ||
            std::constructible_from<std::string, std::invoke_result_t<const Set&, T&, const std::string&>>)
struct IsEditableCell<EditableCell<Get, Set>, T> : std::true_type {};
template <typename Cell, typename T>
concept TableCellMaker = IsEditableCell<Cell, T>::value || TableText<Cell, T> || std::invocable<const Cell&, flecs::entity, State<T>> ||
                         std::invocable<const Cell&, flecs::entity, State<T>, State<std::size_t>>;

template <typename T, typename Cell>
void fillTableCell(flecs::entity cell, const Cell& fill, const State<T>& item, const State<std::size_t>& index) {
  if constexpr (IsEditableCell<Cell, T>::value) {
    bindText(makeTableText(cell), [get = fill.get, item] { return std::string{std::invoke(get, item.get())}; });
    makeCellEditable(cell, std::make_shared<ItemCellValue<T, decltype(fill.get), decltype(fill.set)>>(fill, item));
  } else if constexpr (TableText<Cell, T>) {
    bindText(makeTableText(cell), [fill, item] { return std::string{std::invoke(fill, item.get())}; });
  } else if constexpr (std::invocable<const Cell&, flecs::entity, State<T>, State<std::size_t>>) {
    std::invoke(fill, cell, item, index);
  } else {
    std::invoke(fill, cell, item);
  }
}

/// What bindTable() does. `HeightFn`: nullptr_t when the program gives no heights.
template <typename T, typename KeyFn, typename HeightFn, typename... Cells>
void showTableItems(flecs::entity table, State<std::vector<T>> items, KeyFn key, HeightFn height, Cells... cells) {
  auto makeRow = [... cells = std::move(cells)](flecs::entity rows, const State<T>& item, const State<std::size_t>& index) {
    const flecs::entity row = makeTableRow(rows);
    int column = 0;
    (fillTableCell(makeTableCell(row, column++), cells, item, index), ...);
    return row;
  };
  if (!table.has<TableView>()) {
    table.add<TableView>();
  }
  setEditableColumns(table, {IsEditableCell<Cells, T>::value...});
  showItems(table, std::make_shared<StateListItems<T, KeyFn, decltype(makeRow), std::nullptr_t, HeightFn>>(
                       table, std::move(items), std::move(key), std::move(makeRow), nullptr, std::move(height)));
}

}  // namespace detail

/// Shows `items` in a table (a TableView is added if missing), one function per column in the
/// order of TableView::columns for what is in its cells:
///
///     bindTable(table, files, &File::id,
///               [](const File& f) { return f.name; },                 // a text
///               [](const File& f) { return std::to_string(f.size); },
///               [](flecs::entity cell, const State<File>& file) {     // anything
///                 const flecs::entity box = spawn(cell, Checkbox{});
///                 ...
///               });
///
/// A function of the item gives a text, which follows the item; editable() makes one the user can
/// edit. A function (cell, item) or
/// (cell, item, index) fills the cell, a row that clips what does not fit; its State is the row's
/// own, as in bindList(), and what it writes to it goes into `items`. Columns without a function
/// have empty cells. `key(item)` is anything itemKey() takes. Rows are made while widgets are
/// updated, so with a UiSystem or updateWidgets() only. Binding again replaces what the table
/// showed. rowHeights() after the key gives each row its height.
template <typename T, typename KeyFn, typename... Cells>
  requires std::invocable<KeyFn, const T&> && (sizeof...(Cells) > 0) && (detail::TableCellMaker<Cells, T> && ...)
void bindTable(flecs::entity table, State<std::vector<T>> items, KeyFn key, Cells... cells) {
  detail::showTableItems(table, std::move(items), std::move(key), nullptr, std::move(cells)...);
}
/// The same with a height for each row; see rowHeights().
template <typename T, typename KeyFn, typename HeightFn, typename... Cells>
  requires std::invocable<KeyFn, const T&> && std::is_invocable_r_v<float, const HeightFn&, const T&> && (sizeof...(Cells) > 0) &&
           (detail::TableCellMaker<Cells, T> && ...)
void bindTable(flecs::entity table, State<std::vector<T>> items, KeyFn key, detail::RowHeights<HeightFn> heights, Cells... cells) {
  detail::showTableItems(table, std::move(items), std::move(key), std::move(heights.fn), std::move(cells)...);
}

}  // namespace plum
