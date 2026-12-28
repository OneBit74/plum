// SPDX-License-Identifier: MPL-2.0
// TableView: a header over the rows list_rows.cpp makes, and the columns both follow.
#include "plum/ecs/table_view.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "../double_click.hpp"
#include "../layout_store.hpp"
#include "access_kinds.hpp"
#include "entity_tree_walk.hpp"
#include "list_rows.hpp"
#include "persist_kinds.hpp"
#include "table_cells.hpp"
#include "table_columns.hpp"
#include "table_editing.hpp"
#include "virtual_rows.hpp"
#include "widget_parts.hpp"

#include "plum/ecs/animation.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"

namespace plum {

using namespace detail;  // the shared helpers and per-type steps (widget_parts.hpp)

namespace {

constexpr float kKeyStep = 16.0F;      // pixels Shift+Left and Shift+Right change a width by
constexpr float kClickWobble = 3.0F;   // pixels the pointer may move in a click
constexpr float kDefaultHeight = 200.0F;
constexpr float kGrabBefore = 5.0F;  // a divider's grab area before and after the column's edge
constexpr float kGrabAfter = 4.0F;
constexpr float kArrowSize = 0.55F;  // of the text size
constexpr float kFrozenEdge = 2.0F;  // the line after the frozen columns
constexpr float kDropLine = 2.0F;  // where a dragged column would go
constexpr float kDropZ = 2001.0F;  // above the dragged header (kDraggedZBoost)
constexpr float kHeaderGap = 5.0F;  // between a title and the arrow
constexpr glm::vec4 kHeaderPadding{8.0F, 5.0F, 8.0F, 5.0F};
constexpr glm::vec4 kCellPadding{8.0F, 3.0F, 8.0F, 3.0F};

// Tags on the table's two parts: the header and what the rows are in.
struct TableHeaderPart {};
struct TableRowsPart {};
// In the latter, before the rows: as wide as all columns, so that a table without rows scrolls
// sideways as far as its header.
struct TableStrut {};
// The header of a column.
struct TableHeaderCell {
  int column{0};
  flecs::entity title{};
  flecs::entity arrow{};
  flecs::entity divider{};
  bool movable{false};  // its drags are observed (once: observers stay)
};
// The header the user drags to move its column.
struct ColumnDrag {
  flecs::entity cell{};
  int column{0};
  glm::vec2 pointer{0.0F};  // window pixels
  bool cancelled{false};    // Escape: nothing more until the release
};
// The divider after a column: where its drag started (the column's width and the pointer's x in
// the table's own coordinates).
struct TableDivider {
  float width{0.0F};
  float pointer{0.0F};
  bool held{false};
  bool moved{false};       // the pointer went further than a click's wobble
  double lastClick{-1.0};  // widget time of the last click, -1: none
};
// A divider's line.
struct TableDividerLine {};

// What a table knows between updates. Behind a pointer: making rows moves components.
struct TableData {
  // What the header and the cells were last made from.
  std::vector<TableColumn> columns;
  std::vector<float> byUser;
  std::vector<int> order;
  TableSort sort;
  bool reorderable{false};
  bool fitRows{false};
  int freeze{0};  // TableView::frozenColumns
  float textSize{0.0F};
  glm::vec4 arrowColor{0.0F};
  float room{-1.0F};
  std::vector<int> shown;     // the columns by place
  std::vector<int> places;    // the places by column
  std::vector<float> widths;  // of the columns now
  std::vector<float> fitted;  // of the widest content seen, for columns that fit it
  std::vector<float> own;     // those and TableView::columnWidth's, as tableColumnWidths() takes them
  bool refit{true};           // `fitted` holds no more: anew after the next layout
  const ListItems* items{nullptr};  // whose cells were seen
  bool givenHeights{false};         // by rowHeights()
  std::vector<bool> wraps;          // where rows fit their content: the columns that decide how high
  std::vector<flecs::entity> headers;
  std::optional<ColumnDrag> drag;
  flecs::entity dropLine{};  // while a drag would move the column
  FrozenColumns frozen;       // those that stay now
  bool pinned{false};         // something in the table was told so
  flecs::entity frozenEdge{};
  float sideways{0.0F};  // how far header and rows are both scrolled
  int stop{0};           // the column whose header Tab goes to
  bool cellCursor{false};
  int cursorColumn{0};  // what the cells were last told
};
struct TableState {
  std::shared_ptr<TableData> data;
  flecs::entity header{};
  flecs::entity rows{};
  flecs::entity strut{};
};

float textSizeOf(flecs::entity table) {
  const TableView* view = alive(table) ? table.try_get<TableView>() : nullptr;
  return view != nullptr && view->textSize > 0.0F ? view->textSize : themeOf(table.world()).textSize;
}

bool sideArrow(const KeyInput& input) { return input.event.key == Key::Left || input.event.key == Key::Right; }

// --- Widths the user sets ---

// Gives `column` the width `wanted` (0: its own rule again). Growing columns shown before it keep
// the width they have, or the divider would not stay where the user drags it.
void resizeColumn(flecs::entity table, const TableData& data, std::size_t column, float wanted) {
  TableView* view = table.try_get_mut<TableView>();
  if (view == nullptr || column >= view->columns.size() || column >= data.widths.size()) {
    return;
  }
  skipLayoutTransitions(table.world());  // the divider stays under the pointer, and cells under their title
  std::vector<float> widths = view->widths;
  widths.resize(view->columns.size(), 0.0F);
  if (wanted > 0.0F) {
    for (const int before : shownColumns(view->columns.size(), view->order)) {
      const auto c = static_cast<std::size_t>(before);
      if (c == column) {
        break;
      }
      if (view->columns[c].width.kind == SizeRule::Kind::Grow && userColumnWidth(widths, c) <= 0.0F) {
        widths[c] = data.widths[c];
      }
    }
    widths[column] = std::max(std::round(wanted), view->columns[column].minWidth);
  } else {
    widths[column] = 0.0F;
  }
  if (widths[column] == userColumnWidth(view->widths, column)) {
    return;
  }
  const float width = widths[column];
  view->widths = std::move(widths);
  table.modified<TableView>();
  table.emit<TableColumnResized>({.column = static_cast<int>(column), .width = width});
}

void onDividerHeld(flecs::entity divider, const PointerHeld& held) {
  const flecs::entity table = tableOf(divider);
  const flecs::entity cell = divider.parent();
  if (!alive(table) || !cell.has<TableHeaderCell>()) {
    return;
  }
  const std::shared_ptr<TableData> data = table.get<TableState>().data;
  const auto column = static_cast<std::size_t>(cell.get<TableHeaderCell>().column);
  const std::optional<glm::vec2> pointer = toLocal(table, held.position);
  if (!pointer || column >= data->widths.size()) {
    return;
  }
  TableDivider drag = divider.get<TableDivider>();
  if (!drag.held) {  // the press: where it started
    drag = {.width = data->widths[column], .pointer = pointer->x, .held = true, .lastClick = drag.lastClick};
  }
  const float travel = pointer->x - drag.pointer;
  drag.moved = drag.moved || std::abs(travel) > kClickWobble;
  bool twice = false;
  if (held.released) {
    drag.held = false;
    const double now = widgetSeconds(table.world());
    twice = !drag.moved && drag.lastClick >= 0.0 && now - drag.lastClick < kDoubleClickSeconds;
    drag.lastClick = drag.moved || twice ? -1.0 : now;
  }
  divider.ensure<TableDivider>() = drag;
  if (drag.moved) {
    resizeColumn(table, *data, column, std::max(drag.width + travel, 1.0F));
  } else if (twice) {
    data->refit = true;  // by what is in view now
    table.world().get_world().ensure<WidgetsChanged>().pending = true;
    resizeColumn(table, *data, column, 0.0F);
  }
}

// --- The order the user sets ---

// Shows `column` at another place, for the user: the application is told.
void moveColumn(flecs::entity table, int column, int to) {
  TableView* view = table.try_get_mut<TableView>();
  if (view == nullptr || column < 0 || std::cmp_greater_equal(column, view->columns.size())) {
    return;
  }
  std::vector<int> shown = shownColumns(view->columns.size(), view->order);
  const int from = columnPlaces(shown)[static_cast<std::size_t>(column)];
  to = std::clamp(to, 0, static_cast<int>(shown.size()) - 1);
  if (from == to) {
    return;
  }
  shown.erase(shown.begin() + from);
  shown.insert(shown.begin() + to, column);
  view->order = std::move(shown);
  table.modified<TableView>();
  table.emit<TableColumnMoved>({.column = column, .from = from, .to = to});
}

// Where a column shown at `place` begins, in the header's coordinates.
float columnLeft(const TableData& data, int place) {
  float left = place < data.frozen.count ? 0.0F : -data.sideways;
  for (int p = 0; p < place; ++p) {
    left += data.widths[static_cast<std::size_t>(data.shown[static_cast<std::size_t>(p)])];
  }
  return left;
}

// The place the dragged column goes to when it is let go with the pointer at `x` in the header's
// coordinates: after the others whose middle is before it. Those that slid under the frozen ones
// do not count while it is over these.
int placeAt(const TableData& data, int column, float x) {
  int to = 0;
  const auto count = static_cast<int>(x < data.frozen.width ? static_cast<std::size_t>(data.frozen.count) : data.shown.size());
  for (int place = 0; place < count; ++place) {
    const int other = data.shown[static_cast<std::size_t>(place)];
    if (other != column && columnLeft(data, place) + (data.widths[static_cast<std::size_t>(other)] * 0.5F) < x) {
      ++to;
    }
  }
  return to;
}

// Where the dragged column would go now; nullopt: nowhere (else).
std::optional<int> dropPlace(flecs::entity header, const TableData& data) {
  if (!data.drag || data.drag->cancelled || !data.reorderable || !std::cmp_less(data.drag->column, data.shown.size()) ||
      data.widths.size() != data.shown.size()) {
    return std::nullopt;
  }
  const std::optional<glm::vec2> pointer = toLocal(header, data.drag->pointer);
  const int to = pointer ? placeAt(data, data.drag->column, pointer->x) : 0;
  return pointer && to != data.places[static_cast<std::size_t>(data.drag->column)] ? std::optional{to} : std::nullopt;
}

std::shared_ptr<TableData> dataOfCell(flecs::entity cell) {
  const flecs::entity table = tableOf(cell);
  return alive(table) && table.has<TableState>() ? table.get<TableState>().data : nullptr;
}

// The line that shows where the column goes is the update's to place.
void followDrag(flecs::entity cell, glm::vec2 pointer) {
  if (const std::shared_ptr<TableData> data = dataOfCell(cell)) {
    if (!data->drag) {
      data->drag = ColumnDrag{.cell = cell, .column = cell.get<TableHeaderCell>().column};
    }
    data->drag->pointer = pointer;
    cell.world().get_world().ensure<WidgetsChanged>().pending = true;
  }
}

void endDrag(flecs::entity cell, const DragEnd& end) {
  const std::shared_ptr<TableData> data = dataOfCell(cell);
  if (data == nullptr || !data->drag) {
    return;
  }
  data->drag->pointer = end.pointer;
  const std::optional<int> to = dropPlace(cell.parent(), *data);
  data->drag.reset();
  cell.world().get_world().ensure<WidgetsChanged>().pending = true;
  if (Draggable* draggable = cell.try_get_mut<Draggable>()) {
    draggable->horizontal = true;
  }
  if (to) {
    moveColumn(tableOf(cell), cell.get<TableHeaderCell>().column, *to);
    if (data->frozen.count > 0) {
      scrollIntoView(cell);  // dropped beside the frozen ones it may be under them
    }
  }
}

// Escape: the header goes back, though the button is still down. False without a drag.
bool cancelDrag(TableData& data) {
  if (!data.drag || data.drag->cancelled || !alive(data.drag->cell)) {
    return false;
  }
  data.drag->cancelled = true;
  if (Draggable* draggable = data.drag->cell.try_get_mut<Draggable>()) {
    draggable->horizontal = false;
  }
  return true;
}

// Lets the user drag a header, or no more.
void setMovable(flecs::entity cell, bool movable) {
  if (movable == cell.has<Draggable>()) {
    return;
  }
  if (!movable) {
    cell.remove<Draggable>();
    return;
  }
  cell.set<Draggable>({.vertical = false});
  if (!cell.get<TableHeaderCell>().movable) {
    cell.ensure<TableHeaderCell>().movable = true;
    cell.observe<DragStart>([](flecs::entity self, DragStart& start) { followDrag(self, start.pointer); });
    cell.observe<DragMove>([](flecs::entity self, DragMove& move) { followDrag(self, move.pointer); });
    cell.observe<DragEnd>([](flecs::entity self, DragEnd& end) { endDrag(self, end); });
  }
}

// --- The header's clicks and keys ---

bool headerDoesSomething(const TableColumn& column, bool reorderable) {
  return column.sortable || column.resizable || reorderable;
}

void askForSorting(flecs::entity cell) {
  const flecs::entity table = tableOf(cell);
  const TableView* view = alive(table) ? table.try_get<TableView>() : nullptr;
  const int column = cell.get<TableHeaderCell>().column;
  if (view == nullptr) {
    return;
  }
  if (const TableColumn* asked = itemAt(view->columns, column); asked != nullptr && asked->sortable) {
    table.emit<TableSortRequested>({.sort = {.column = column, .descending = view->sort.column == column && !view->sort.descending}});
  }
}

// The column Left, Right, Home or End goes to from the one at place `at`: the next one shown whose
// header does something.
std::optional<int> columnAfterKey(const TableView& view, std::span<const int> shown, int at, Key key) {
  const int count = static_cast<int>(shown.size());
  const bool forward = key == Key::Right || key == Key::Home;
  if (key != Key::Left && key != Key::Right && key != Key::Home && key != Key::End) {
    return std::nullopt;
  }
  int next = key == Key::Home ? 0 : key == Key::End ? count - 1
                                                    : at + (forward ? 1 : -1);
  const auto column = [&](int place) { return static_cast<std::size_t>(shown[static_cast<std::size_t>(place)]); };
  while (next >= 0 && next < count && !headerDoesSomething(view.columns[column(next)], view.reorderable)) {
    next += forward ? 1 : -1;
  }
  return shown[static_cast<std::size_t>(next >= 0 && next < count ? next : at)];
}

void onHeaderKey(flecs::entity header, KeyInput& input) {
  const KeyModifiers& modifiers = input.event.modifiers;
  const flecs::entity table = header.parent();
  const flecs::entity cell = childWithFocus(header);
  if (input.event.action == KeyAction::Release || modifiers.control || (modifiers.alt && modifiers.shift) || modifiers.super ||
      !cell.is_valid() || !cell.has<TableHeaderCell>() || !table.has<TableView>()) {
    return;
  }
  const std::shared_ptr<TableData> data = table.get<TableState>().data;
  const TableView& view = table.get<TableView>();
  const int column = cell.get<TableHeaderCell>().column;
  const TableColumn* shown = itemAt(view.columns, column);
  if (shown == nullptr || static_cast<std::size_t>(column) >= data->widths.size()) {
    return;
  }
  if (input.event.key == Key::Escape && cancelDrag(*data)) {
    input.handled = true;
    cell.world().get_world().ensure<WidgetsChanged>().pending = true;
    return;
  }
  const std::vector<int> order = shownColumns(view.columns.size(), view.order);
  const int place = columnPlaces(order)[static_cast<std::size_t>(column)];
  if (modifiers.alt) {
    if (sideArrow(input) && view.reorderable) {
      input.handled = true;
      moveColumn(table, column, place + (input.event.key == Key::Left ? -1 : 1));
      scrollIntoView(cell);
    }
    return;
  }
  if (modifiers.shift) {
    if (sideArrow(input) && shown->resizable) {
      input.handled = true;
      const auto c = static_cast<std::size_t>(column);
      // (Several keys in one frame: from what the one before set.)
      const float set = userColumnWidth(view.widths, c);
      const float now = set > 0.0F ? set : data->widths[c];
      resizeColumn(table, *data, c, std::max(now + (input.event.key == Key::Left ? -kKeyStep : kKeyStep), 1.0F));
    }
    return;
  }
  if (const std::optional<int> to = columnAfterKey(view, order, place, input.event.key)) {
    input.handled = true;
    if (static_cast<std::size_t>(*to) < data->headers.size()) {
      data->stop = *to;
      requestFocus(table.world(), data->headers[static_cast<std::size_t>(*to)]);
    }
  }
}

// --- Parts ---

void makeParts(flecs::entity table) {
  if (table.has<TableState>()) {  // someone deleted a part: all anew
    const flecs::entity header = table.get<TableState>().header;
    const flecs::entity rows = table.get<TableState>().rows;
    for (const flecs::entity part : {header, rows}) {
      if (alive(part)) {
        part.destruct();
      }
    }
    const std::shared_ptr<TableData> before = table.get<TableState>().data;
    for (const flecs::entity line : {before->dropLine, before->frozenEdge}) {
      if (alive(line)) {
        line.destruct();
      }
    }
  }
  TableState state{.data = std::make_shared<TableData>()};
  const LayoutContainer row{.direction = LayoutDirection::Row, .align = LayoutAlign::Stretch};
  state.header = spawn(table, WidgetPart{}, TableHeaderPart{}, row, LayoutItem{.width = SizeRule::grow()},
                       PartLayout{.preferredWidth = 0.0F}, FollowsScroll{},
                       ScrollContainer{.vertical = false, .horizontal = true, .showScrollbars = false}, surface(ThemeColor::Raised));
  state.header.observe<KeyInput>([](flecs::entity self, KeyInput& input) { onHeaderKey(self, input); });
  state.rows = spawn(table, WidgetPart{}, TableRowsPart{},
                     LayoutContainer{.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch},
                     LayoutItem{SizeRule::grow(), SizeRule::grow()}, PartLayout{.preferredWidth = 0.0F}, ScrollContainer{.horizontal = true});
  state.strut = spawn(state.rows, WidgetPart{}, TableStrut{}, LayoutItem{SizeRule::fixed(0.0F), SizeRule::fixed(0.0F)});
  setUpListRows(table, state.rows);
  table.set<TableState>(state);
}

bool hasParts(flecs::entity table) {
  const TableState* state = table.try_get<TableState>();
  return state != nullptr && alive(state->header) && alive(state->rows) && alive(state->strut);
}

// Over what is in the table, by `z`.
DrawOrder orderAbove(flecs::entity table, float z) {
  const DrawOrder* order = table.try_get<DrawOrder>();
  return {.layer = order != nullptr ? order->layer : std::uint8_t{0}, .z = (order != nullptr ? order->z : 0.0F) + z};
}

flecs::entity makeHeaderCell(flecs::entity header, int column) {
  const DrawOrder above = orderAbove(header.parent(), 1.0F);
  const flecs::entity cell = spawn(
      header, WidgetPart{}, LayoutItem{},
      LayoutContainer{.direction = LayoutDirection::Row, .padding = kHeaderPadding, .gap = kHeaderGap, .align = LayoutAlign::Center},
      surface(ThemeColor::Raised));
  TableHeaderCell parts{.column = column};
  // A title that does not fit is cut off, not drawn over the arrow.
  const flecs::entity clip = spawn(cell, WidgetPart{}, LayoutContainer{}, LayoutItem{.minSize = {0.0F, -1.0F}}, ClipsChildren{});
  parts.title = makeLabel(clip, "").add<WidgetPart>();
  parts.arrow = spawn(cell, WidgetPart{}, LayoutItem{.shrink = 0.0F}, Hidden{});
  // Over the column's edge, so partly over the next one.
  parts.divider = spawn(cell, WidgetPart{}, floatingAt({0, 0}), TableDivider{}, PointerCursor{PointerShape::ResizeHorizontal},
                        BoxVisual{.color = glm::vec4{0.0F}, .pivot = {0, 0}}, above);
  spawn(parts.divider, WidgetPart{}, TableDividerLine{}, Transform2D{.position = {kGrabBefore - 1.0F, 0.0F}},
        BoxVisual{.size = {1.0F, 0.0F}, .pivot = {0, 0}}, Themed{.box = ThemeColor::Border, .interactive = true},
        StateFrom{parts.divider}, above);
  cell.set<TableHeaderCell>(parts);
  onClick(cell, askForSorting);
  onClick(parts.divider, [](flecs::entity) {});  // no click on the header below
  parts.divider.observe<PointerHeld>([](flecs::entity self, PointerHeld& held) { onDividerHeld(self, held); });
  return cell;
}

// The arrow of the column the rows are sorted by: up while they rise.
PathVisual arrowShape(float size, bool descending, glm::vec4 color) {
  const float base = descending ? size * 0.2F : size * 0.8F;
  PathVisual arrow{.fill = color};
  arrow.path.moveTo({0.0F, base}).lineTo({size * 0.5F, size - base}).lineTo({size, base}).close();
  return arrow;
}

// --- The steps of updateTableView() ---

template <typename C>
void setLayoutInput(flecs::entity e, const C& wanted) {
  if (const C* now = e.try_get<C>(); now == nullptr || !(*now == wanted)) {
    e.set<C>(wanted);
    markLayoutDirty(e);
  }
}

void justify(flecs::entity cell, LayoutJustify align) {
  if (cell.get<LayoutContainer>().justify != align) {
    cell.ensure<LayoutContainer>().justify = align;
    markLayoutDirty(cell);
  }
}

void setTextSize(flecs::entity text, float size) {
  if (alive(text) && text.get<TextVisual>().size != size) {
    text.ensure<TextVisual>().size = size;
    markLayoutDirty(text);
  }
}

void setWrap(flecs::entity text, bool wrap, LayoutJustify align) {
  if (alive(text) && (text.get<TextVisual>().wrap != wrap || (wrap && text.get<TextVisual>().align != textAlignOf(align)))) {
    TextVisual& visual = text.ensure<TextVisual>();
    visual.wrap = wrap;
    visual.align = textAlignOf(align);
    markLayoutDirty(text);
  }
}

// Code may delete a part: one that is not whole is made anew.
bool wholeHeaderCell(flecs::entity cell) {
  if (!alive(cell)) {
    return false;
  }
  const TableHeaderCell& parts = cell.get<TableHeaderCell>();
  return alive(parts.title) && alive(parts.arrow) && alive(parts.divider);
}

// Takes over what the application set. Whether it differs from what header and cells show.
bool followView(flecs::entity table, TableData& data) {
  const TableView& view = table.get<TableView>();
  const float textSize = textSizeOf(table);
  const glm::vec4 arrowColor = themeOf(table.world())[ThemeColor::TextDim];
  if (view.fitRows == data.fitRows && view.columns == data.columns && view.widths == data.byUser && view.order == data.order && view.sort == data.sort &&
      view.reorderable == data.reorderable && view.frozenColumns == data.freeze && textSize == data.textSize && arrowColor == data.arrowColor && data.headers.size() == view.columns.size() &&
      std::ranges::all_of(data.headers, wholeHeaderCell)) {
    return false;
  }
  data.refit = data.refit || view.columns != data.columns || textSize != data.textSize;
  data.columns = view.columns;
  data.byUser = view.widths;
  data.order = view.order;
  data.shown = shownColumns(view.columns.size(), view.order);
  data.places = columnPlaces(data.shown);
  data.sort = view.sort;
  data.fitRows = view.fitRows;
  data.reorderable = view.reorderable;
  data.freeze = view.frozenColumns;
  data.textSize = textSize;
  data.arrowColor = arrowColor;
  return true;
}

// The width inside the table, which its two parts have (from the last layout; 0: none yet).
float roomIn(flecs::entity table, flecs::entity rows) {
  if (const float laidOut = rows.get<ScrollState>().viewport.x; laidOut > 0.0F) {
    return laidOut;
  }
  const LayoutRect* rect = table.try_get<LayoutRect>();
  const glm::vec4 padding = table.get<LayoutContainer>().padding;
  return rect != nullptr ? std::max(rect->size.x - padding.x - padding.z, 0.0F) : 0.0F;
}

LayoutItem fixedWidth(float width) { return {.width = SizeRule::fixed(width), .minSize = {width, -1.0F}}; }

// The header's cells as the columns are.
void updateHeader(flecs::entity header, TableData& data) {
  const flecs::world world = header.world();
  if (!std::ranges::all_of(data.headers, wholeHeaderCell)) {
    for (const flecs::entity cell : data.headers) {  // all of them, for their order
      if (alive(cell)) {
        cell.destruct();
      }
    }
    data.headers.clear();
  }
  while (data.headers.size() > data.columns.size()) {
    data.headers.back().destruct();
    data.headers.pop_back();
  }
  while (data.headers.size() < data.columns.size()) {
    data.headers.push_back(makeHeaderCell(header, static_cast<int>(data.headers.size())));
  }
  const float arrowSize = std::round(data.textSize * kArrowSize);
  for (std::size_t c = 0; c < data.columns.size(); ++c) {
    const TableColumn& column = data.columns[c];
    const flecs::entity cell = data.headers[c];
    const TableHeaderCell parts = cell.get<TableHeaderCell>();
    setLabel(parts.title, column.title);
    setTextSize(parts.title, data.textSize);
    justify(cell, column.align);
    setMovable(cell, data.reorderable);
    setTag(cell, world.id<Interactive>(), headerDoesSomething(column, data.reorderable));
    setTag(cell, world.id<Focusable>(), headerDoesSomething(column, data.reorderable));
    if (const bool reacts = column.sortable || data.reorderable; cell.get<Themed>().interactive != reacts) {
      cell.ensure<Themed>().interactive = reacts;
    }
    setTag(parts.divider, world.id<Interactive>(), column.resizable);
    setTag(parts.divider, world.id<TracksPointer>(), column.resizable);
    const bool sorted = data.sort.column == static_cast<int>(c);
    setShown(parts.arrow, sorted);
    if (sorted) {
      parts.arrow.set<PathVisual>(arrowShape(arrowSize, data.sort.descending, data.arrowColor));
      setLayoutInput(parts.arrow, LayoutItem{.width = SizeRule::fixed(arrowSize), .height = SizeRule::fixed(arrowSize), .shrink = 0.0F});
    }
  }
}

// Puts the header's cells into the order the columns are shown in. Layout, Tab, screen readers and
// the drawing go by it.
void orderHeader(flecs::entity header, const TableData& data) {
  std::vector<flecs::entity> cells;
  for (const int column : data.shown) {
    cells.push_back(data.headers[static_cast<std::size_t>(column)]);
  }
  placeRows(header, cells, {});
}

void setPreferredWidth(flecs::entity part, float width) {
  if (part.get<PartLayout>().preferredWidth != width) {
    part.ensure<PartLayout>().preferredWidth = width;
    markLayoutDirty(part);
  }
}

// --- Columns as wide as their content ---

// Whether a column takes its width from its content: then nothing wraps in it.
bool fitsContent(const TableView& view, const TableData& data, std::size_t column) {
  return data.columns[column].width.kind == SizeRule::Kind::Fit && userColumnWidth(data.byUser, column) <= 0.0F &&
         (!view.columnWidth || view.columnWidth(static_cast<int>(column), data.room) <= 0.0F);
}

// What the columns are wide beyond their rules (tableColumnWidths()).
std::vector<float> ownWidths(const TableView& view, const TableData& data, float room) {
  std::vector<float> own = data.fitted;
  if (view.columnWidth) {
    own.resize(data.columns.size(), 0.0F);
    for (std::size_t c = 0; c < own.size(); ++c) {
      if (const float width = view.columnWidth(static_cast<int>(c), room); width > 0.0F && std::isfinite(width)) {
        own[c] = width;
      }
    }
  }
  return own;
}

// In whole pixels: growing columns share what is left in these.
float widthOfContent(flecs::entity e) { return std::ceil(naturalWidth(e).value_or(0.0F) - 0.01F); }

// Takes the widths of the cells and titles as the last layout measured them: a column gets wider,
// not narrower, unless all are taken anew. Whether one did.
bool measureColumns(flecs::entity table, const TableState& parts, TableData& data) {
  const ListSource* source = table.try_get<ListSource>();
  if (const ListItems* items = source != nullptr ? source->items.get() : nullptr; items != data.items) {
    data.items = items;
    data.refit = true;
  }
  std::vector<std::size_t> fitting;
  for (std::size_t c = 0; c < data.columns.size(); ++c) {
    if (data.columns[c].width.kind == SizeRule::Kind::Fit) {
      fitting.push_back(c);
    }
  }
  if (fitting.empty()) {
    const bool any = !data.fitted.empty();
    data.fitted.clear();
    data.refit = false;
    return any;
  }
  std::vector<float> widest(data.columns.size(), 0.0F);
  for (const std::size_t c : fitting) {
    widest[c] = widthOfContent(data.headers[c]);
    if (data.columns[c].sortable && data.sort.column != static_cast<int>(c)) {  // room for the arrow to come
      widest[c] += std::round(data.textSize * kArrowSize) + kHeaderGap;
    }
  }
  const std::optional<std::uint64_t> edited = editedItem(table);  // a text field is no content
  parts.rows.children([&](flecs::entity row) {
    if (!row.has<ListRow>() || row.get<ListRow>().key == edited) {
      return;
    }
    row.children([&](flecs::entity cell) {
      const TableCellPart* part = cell.try_get<TableCellPart>();
      if (part != nullptr && std::cmp_less(part->column, widest.size()) &&
          data.columns[static_cast<std::size_t>(part->column)].width.kind == SizeRule::Kind::Fit) {
        float& width = widest[static_cast<std::size_t>(part->column)];
        width = std::max(width, widthOfContent(cell));
      }
    });
  });
  if (!std::exchange(data.refit, false) && data.fitted.size() == widest.size()) {
    std::ranges::transform(widest, data.fitted, widest.begin(), [](float now, float before) { return std::max(now, before); });
  }
  if (widest == data.fitted) {
    return false;
  }
  data.fitted = std::move(widest);
  requestFrame(table.world());  // this one may have no more rounds of layout left
  return true;
}

// Which columns wrap their texts, where the rows are as high as their content. Whether that or the
// width of one changes with `widths`: then the rows get other heights.
bool followWraps(const TableView& view, TableData& data, const std::vector<float>& widths) {
  std::vector<bool> wraps(view.fitRows ? widths.size() : 0);
  bool other = wraps.size() != data.wraps.size() || widths.size() != data.widths.size();
  for (std::size_t c = 0; c < wraps.size(); ++c) {
    wraps[c] = !fitsContent(view, data, c);
    other = other || wraps[c] != data.wraps[c] || (wraps[c] && widths[c] != data.widths[c]);
  }
  data.wraps = std::move(wraps);
  return other;
}

// The widths onto the header; the cells get theirs with the rows.
void placeColumns(flecs::entity table, const TableState& parts, const TableData& data) {
  for (std::size_t c = 0; c < data.widths.size(); ++c) {
    setLayoutInput(data.headers[c], fixedWidth(data.widths[c]));
    data.headers[c].get<TableHeaderCell>().divider.ensure<Transform2D>().position.x = data.widths[c] - kGrabBefore;
  }
  LayoutItem strut = fixedWidth(std::accumulate(data.widths.begin(), data.widths.end(), 0.0F));
  strut.height = SizeRule::fixed(0.0F);
  setLayoutInput(parts.strut, strut);
  // What the table asks for must not follow the room it got, or a table beside something else
  // that grows would take more of it with each layout.
  const std::vector<float> least = tableColumnWidths(data.columns, data.byUser, 0.0F, ownWidths(table.get<TableView>(), data, 0.0F));
  const float preferred = std::accumulate(least.begin(), least.end(), 0.0F);
  setPreferredWidth(parts.header, preferred);
  setPreferredWidth(parts.rows, preferred);
}

// The place of a column's cell in its row; cells without a column (hidden) come last.
int placeInRow(const TableData& data, flecs::entity cell) {
  const int column = cell.get<TableCellPart>().column;
  return std::cmp_less(column, data.places.size()) ? data.places[static_cast<std::size_t>(column)] : column;
}

void fitCells(flecs::entity row, const TableData& data) {
  std::vector<flecs::entity> cells = childrenOf(row);
  std::erase_if(cells, [](flecs::entity child) { return !child.has<TableCellPart>(); });
  const auto place = [&data](flecs::entity cell) { return placeInRow(data, cell); };
  if (!std::ranges::is_sorted(cells, {}, place)) {
    std::ranges::sort(cells, {}, place);
    placeRows(row, cells, {});
  }
  for (const flecs::entity cell : cells) {
    const TableCellPart& part = cell.get<TableCellPart>();
    const flecs::entity text = part.text;
    const auto column = static_cast<std::size_t>(part.column);
    setShown(cell, column < data.columns.size());
    if (column < data.columns.size()) {
      LayoutItem size = fixedWidth(data.widths[column]);
      if (data.givenHeights) {
        size.minSize.y = 0.0F;  // as high as the row; what needs more is cut off
      }
      setLayoutInput(cell, size);
      justify(cell, data.columns[column].align);
    }
    setTextSize(text, data.textSize);
    if (column < data.columns.size()) {
      setWrap(text, column < data.wraps.size() && data.wraps[column], data.columns[column].align);
    }
  }
}

// --- Frozen columns ---
//
// Their cells are the first of the header and of each row, and layout keeps those in place
// (PartLayout::pinned). The others are cut off where the frozen ones end (PinnedArea) and not
// covered by them: so a row's tint and whatever is behind the table show through as elsewhere.

// The first `count` items of the header or a row stay; 0: none (any more).
void pinItems(flecs::entity row, int count, float sideways) {
  const PartLayout* now = row.try_get<PartLayout>();
  PartLayout wanted = now != nullptr ? *now : PartLayout{};
  wanted.pinned = count;
  wanted.scrolled = count > 0 ? sideways : 0.0F;
  if (now != nullptr ? *now == wanted : wanted == PartLayout{}) {
    return;
  }
  if (wanted == PartLayout{}) {
    row.remove<PartLayout>();
  } else {
    row.set<PartLayout>(wanted);
  }
  markLayoutDirty(row);
}

void setPinnedArea(flecs::entity part, const FrozenColumns& frozen) {
  if (frozen.count == 0) {
    part.remove<PinnedArea>();
  } else {
    part.set<PinnedArea>({frozen.width});
  }
}

// After a change of columns, widths or rows (`cells`: which of them slide), or of how far they are
// scrolled sideways.
void freezeColumns(flecs::entity table, const TableState& parts, TableData& data, bool cells) {
  const bool any = data.frozen.count > 0;
  if (!any && !data.pinned) {
    return;
  }
  data.pinned = any;
  const flecs::id_t slides = table.world().id<SlidesUnder>();
  if (cells) {
    setPinnedArea(parts.header, data.frozen);
    setPinnedArea(parts.rows, data.frozen);
    for (std::size_t c = 0; c < data.headers.size(); ++c) {
      setTag(data.headers[c], slides, any && data.places[c] >= data.frozen.count);
    }
  }
  pinItems(parts.header, data.frozen.count, data.sideways);
  for (const flecs::entity row : listRowsOf(table)) {
    if (cells) {
      for (const flecs::entity cell : childrenOf(row)) {
        if (cell.has<TableCellPart>()) {
          setTag(cell, slides, any && placeInRow(data, cell) >= data.frozen.count);
        }
      }
    }
    pinItems(row, data.frozen.count, data.sideways);
  }
}

// A line where the frozen columns end, while others are under them.
void showFrozenEdge(flecs::entity table, TableData& data) {
  const LayoutRect* rect = table.try_get<LayoutRect>();
  if (data.frozen.count == 0 || data.sideways <= 0.0F || rect == nullptr) {
    if (alive(data.frozenEdge)) {
      data.frozenEdge.destruct();
    }
    data.frozenEdge = {};
    return;
  }
  if (!alive(data.frozenEdge)) {
    data.frozenEdge = spawn(table, WidgetPart{}, floatingAt({0, 0}), BoxVisual{.pivot = {0, 0}}, Themed{.box = ThemeColor::Border},
                            orderAbove(table, 1.0F));
  }
  const glm::vec4 padding = table.get<LayoutContainer>().padding;
  data.frozenEdge.ensure<Transform2D>().position = {padding.x + data.frozen.width - kFrozenEdge, padding.y};
  data.frozenEdge.ensure<BoxVisual>().size = {kFrozenEdge, std::max(rect->size.y - padding.y - padding.w, 0.0F)};
}

// Tells the cells of the cell cursor, after a change of columns (`anew`) or of its column.
void updateCursor(flecs::entity table, TableData& data, bool anew) {
  const TableView& view = table.get<TableView>();
  if (!view.cellCursor && !data.cellCursor) {
    return;
  }
  const int column = cursorColumn(view);
  const bool turnedOn = std::exchange(data.cellCursor, view.cellCursor) != view.cellCursor;
  const bool moved = std::exchange(data.cursorColumn, column) != column;
  if (!anew && !turnedOn && !moved) {
    return;
  }
  const flecs::entity stop = listTabStop(table);
  dressCells(table, listRowsOf(table), stop);
  if (moved && !turnedOn && stop.is_valid()) {
    scrollIntoView(focusOfRow(table, stop));
  }
}

// The dividers are as high as the header, which layout decides.
void fitDividers(const TableData& data) {
  for (const flecs::entity cell : data.headers) {
    const LayoutRect* rect = cell.try_get<LayoutRect>();
    const flecs::entity divider = cell.get<TableHeaderCell>().divider;
    const glm::vec2 size{kGrabBefore + kGrabAfter, rect != nullptr ? rect->size.y : 0.0F};
    if (divider.get<BoxVisual>().size == size) {
      continue;
    }
    divider.ensure<BoxVisual>().size = size;
    divider.children([&](flecs::entity line) {
      if (line.has<TableDividerLine>()) {
        line.ensure<BoxVisual>().size.y = size.y;
      }
    });
  }
}

// Header and rows scroll sideways as one: whichever moved (the rows by the wheel, their
// scrollbar and the keys, the header when the focus goes to a title out of view) takes the
// other along. Whether they moved.
bool scrollTogether(const TableState& parts, TableData& data) {
  ScrollState& header = parts.header.ensure<ScrollState>();
  ScrollState& rows = parts.rows.ensure<ScrollState>();
  const bool byHeader = header.offset.x != data.sideways && rows.offset.x == data.sideways;
  ScrollState& to = byHeader ? rows : header;
  const float before = std::exchange(data.sideways, byHeader ? header.offset.x : rows.offset.x);
  if (to.offset.x != data.sideways) {
    to.offset.x = to.target.x = data.sideways;
    to.animating = to.animating && byHeader;  // the rows may be on their way up or down
    markLayoutDirty(byHeader ? parts.rows : parts.header);
  }
  return data.sideways != before;
}

// A line over the whole table where the dragged column would go.
void showDropLine(flecs::entity table, const TableState& parts, TableData& data) {
  if (data.drag && !alive(data.drag->cell)) {
    data.drag.reset();  // its column is gone
  }
  const std::optional<int> to = dropPlace(parts.header, data);
  const LayoutRect* rect = table.try_get<LayoutRect>();
  if (!to || rect == nullptr) {
    if (alive(data.dropLine)) {
      data.dropLine.destruct();
    }
    data.dropLine = {};
    return;
  }
  if (!alive(data.dropLine)) {
    data.dropLine = spawn(table, WidgetPart{}, floatingAt({0, 0}), BoxVisual{.pivot = {0, 0}}, Themed{.box = ThemeColor::Accent},
                          orderAbove(table, kDropZ));
  }
  // Before the column that is there now, or after it when the dragged one comes from before it.
  const bool after = *to > data.places[static_cast<std::size_t>(data.drag->column)];
  const float width = data.widths[static_cast<std::size_t>(data.shown[static_cast<std::size_t>(*to)])];
  const float edge = columnLeft(data, *to) + (after ? width : 0.0F) - (kDropLine * 0.5F);
  const float first = *to < data.frozen.count ? 0.0F : data.frozen.width;
  const glm::vec4 padding = table.get<LayoutContainer>().padding;
  data.dropLine.ensure<Transform2D>().position = {padding.x + std::clamp(edge, first, std::max(data.room - kDropLine, first)), padding.y};
  data.dropLine.ensure<BoxVisual>().size = {kDropLine, std::max(rect->size.y - padding.y - padding.w, 0.0F)};
}

// One Tab stop in the header: where the focus is or was last.
void placeHeaderStop(TableData& data) {
  const auto count = static_cast<int>(data.columns.size());
  for (int c = 0; c < count; ++c) {
    if (data.headers[static_cast<std::size_t>(c)].has<Focused>()) {
      data.stop = c;
    }
  }
  if (const TableColumn* column = itemAt(data.columns, data.stop); column == nullptr || !headerDoesSomething(*column, data.reorderable)) {
    const auto first = std::ranges::find_if(data.shown, [&](int c) {
      return headerDoesSomething(data.columns[static_cast<std::size_t>(c)], data.reorderable);
    });
    data.stop = first != data.shown.end() ? *first : count;
  }
  for (int c = 0; c < count; ++c) {
    const flecs::entity cell = data.headers[static_cast<std::size_t>(c)];
    setTag(cell, cell.world().id<OutOfTabOrder>(), c != data.stop);
  }
}

// --- What is kept between runs ---

const std::string& savedName(const TableColumn& column) { return column.key.empty() ? column.title : column.key; }

// The columns of the names saved in the order they are shown, without those that are gone. (Of
// columns with one name each is taken once.)
std::vector<int> savedOrder(const std::vector<TableColumn>& columns, const std::vector<std::string>& names) {
  std::vector<int> order;
  for (const std::string& name : names) {
    for (int c = 0; std::cmp_less(c, columns.size()); ++c) {
      if (savedName(columns[static_cast<std::size_t>(c)]) == name && !std::ranges::contains(order, c)) {
        order.push_back(c);
        break;
      }
    }
  }
  return order;
}

// `key/widths`: name, width, name, width... of the columns the user set. `key/order`: the names of
// all columns as they are shown, once the user moved one. `key/scroll`: the rows'.
void restoreTable(flecs::entity table, const Persist& persist, const SettingsStore& store) {
  if (const auto saved = store.get<std::vector<std::string>>(persistKey(persist, "widths"))) {
    TableView& view = table.ensure<TableView>();
    view.widths.assign(view.columns.size(), 0.0F);
    for (std::size_t i = 0; i + 1 < saved->size(); i += 2) {
      const auto at = std::ranges::find(view.columns, (*saved)[i], savedName);
      const std::optional<float> width = SettingCodec<float>::decode((*saved)[i + 1]);
      if (at != view.columns.end() && width && std::isfinite(*width) && *width > 0.0F) {
        view.widths[static_cast<std::size_t>(at - view.columns.begin())] = *width;
      }
    }
    table.modified<TableView>();
  }
  if (const auto saved = store.get<std::vector<std::string>>(persistKey(persist, "order"))) {
    TableView& view = table.ensure<TableView>();
    view.order = savedOrder(view.columns, *saved);
    table.modified<TableView>();
  }
  if (const auto offset = store.get<glm::vec2>(persistKey(persist, "scroll")); offset && *offset != glm::vec2{0.0F}) {
    if (!table.has<TableViewReady>()) {
      setUpTableView(table);
    }
    table.get<TableState>().rows.set<PendingScroll>({.offset = glm::max(*offset, glm::vec2{0.0F})});
  }
}

// Keeps the names, or forgets them when there are none. (A table that has no columns yet says
// nothing about them.)
void saveNames(const TableView& view, const std::string& key, const std::vector<std::string>& names, SettingsStore& store) {
  if (!names.empty()) {
    store.set(key, names);
  } else if (!view.columns.empty() && store.value(key)) {
    store.remove(key);
  }
}

void saveTable(flecs::entity table, const Persist& persist, SettingsStore& store) {
  const TableView& view = table.get<TableView>();
  std::vector<std::string> widths;
  for (std::size_t c = 0; c < view.columns.size(); ++c) {
    if (const float width = userColumnWidth(view.widths, c); width > 0.0F) {
      widths.push_back(savedName(view.columns[c]));
      widths.push_back(SettingCodec<float>::encode(width));
    }
  }
  saveNames(view, persistKey(persist, "widths"), widths, store);
  std::vector<std::string> order;
  if (!view.order.empty()) {
    for (const int column : shownColumns(view.columns.size(), view.order)) {
      order.push_back(savedName(view.columns[static_cast<std::size_t>(column)]));
    }
  }
  saveNames(view, persistKey(persist, "order"), order, store);
  if (hasParts(table)) {
    const flecs::entity rows = table.get<TableState>().rows;
    if (!rows.has<PendingScroll>()) {
      store.set(persistKey(persist, "scroll"), rows.get<ScrollState>().destination());
    }
  }
}

// --- Screen readers ---

bool selectableTable(flecs::entity table) {
  const TableView* view = widgetOf<TableView>(table);
  return view != nullptr && view->selection.mode != SelectionMode::None;
}

bool gridTable(flecs::entity table) { return selectableTable(table) || hasCellCursor(table); }

std::optional<AccessDescription> describeTable(flecs::entity table, AccessBuild& /*build*/) {
  const TableView& view = table.get<TableView>();
  AccessDescription d = accessGroup(table, gridTable(table) ? AccessRole::Grid : AccessRole::Table);
  d.node.multiselectable = view.selection.mode == SelectionMode::Multiple;
  d.node.rowCount = static_cast<int>(listItemCount(table)) + 1;  // the header's too
  d.node.columnCount = static_cast<int>(view.columns.size());
  return d;
}

// The header goes sideways with the rows, not by itself.
flecs::entity nothingOf(flecs::entity /*header*/) { return {}; }

std::optional<AccessDescription> describeHeader(flecs::entity header, AccessBuild& /*build*/) {
  AccessDescription d = accessGroup(header, AccessRole::Row);
  d.node.rowIndex = 1;
  return d;
}

// A column's number for screen readers: its place, from 1.
int columnIndexOf(flecs::entity table, int column) {
  const TableState* state = table.try_get<TableState>();
  const int* place = state != nullptr ? itemAt(state->data->places, column) : nullptr;
  return (place != nullptr ? *place : column) + 1;
}

// What a reader can ask a header for (AccessCustomAction::id).
constexpr int kMoveLeft = 1;
constexpr int kMoveRight = 2;
// ... and a cell.
constexpr int kEdit = 1;

std::optional<AccessDescription> describeHeaderCell(flecs::entity cell, AccessBuild& /*build*/) {
  const flecs::entity table = tableOf(cell);
  const TableView* view = widgetOf<TableView>(table);
  const int column = cell.get<TableHeaderCell>().column;
  const TableColumn* shown = view != nullptr ? itemAt(view->columns, column) : nullptr;
  if (shown == nullptr) {
    return std::nullopt;
  }
  AccessDescription d = accessLeaf(cell, AccessRole::ColumnHeader, shown->title);
  d.node.columnIndex = columnIndexOf(table, column);
  if (view->sort.column == column) {
    d.node.sort = view->sort.descending ? AccessSort::Descending : AccessSort::Ascending;
  }
  if (shown->sortable) {
    d.node.actions.push_back(AccessAction::Click);
  }
  if (view->reorderable) {
    if (*d.node.columnIndex > 1) {
      d.node.customActions.push_back({.id = kMoveLeft, .name = "Move left"});
    }
    if (std::cmp_less(*d.node.columnIndex, view->columns.size())) {
      d.node.customActions.push_back({.id = kMoveRight, .name = "Move right"});
    }
    d.node.keyShortcuts = "Alt+ArrowLeft Alt+ArrowRight";
  }
  return d;
}

bool actOnHeaderCell(flecs::entity cell, const AccessActionRequest& request) {
  const flecs::entity table = tableOf(cell);
  const TableView* view = widgetOf<TableView>(table);
  if (request.action != AccessAction::Custom || view == nullptr || !view->reorderable ||
      (request.custom != kMoveLeft && request.custom != kMoveRight)) {
    return false;
  }
  const int column = cell.get<TableHeaderCell>().column;
  const std::vector<int> places = columnPlaces(shownColumns(view->columns.size(), view->order));
  if (const int* place = itemAt(places, column)) {
    moveColumn(table, column, *place + (request.custom == kMoveLeft ? -1 : 1));
  }
  return true;
}

// The part with the rows is no node: they are the table's, and so is their scrolling.
flecs::entity rowsPartOf(flecs::entity table) {
  flecs::entity rows;
  table.children([&rows](flecs::entity child) {
    if (child.has<TableRowsPart>()) {
      rows = child;
    }
  });
  return rows;
}
std::optional<AccessDescription> describeRowsPart(flecs::entity /*rows*/, AccessBuild& /*build*/) { return std::nullopt; }

bool isTableRow(flecs::entity e) { return e.has<ListRow>() && e.parent().has<TableRowsPart>(); }

std::optional<AccessDescription> describeTableRow(flecs::entity row, AccessBuild& /*build*/) {
  AccessDescription d = accessGroup(row, AccessRole::Row);
  // Its cells' texts: what is read when the focus goes to it.
  row.children([&](flecs::entity cell) {
    if (cell.has<TableCellPart>()) {
      if (const std::string text = firstText(cell); !text.empty()) {
        d.node.name += (d.node.name.empty() ? "" : ", ") + text;
      }
    }
  });
  if (row.has<Interactive>()) {
    d.node.actions.push_back(AccessAction::Click);
  }
  if (selectableTable(tableOf(row))) {
    d.node.selected = row.has<RowSelected>();
  }
  d.node.rowIndex = static_cast<int>(row.get<ListRow>().index) + 2;
  return d;
}

// With a cell cursor a reader stands on a cell and not on its row: it says what else the row would.
std::optional<AccessDescription> describeCell(flecs::entity cell, AccessBuild& /*build*/) {
  const flecs::entity table = tableOf(cell);
  const int column = cell.get<TableCellPart>().column;
  const bool controls = holdsControls(cell);
  AccessDescription d = accessLeaf(cell, gridTable(table) ? AccessRole::GridCell : AccessRole::Cell,
                                   controls ? std::string{} : firstText(cell));
  d.leaf = !controls;
  d.node.columnIndex = columnIndexOf(table, column);
  const flecs::entity row = cell.parent();
  if (hasCellCursor(table) && isTableRow(row)) {
    if (const TableColumn* own = itemAt(table.get<TableView>().columns, column); own != nullptr && controls) {
      d.node.name = own->title;
    }
    d.node.rowIndex = static_cast<int>(row.get<ListRow>().index) + 2;
    if (selectableTable(table)) {
      d.node.selected = row.has<RowSelected>();
    }
    d.node.actions.push_back(AccessAction::Click);
  }
  if (isEditable(cell) && !controls) {
    d.node.customActions.push_back({.id = kEdit, .name = "Edit"});
    d.node.keyShortcuts = "F2";
  }
  return d;
}

// A click on a cell goes to its row, which asks the cursor where the focus goes.
bool actOnCell(flecs::entity cell, const AccessActionRequest& request) {
  const flecs::entity table = tableOf(cell);
  if (request.action == AccessAction::Custom && request.custom == kEdit && isEditable(cell) && isTableRow(cell.parent())) {
    editTableCell(table, cell.parent().get<ListRow>().key, cell.get<TableCellPart>().column);
    return true;
  }
  if (request.action == AccessAction::Click && hasCellCursor(table) && isTableRow(cell.parent())) {
    const std::optional<TableCell> before = tableCursor(table);
    table.ensure<TableView>().cursorColumn = cell.get<TableCellPart>().column;
    table.modified<TableView>();
    if (const auto [key, index] = cell.parent().get<ListRow>(); before && before->key == key) {
      tellCursor(table, before, index);  // else the click does
    }
  }
  return false;
}

}  // namespace

flecs::entity tableHeader(flecs::entity table, int column) {
  if (!alive(table) || !table.has<TableState>()) {
    return {};
  }
  const flecs::entity* cell = itemAt(table.get<TableState>().data->headers, column);
  return cell != nullptr && alive(*cell) ? *cell : flecs::entity{};
}

flecs::entity tableCell(flecs::entity table, std::uint64_t key, int column) {
  flecs::entity found;
  if (const flecs::entity row = listRow(table, key); row.is_valid()) {
    row.children([&](flecs::entity cell) {
      if (const TableCellPart* part = cell.try_get<TableCellPart>(); part != nullptr && part->column == column) {
        found = cell;
      }
    });
  }
  return found;
}

namespace detail {

flecs::entity makeTableRow(flecs::entity rows) {
  return spawn(rows, LayoutContainer{.direction = LayoutDirection::Row, .align = LayoutAlign::Stretch});
}

flecs::entity makeTableCell(flecs::entity row, int column) {
  // Beside a text of several lines the others begin where it does.
  const TableView* view = widgetOf<TableView>(tableOf(row));
  const LayoutAlign align = view != nullptr && view->fitRows ? LayoutAlign::Start : LayoutAlign::Center;
  return spawn(row, TableCellPart{.column = column},
               LayoutContainer{.direction = LayoutDirection::Row, .padding = kCellPadding, .gap = 6, .align = align},
               LayoutItem{SizeRule::fixed(0.0F)}, ClipsChildren{});
}

flecs::entity makeTableText(flecs::entity cell) {
  const flecs::entity text = makeLabel(cell, "", textSizeOf(tableOf(cell)));
  cell.ensure<TableCellPart>().text = text;
  return text;
}

void registerTableView(const flecs::world& world) {
  registerWidget<TableView, TableViewReady>(world);
  world.component<TableSortRequested>();
  world.component<TableColumnResized>();
  world.component<TableColumnMoved>();
  world.component<TableState>();
  world.component<TableHeaderPart>();
  world.component<TableRowsPart>();
  world.component<TableStrut>();
  registerTableCells(world);
  registerTableEditing(world);
  world.component<TableHeaderCell>();
  world.component<TableDivider>();
  world.component<TableDividerLine>();
  persistComponent<TableView>(world, restoreTable, saveTable);
  // Before the list's: a table's rows have ListRow too.
  addAccessKind(world, {.matches = isAccessKind<TableView>, .describe = describeTable, .scroller = rowsPartOf});
  addAccessKind(world, {.matches = isAccessKind<TableHeaderPart>, .describe = describeHeader, .scroller = nothingOf});
  addAccessKind(world, {.matches = isAccessKind<TableHeaderCell>, .describe = describeHeaderCell, .act = actOnHeaderCell});
  addAccessKind(world, {.matches = isAccessKind<TableRowsPart>, .describe = describeRowsPart});
  addAccessKind(world, {.matches = isTableRow, .describe = describeTableRow});
  addAccessKind(world, {.matches = isAccessKind<TableCellPart>, .describe = describeCell, .act = actOnCell});
}

void setUpTableView(flecs::entity table) {
  // Its own look (padding, gap) is the application's; how its parts stand is not.
  LayoutContainer layout = table.has<LayoutContainer>() ? table.get<LayoutContainer>() : LayoutContainer{};
  layout.direction = LayoutDirection::Column;
  layout.align = LayoutAlign::Stretch;
  layout.columns.clear();
  table.set<LayoutContainer>(layout);
  if (!table.has<LayoutItem>()) {
    table.set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(kDefaultHeight)});
  }
  if (!table.has<ClipsChildren>()) {
    table.set<ClipsChildren>({});
  }
  table.add<TableViewReady>();
  makeParts(table);
}

void updateTableView(flecs::entity table, const IRenderer& renderer) {
  if (!hasParts(table)) {
    makeParts(table);
  }
  // A copy: making rows may move the component or end the table.
  const TableState parts = table.get<TableState>();  // NOLINT(performance-unnecessary-copy-initialization)
  TableData& data = *parts.data;
  const float textSize = data.textSize;
  bool changed = followView(table, data);
  bool seen = false;  // wider content
  if (changed) {
    updateHeader(parts.header, data);
    orderHeader(parts.header, data);
  } else {
    seen = measureColumns(table, parts, data);
  }
  bool rewraps = textSize != data.textSize;
  const float room = roomIn(table, parts.rows);
  if (std::vector<float> own = ownWidths(table.get<TableView>(), data, room); changed || seen || room != data.room || own != data.own) {
    data.room = room;
    data.own = std::move(own);
    std::vector<float> widths = tableColumnWidths(data.columns, data.byUser, room, data.own);
    rewraps = followWraps(table.get<TableView>(), data, widths) || rewraps;
    if (changed || widths != data.widths) {
      data.widths = std::move(widths);
      placeColumns(table, parts, data);
      changed = true;
    }
    if (const FrozenColumns frozen = frozenColumns(data.shown, data.widths, data.freeze, room); frozen != data.frozen) {
      data.frozen = frozen;
      changed = true;
    }
  }
  const ListSource* source = table.try_get<ListSource>();
  data.givenHeights = source != nullptr && source->items != nullptr && source->items->givesHeights();
  const TableView& view = table.get<TableView>();
  const bool rebuilt = updateListRows(table, {.height = view.rowHeight, .fit = view.fitRows, .restyled = rewraps && view.fitRows});
  if (!alive(table) || !hasParts(table)) {
    return;
  }
  if (changed || rebuilt) {
    for (const flecs::entity row : listRowsOf(table)) {
      fitCells(row, data);
    }
  }
  updateCursor(table, data, changed);  // (updateListRows() told new rows)
  fitDividers(data);
  if (scrollTogether(parts, data) || changed || rebuilt) {
    freezeColumns(table, parts, data, changed || rebuilt);
  }
  showFrozenEdge(table, data);
  showDropLine(table, parts, data);
  placeHeaderStop(data);
  updateEditing(table, renderer);
}

}  // namespace detail

}  // namespace plum
