// SPDX-License-Identifier: MPL-2.0
// TableView: a header over the rows list_rows.cpp makes, and the columns both follow.
#include "plum/ecs/table_view.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../double_click.hpp"
#include "access_kinds.hpp"
#include "entity_tree_walk.hpp"
#include "list_rows.hpp"
#include "persist_kinds.hpp"
#include "table_columns.hpp"
#include "virtual_rows.hpp"
#include "widget_parts.hpp"

#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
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
constexpr glm::vec4 kHeaderPadding{8.0F, 5.0F, 8.0F, 5.0F};
constexpr glm::vec4 kCellPadding{8.0F, 3.0F, 8.0F, 3.0F};

// Tags on the table's two parts: the header and what the rows are in.
struct TableHeaderPart {};
struct TableRowsPart {};
// In the latter, before the rows: as wide as all columns, so that a table without rows scrolls
// sideways as far as its header.
struct TableStrut {};
// A row's cell, and the text in it when the table made that.
struct TableCellPart {
  int column{0};
  flecs::entity text{};
};
// The header of a column.
struct TableHeaderCell {
  int column{0};
  flecs::entity title{};
  flecs::entity arrow{};
  flecs::entity divider{};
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
  TableSort sort;
  float textSize{0.0F};
  glm::vec4 arrowColor{0.0F};
  float room{-1.0F};
  std::vector<float> widths;  // of the columns now
  std::vector<flecs::entity> headers;
  float sideways{0.0F};  // how far header and rows are both scrolled
  int stop{0};           // the column whose header Tab goes to
};
struct TableState {
  std::shared_ptr<TableData> data;
  flecs::entity header{};
  flecs::entity rows{};
  flecs::entity strut{};
};

flecs::entity tableOf(flecs::entity part) {
  flecs::entity e = part;
  while (alive(e) && !e.has<TableView>()) {
    e = e.parent();
  }
  return e;
}

float textSizeOf(flecs::entity table) {
  const TableView* view = alive(table) ? table.try_get<TableView>() : nullptr;
  return view != nullptr && view->textSize > 0.0F ? view->textSize : themeOf(table.world()).textSize;
}

bool sideArrow(const KeyInput& input) { return input.event.key == Key::Left || input.event.key == Key::Right; }

// --- Widths the user sets ---

// Gives `column` the width `wanted` (0: its own rule again). Growing columns before it keep the
// width they have, or the divider would not stay where the user drags it.
void resizeColumn(flecs::entity table, const TableData& data, std::size_t column, float wanted) {
  TableView* view = table.try_get_mut<TableView>();
  if (view == nullptr || column >= view->columns.size() || column >= data.widths.size()) {
    return;
  }
  std::vector<float> widths = view->widths;
  widths.resize(view->columns.size(), 0.0F);
  if (wanted > 0.0F) {
    for (std::size_t c = 0; c < column; ++c) {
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
    resizeColumn(table, *data, column, 0.0F);
  }
}

// --- The header's clicks and keys ---

bool headerDoesSomething(const TableColumn& column) { return column.sortable || column.resizable; }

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

// The column Left, Right, Home or End goes to from `at`: the next one whose header does
// something.
std::optional<int> columnAfterKey(const std::vector<TableColumn>& columns, int at, Key key) {
  const int count = static_cast<int>(columns.size());
  const bool forward = key == Key::Right || key == Key::Home;
  if (key != Key::Left && key != Key::Right && key != Key::Home && key != Key::End) {
    return std::nullopt;
  }
  int next = key == Key::Home ? 0 : key == Key::End ? count - 1
                                                    : at + (forward ? 1 : -1);
  while (next >= 0 && next < count && !headerDoesSomething(columns[static_cast<std::size_t>(next)])) {
    next += forward ? 1 : -1;
  }
  return next >= 0 && next < count ? next : at;
}

void onHeaderKey(flecs::entity header, KeyInput& input) {
  const KeyModifiers& modifiers = input.event.modifiers;
  const flecs::entity table = header.parent();
  const flecs::entity cell = childWithFocus(header);
  if (input.event.action == KeyAction::Release || modifiers.control || modifiers.alt || modifiers.super ||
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
  if (const std::optional<int> to = columnAfterKey(view.columns, column, input.event.key)) {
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
  }
  TableState state{.data = std::make_shared<TableData>()};
  const LayoutContainer row{.direction = LayoutDirection::Row, .align = LayoutAlign::Stretch};
  state.header = spawn(table, WidgetPart{}, TableHeaderPart{}, row, LayoutItem{.width = SizeRule::grow()},
                       PreferredWidth{}, FollowsScroll{},
                       ScrollContainer{.vertical = false, .horizontal = true, .showScrollbars = false}, surface(ThemeColor::Raised));
  state.header.observe<KeyInput>([](flecs::entity self, KeyInput& input) { onHeaderKey(self, input); });
  state.rows = spawn(table, WidgetPart{}, TableRowsPart{},
                     LayoutContainer{.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch},
                     LayoutItem{SizeRule::grow(), SizeRule::grow()}, PreferredWidth{}, ScrollContainer{.horizontal = true});
  state.strut = spawn(state.rows, WidgetPart{}, TableStrut{}, LayoutItem{SizeRule::fixed(0.0F), SizeRule::fixed(0.0F)});
  setUpListRows(table, state.rows);
  table.set<TableState>(state);
}

bool hasParts(flecs::entity table) {
  const TableState* state = table.try_get<TableState>();
  return state != nullptr && alive(state->header) && alive(state->rows) && alive(state->strut);
}

flecs::entity makeHeaderCell(flecs::entity header, int column) {
  const DrawOrder* order = header.parent().try_get<DrawOrder>();
  const DrawOrder above{.layer = order != nullptr ? order->layer : std::uint8_t{0}, .z = (order != nullptr ? order->z : 0.0F) + 1.0F};
  const flecs::entity cell = spawn(
      header, WidgetPart{}, LayoutItem{},
      LayoutContainer{.direction = LayoutDirection::Row, .padding = kHeaderPadding, .gap = 5, .align = LayoutAlign::Center},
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
  if (view.columns == data.columns && view.widths == data.byUser && view.sort == data.sort &&
      textSize == data.textSize && arrowColor == data.arrowColor && data.headers.size() == view.columns.size() &&
      std::ranges::all_of(data.headers, wholeHeaderCell)) {
    return false;
  }
  data.columns = view.columns;
  data.byUser = view.widths;
  data.sort = view.sort;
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
  const float arrowSize = std::round(data.textSize * 0.55F);
  for (std::size_t c = 0; c < data.columns.size(); ++c) {
    const TableColumn& column = data.columns[c];
    const flecs::entity cell = data.headers[c];
    const TableHeaderCell parts = cell.get<TableHeaderCell>();
    setLabel(parts.title, column.title);
    setTextSize(parts.title, data.textSize);
    justify(cell, column.align);
    setTag(cell, world.id<Interactive>(), headerDoesSomething(column));
    setTag(cell, world.id<Focusable>(), headerDoesSomething(column));
    if (cell.get<Themed>().interactive != column.sortable) {
      cell.ensure<Themed>().interactive = column.sortable;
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

void setPreferredWidth(flecs::entity part, float width) {
  if (part.get<PreferredWidth>().pixels != width) {
    part.set<PreferredWidth>({width});
    markLayoutDirty(part);
  }
}

// The widths onto the header; the cells get theirs with the rows.
void placeColumns(const TableState& parts, const TableData& data) {
  for (std::size_t c = 0; c < data.widths.size(); ++c) {
    setLayoutInput(data.headers[c], fixedWidth(data.widths[c]));
    data.headers[c].get<TableHeaderCell>().divider.ensure<Transform2D>().position.x = data.widths[c] - kGrabBefore;
  }
  LayoutItem strut = fixedWidth(std::accumulate(data.widths.begin(), data.widths.end(), 0.0F));
  strut.height = SizeRule::fixed(0.0F);
  setLayoutInput(parts.strut, strut);
  // What the table asks for must not follow the room it got, or a table beside something else
  // that grows would take more of it with each layout.
  const std::vector<float> least = tableColumnWidths(data.columns, data.byUser, 0.0F);
  const float preferred = std::accumulate(least.begin(), least.end(), 0.0F);
  setPreferredWidth(parts.header, preferred);
  setPreferredWidth(parts.rows, preferred);
}

void fitCells(flecs::entity row, const TableData& data) {
  for (const flecs::entity cell : childrenOf(row)) {
    const TableCellPart* part = cell.try_get<TableCellPart>();
    if (part == nullptr) {
      continue;
    }
    const flecs::entity text = part->text;
    const auto column = static_cast<std::size_t>(part->column);
    setShown(cell, column < data.columns.size());
    if (column < data.columns.size()) {
      setLayoutInput(cell, fixedWidth(data.widths[column]));
      justify(cell, data.columns[column].align);
    }
    setTextSize(text, data.textSize);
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
// other along.
void scrollTogether(const TableState& parts, TableData& data) {
  ScrollState& header = parts.header.ensure<ScrollState>();
  ScrollState& rows = parts.rows.ensure<ScrollState>();
  const bool byHeader = header.offset.x != data.sideways && rows.offset.x == data.sideways;
  ScrollState& to = byHeader ? rows : header;
  data.sideways = byHeader ? header.offset.x : rows.offset.x;
  if (to.offset.x != data.sideways) {
    to.offset.x = to.target.x = data.sideways;
    to.animating = to.animating && byHeader;  // the rows may be on their way up or down
    markLayoutDirty(byHeader ? parts.rows : parts.header);
  }
}

// One Tab stop in the header: where the focus is or was last.
void placeHeaderStop(TableData& data) {
  const auto count = static_cast<int>(data.columns.size());
  for (int c = 0; c < count; ++c) {
    if (data.headers[static_cast<std::size_t>(c)].has<Focused>()) {
      data.stop = c;
    }
  }
  if (const TableColumn* column = itemAt(data.columns, data.stop); column == nullptr || !headerDoesSomething(*column)) {
    const auto first = std::ranges::find_if(data.columns, headerDoesSomething);
    data.stop = static_cast<int>(first - data.columns.begin());
  }
  for (int c = 0; c < count; ++c) {
    const flecs::entity cell = data.headers[static_cast<std::size_t>(c)];
    setTag(cell, cell.world().id<OutOfTabOrder>(), c != data.stop);
  }
}

// --- What is kept between runs ---

const std::string& savedName(const TableColumn& column) { return column.key.empty() ? column.title : column.key; }

// `key/widths`: name, width, name, width... of the columns the user set. `key/scroll`: the rows'.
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
  if (const auto offset = store.get<glm::vec2>(persistKey(persist, "scroll")); offset && *offset != glm::vec2{0.0F}) {
    if (!table.has<TableViewReady>()) {
      setUpTableView(table);
    }
    table.get<TableState>().rows.set<PendingScroll>({.offset = glm::max(*offset, glm::vec2{0.0F})});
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
  const std::string key = persistKey(persist, "widths");
  if (!widths.empty()) {
    store.set(key, widths);
  } else if (!view.columns.empty() && store.value(key)) {
    store.remove(key);
  }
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

std::optional<AccessDescription> describeTable(flecs::entity table, AccessBuild& /*build*/) {
  const TableView& view = table.get<TableView>();
  AccessDescription d = accessGroup(table, selectableTable(table) ? AccessRole::Grid : AccessRole::Table);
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

std::optional<AccessDescription> describeHeaderCell(flecs::entity cell, AccessBuild& /*build*/) {
  const TableView* view = widgetOf<TableView>(tableOf(cell));
  const int column = cell.get<TableHeaderCell>().column;
  const TableColumn* shown = view != nullptr ? itemAt(view->columns, column) : nullptr;
  if (shown == nullptr) {
    return std::nullopt;
  }
  AccessDescription d = accessLeaf(cell, AccessRole::ColumnHeader, shown->title);
  d.node.columnIndex = column + 1;
  if (view->sort.column == column) {
    d.node.sort = view->sort.descending ? AccessSort::Descending : AccessSort::Ascending;
  }
  if (shown->sortable) {
    d.node.actions.push_back(AccessAction::Click);
  }
  return d;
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

std::optional<AccessDescription> describeCell(flecs::entity cell, AccessBuild& /*build*/) {
  const bool controls = holdsControls(cell);
  AccessDescription d = accessLeaf(cell, selectableTable(tableOf(cell)) ? AccessRole::GridCell : AccessRole::Cell,
                                   controls ? std::string{} : firstText(cell));
  d.leaf = !controls;
  d.node.columnIndex = cell.get<TableCellPart>().column + 1;
  return d;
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
  return spawn(row, TableCellPart{.column = column},
               LayoutContainer{.direction = LayoutDirection::Row, .padding = kCellPadding, .gap = 6, .align = LayoutAlign::Center},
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
  world.component<TableState>();
  world.component<TableHeaderPart>();
  world.component<TableRowsPart>();
  world.component<TableStrut>();
  world.component<TableCellPart>();
  world.component<TableHeaderCell>();
  world.component<TableDivider>();
  world.component<TableDividerLine>();
  persistComponent<TableView>(world, restoreTable, saveTable);
  // Before the list's: a table's rows have ListRow too.
  addAccessKind(world, {.matches = isAccessKind<TableView>, .describe = describeTable, .scroller = rowsPartOf});
  addAccessKind(world, {.matches = isAccessKind<TableHeaderPart>, .describe = describeHeader, .scroller = nothingOf});
  addAccessKind(world, {.matches = isAccessKind<TableHeaderCell>, .describe = describeHeaderCell});
  addAccessKind(world, {.matches = isAccessKind<TableRowsPart>, .describe = describeRowsPart});
  addAccessKind(world, {.matches = isTableRow, .describe = describeTableRow});
  addAccessKind(world, {.matches = isAccessKind<TableCellPart>, .describe = describeCell});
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

void updateTableView(flecs::entity table) {
  if (!hasParts(table)) {
    makeParts(table);
  }
  // A copy: making rows may move the component or end the table.
  const TableState parts = table.get<TableState>();  // NOLINT(performance-unnecessary-copy-initialization)
  TableData& data = *parts.data;
  bool changed = followView(table, data);
  if (changed) {
    updateHeader(parts.header, data);
  }
  if (const float room = roomIn(table, parts.rows); changed || room != data.room) {
    data.room = room;
    std::vector<float> widths = tableColumnWidths(data.columns, data.byUser, room);
    if (changed || widths != data.widths) {
      data.widths = std::move(widths);
      placeColumns(parts, data);
      changed = true;
    }
  }
  const bool rebuilt = updateListRows(table, table.get<TableView>().rowHeight);
  if (!alive(table) || !hasParts(table)) {
    return;
  }
  if (changed || rebuilt) {
    for (const flecs::entity row : listRowsOf(table)) {
      fitCells(row, data);
    }
  }
  fitDividers(data);
  scrollTogether(parts, data);
  placeHeaderStop(data);
}

}  // namespace detail

}  // namespace plum
