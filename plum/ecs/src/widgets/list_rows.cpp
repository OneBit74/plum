// SPDX-License-Identifier: MPL-2.0
// The rows of a State's items for what is in view, their selection and keyboard: what lists and
// tables share (list_rows.hpp).
#include "list_rows.hpp"

#include <algorithm>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../double_click.hpp"
#include "../focus_search.hpp"
#include "../layout_store.hpp"
#include "item_keys.hpp"
#include "table_cells.hpp"
#include "table_editing.hpp"
#include "type_search.hpp"
#include "varied_rows.hpp"
#include "../layout_transition.hpp"
#include "virtual_rows.hpp"
#include "widget_parts.hpp"

#include "plum/core/profiling.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/table_view.hpp"
#include "plum/ecs/theme.hpp"

namespace plum {

using namespace detail;  // the shared helpers and per-type steps (widget_parts.hpp)

namespace {

constexpr float kHoverTint = 0.35F;  // of the selected rows' tint

// Tag on the tint over a row's own box, under what is in the row.
struct ListRowTint {};

// On a row: which of the items with its key it shows, and what the list added to it.
struct ListRowParts {
  std::size_t nth{0};
  flecs::entity tint{};      // valid while the list can be selected in
  bool cursor{false};        // its cells take the focus, not it
  bool edited{false};        // a double click edits its cells
  bool interactive{false};   // the list added Interactive
  bool focusable{false};     // ... and Focusable
  bool observed{false};      // its clicks (once: observers stay)
};

// Where the focus of a removed row goes (FocusMovesToNextRow).
struct FocusHandedOn {
  ItemId item;
  std::size_t place{0};  // which of the row's controls (FocusInRow)
};

// An item whose row is to be in view, until the scrolling to it is over: where rows are measured on
// the way, it is not where it was thought to be.
struct ScrollAim {
  std::uint64_t key{0};
  std::optional<float> destination;  // of the scroll container, once it goes there
};

// How the heights of rows are found.
enum class RowHeightKind : std::uint8_t { Uniform,
                                          Fitted,
                                          Given };

// What a list knows between updates. Behind a pointer: making rows moves components.
struct ListData {
  // What the rows were last built from.
  const ListItems* items{nullptr};
  std::uint64_t version{0};
  ItemKeys keys;
  ItemSelection selection;
  std::vector<std::uint64_t> chosen;  // selection.keys, sorted
  std::optional<std::size_t> currentSlot;
  RowsInView view;
  float rowHeight{0.0F};
  bool fixedHeight{false};
  RowHeightKind heights{RowHeightKind::Uniform};
  std::unique_ptr<VariedRows> varied;  // unless Uniform
  bool rekeyed{false};               // `keys` are others than `varied` knows
  float width{0.0F};     // of what the rows are in, and the theme's text size: measured heights
  float textSize{0.0F};  // hold for these
  std::optional<ScrollAim> aim;
  std::size_t rows{0};
  glm::vec4 tint{0.0F};
  bool cursor{false};  // hasCellCursor()
  flecs::entity stop{};
  // Asked for since: the item whose row takes the focus, the one to scroll to.
  std::optional<std::uint64_t> focus;
  std::optional<std::uint64_t> reveal;
  // The last click, for double clicks.
  std::uint64_t clicked{0};
  double clickedAt{-1.0};
  // What was typed to jump to an item.
  std::string search;
  double lastTyped{-1.0};
};

// On the widget (the list, the table), which outlives its rows.
struct ListState {
  std::shared_ptr<ListData> data;
};
// ... whose rows are to be scrolled to a place from an earlier run.
struct RestoredRowPlace {
  RowPlace place;
};
// ... that has its rows in a part of it.
struct ListRowsIn {
  flecs::entity container{};
};

// (Shared: what handlers do may end the widget.)
std::shared_ptr<ListData> dataOf(flecs::entity widget) {
  const ListState* state = alive(widget) ? widget.try_get<ListState>() : nullptr;
  return state != nullptr ? state->data : nullptr;
}

flecs::entity containerOf(flecs::entity widget) {
  const ListRowsIn* in = widget.try_get<ListRowsIn>();
  return in != nullptr && alive(in->container) ? in->container : widget;
}

flecs::entity widgetOfRows(flecs::entity container) {
  return container.has<ListState>() ? container : container.parent();
}

// The selection in the widget's component; null: it has none (any more).
ItemSelection* selectionOf(flecs::entity widget) {
  if (ListView* list = widget.try_get_mut<ListView>()) {
    return &list->selection;
  }
  if (TableView* table = widget.try_get_mut<TableView>()) {
    return &table->selection;
  }
  return nullptr;
}

void markSelectionChanged(flecs::entity widget) {
  if (widget.has<ListView>()) {
    widget.modified<ListView>();
  } else if (widget.has<TableView>()) {
    widget.modified<TableView>();
  }
}

void emitSelectionChanged(flecs::entity widget, const ListData& data, std::uint64_t key) {
  widget.emit<ListSelectionChanged>({.key = key, .index = data.keys.find(key).value_or(0)});
}

// Selects as `gesture` says, for the user: the item gets the focus, the application is told.
void selectByUser(flecs::entity widget, ListData& data, std::uint64_t key, SelectionGesture gesture) {
  ItemSelection* selection = selectionOf(widget);
  const bool changed = selection != nullptr && selectItem(*selection, data.keys.all(), key, gesture);
  if (selection != nullptr && selection->mode == SelectionMode::None) {
    selection->current = key;  // a cell cursor goes there all the same
  }
  data.focus = key;
  markSelectionChanged(widget);
  if (changed) {
    emitSelectionChanged(widget, data, key);
  }
}

void onRowClick(flecs::entity row, Click& click) {
  const flecs::entity list = widgetOfRows(row.parent());
  const std::shared_ptr<ListData> data = dataOf(list);
  const ItemSelection* selection = data != nullptr ? selectionOf(list) : nullptr;
  const bool selects = selection != nullptr && (selection->mode != SelectionMode::None || hasCellCursor(list));
  if (selection == nullptr || (!selects && !hasEditableCells(list))) {
    return;
  }
  const std::optional<TableCell> before = tableCursor(list);
  click.handled = selects;
  const auto [key, index] = row.get<ListRow>();
  const SelectionGesture gesture = selectionGesture(click.modifiers, shortcutStyleOf(list.world()));
  const double now = widgetSeconds(list.world());
  const bool plain = gesture == SelectionGesture{};
  const bool twice = plain && data->clicked == key && data->clickedAt >= 0.0 && now - data->clickedAt < kDoubleClickSeconds;
  data->clicked = key;
  data->clickedAt = twice || !plain ? -1.0 : now;
  if (selects) {
    selectByUser(list, *data, key, gesture);
  }
  flecs::entity focused;
  if (alive(row) && childWith(row.parent(), row.world().id<Focused>(), &focused) == row && focused.has<AcceptsText>()) {
    data->focus.reset();  // the click was into a text in the row: typing goes on there
  }
  tellCursor(list, before, index);
  if (twice && alive(list) && alive(row) && startEditingAt(list, row, click.position)) {
    click.handled = true;
  } else if (twice && selects && alive(list)) {
    list.emit<ListActivated>({.key = key, .index = index});
  }
}

// Where the keyboard goes on from: the item focus is moving to, else the one whose row has
// the focus or holds it, else the current one.
std::optional<std::size_t> keyboardSlot(const ItemSelection& selection, const ListData& data, flecs::entity focusedRow) {
  std::optional<std::uint64_t> key = data.focus;
  if (!key && focusedRow.is_valid() && focusedRow.has<ListRow>()) {
    key = focusedRow.get<ListRow>().key;
  }
  if (!key) {
    key = currentItem(selection);
  }
  return key ? data.keys.find(*key) : std::nullopt;
}

// The slot a page away: one row stays to go by.
std::size_t slotPageAfter(const ListData& data, std::size_t at, bool down) {
  const std::size_t last = data.keys.size() - 1;
  if (data.varied && at < data.varied->offsets().size()) {  // (else the list changed in this frame)
    return std::min(data.varied->slotPageAfter(at, down), last);
  }
  const std::size_t page = std::max<std::size_t>(data.view.page, 2) - 1;
  return down ? (last - at > page ? at + page : last) : (at > page ? at - page : 0);
}

// Where `key` leads from slot `at` (nullopt: nowhere yet); nullopt: it is no such key.
std::optional<std::size_t> slotAfterKey(Key key, std::optional<std::size_t> at, const ListData& data) {
  const std::size_t last = data.keys.size() - 1;
  const std::size_t start = std::min(data.view.first, last);
  switch (key) {
    case Key::Up:
      return at ? (*at > 0 ? *at - 1 : 0) : start;
    case Key::Down:
      return at ? std::min(*at + 1, last) : start;
    case Key::PageUp:
      return at ? slotPageAfter(data, *at, false) : start;
    case Key::PageDown:
      return at ? slotPageAfter(data, *at, true) : start;
    case Key::Home:
      return 0;
    case Key::End:
      return last;
    default:
      return std::nullopt;
  }
}

// The keys of a cell cursor's own: along the row, into a cell and out again. `at`: the item the
// keyboard is at. Whether that was all there is to do; Ctrl+Home and Ctrl+End go on as Home and End.
bool useCursorKey(flecs::entity table, ListData& data, std::size_t at, flecs::entity focused, KeyInput& input, KeyModifiers& modifiers) {
  const Key key = input.event.key;
  const flecs::entity cell = cellAround(focused);
  if (key == Key::Escape && cell.is_valid() && cell != focused) {
    input.handled = true;
    requestFocus(table.world(), cell);
    requestFrame(table.world());
    return true;
  }
  if (focused.has<AcceptsText>()) {
    return true;  // typing in a cell
  }
  if ((key == Key::Enter || key == Key::F2) && cell == focused && input.event.action == KeyAction::Press && modifiers == KeyModifiers{}) {
    input.handled = (isEditable(cell) && startEditing(table, data.keys[at], cell.get<TableCellPart>().column)) || enterCell(cell);
    return input.handled;
  }
  const ShortcutStyle style = shortcutStyleOf(table.world());
  const bool mac = style == ShortcutStyle::Mac;
  const bool command = primaryModifier(modifiers, style);
  const bool sideways = key == Key::Left || key == Key::Right;
  if (modifiers.alt || (mac ? modifiers.control : modifiers.super) || (command && sideways && !mac)) {
    return false;  // someone else's (Cmd+Left and Cmd+Right are a Mac's Home and End)
  }
  TableView& view = table.ensure<TableView>();
  const std::optional<int> to = cursorColumnAfter(view, key, command);
  if (!to) {
    return false;
  }
  const bool moves = *to != cursorColumn(view);
  view.cursorColumn = *to;
  if (command && !sideways) {
    modifiers.control = modifiers.super = false;
    return false;
  }
  if (moves || !sideways) {  // at the edge an arrow may lead out of the table
    input.handled = true;
    view.selection.current = data.keys[at];
    data.focus = data.keys[at];
    table.modified<TableView>();
  }
  return true;
}

void onRowsKey(flecs::entity container, KeyInput& input) {
  const flecs::entity list = widgetOfRows(container);
  const std::shared_ptr<ListData> data = dataOf(list);
  const bool cursor = hasCellCursor(list);
  ItemSelection* selection = data != nullptr ? selectionOf(list) : nullptr;
  const SelectionMode mode = selection != nullptr ? selection->mode : SelectionMode::None;
  if (data == nullptr || (mode == SelectionMode::None && !cursor) || data->keys.size() == 0 ||
      input.event.action == KeyAction::Release) {
    return;
  }
  flecs::entity focused;
  const flecs::entity focusedRow = childWith(container, container.world().id<Focused>(), &focused);
  const std::optional<std::size_t> at = keyboardSlot(*selection, *data, focusedRow);
  const std::optional<TableCell> before = tableCursor(list);
  KeyModifiers modifiers = input.event.modifiers;
  if (cursor && at && focused.is_valid() && useCursorKey(list, *data, *at, focused, input, modifiers)) {
    tellCursor(list, before, *at);
    return;
  }
  if (focused.is_valid() && focused.has<AcceptsText>()) {
    return;  // typing in a row
  }
  const ShortcutStyle style = shortcutStyleOf(list.world());
  Key key = input.event.key;
  if (modifiers.alt || (style == ShortcutStyle::Mac ? modifiers.control : modifiers.super)) {
    return;  // someone else's shortcut
  }
  if (style == ShortcutStyle::Mac && modifiers.super && (key == Key::Up || key == Key::Down)) {
    key = key == Key::Up ? Key::Home : Key::End;
    modifiers.super = false;
  }
  const SelectionGesture gesture = selectionGesture(modifiers, style);
  if (mode == SelectionMode::Single && gesture.toggle) {
    return;
  }
  if (const std::optional<std::size_t> to = slotAfterKey(key, at, *data)) {
    input.handled = true;
    const std::uint64_t target = data->keys[*to];
    if (gesture.toggle && !gesture.extend) {  // goes there only
      selection->current = target;
      data->focus = target;
      markSelectionChanged(list);
      tellCursor(list, before, *to);
      return;
    }
    if (gesture.extend && at && !selection->anchor && !currentItem(*selection)) {
      selection->anchor = data->keys[*at];  // the focused row, where nothing is selected yet
    }
    selectByUser(list, *data, target, gesture);
    tellCursor(list, before, *to);
    return;
  }
  if (key == Key::A && gesture.toggle && !gesture.extend) {
    input.handled = true;
    if (selectAllItems(*selection, data->keys.all())) {
      const std::uint64_t current = currentItem(*selection).value_or(data->keys[0]);
      markSelectionChanged(list);
      emitSelectionChanged(list, *data, current);
    }
    return;
  }
  if (key == Key::F2 && at && focusedRow.is_valid() && focused == focusedRow && modifiers == KeyModifiers{} && hasEditableCells(list)) {
    input.handled = startEditingRow(list, data->keys[*at]);
    return;
  }
  // Enter and Space belong to a control in the row that has the focus.
  const bool onControl = focusedRow.is_valid() && focused != focusedRow && !(cursor && cellAround(focused) == focused);
  if ((key != Key::Enter && key != Key::Space) || !at || onControl || (key == Key::Space && mode == SelectionMode::None)) {
    return;
  }
  input.handled = true;
  if (input.event.action == KeyAction::Repeat) {
    return;
  }
  if (key == Key::Enter) {
    list.emit<ListActivated>({.key = data->keys[*at], .index = *at});
  } else {
    // Space adds or removes also without Ctrl: Ctrl+Space and Cmd+Space are the system's on a Mac.
    selectByUser(list, *data, data->keys[*at], {.toggle = !gesture.extend, .extend = gesture.extend});
  }
}

// --- Rows ---

flecs::entity makeTint(flecs::entity row) {
  flecs::entity first;
  row.children([&](flecs::entity child) {
    if (!first.is_valid() && child.has<Transform2D>()) {
      first = child;
    }
  });
  const flecs::entity tint = row.world()
                                 .entity()
                                 .child_of(row)
                                 .add<WidgetPart>()
                                 .add<ListRowTint>()
                                 .add<Floating>()
                                 .set<Transform2D>({})
                                 .set<BoxVisual>({.color = glm::vec4{0.0F}, .pivot = {0.0F, 0.0F}})
                                 .set<StateFrom>({row});
  styleCorners(tint, ThemeRadius::Control);
  if (first.is_valid()) {
    placeBefore(tint, first);  // over the row's box, under what is in it
  }
  return tint;
}

// Adds a tag a row needs unless the application did, or takes back what this added (`lent`).
template <typename Tag>
void lend(flecs::entity row, bool wanted, bool& lent) {
  if (wanted && !row.has<Tag>()) {
    row.add<Tag>();
    lent = true;
  } else if (!wanted && std::exchange(lent, false)) {
    row.remove<Tag>();
  }
}

// Lets a row be clicked and focused, or takes back what that added. `cursor`: its cells take the
// focus. `edited`: a double click in it may edit a cell.
void setSelectable(flecs::entity row, bool selectable, bool cursor, bool edited) {
  ListRowParts parts = row.get<ListRowParts>();
  if (selectable == alive(parts.tint) && cursor == parts.cursor && edited == parts.edited) {
    return;
  }
  parts.cursor = cursor;
  parts.edited = edited;
  lend<Interactive>(row, selectable || cursor || edited, parts.interactive);
  lend<Focusable>(row, selectable && !cursor, parts.focusable);
  if (cursor) {
    row.set<PressFocuses>({cellAtPoint});
  } else {
    row.remove<PressFocuses>();
  }
  if (!selectable || cursor) {
    row.remove<OutOfTabOrder>();
  }
  if (selectable && !alive(parts.tint)) {
    parts.tint = makeTint(row);
  } else if (!selectable && alive(parts.tint)) {
    row.remove<RowSelected>();
    parts.tint.destruct();
    parts.tint = {};
  }
  if ((selectable || cursor || edited) && !parts.observed) {
    parts.observed = true;
    row.observe<Click>([](flecs::entity self, Click& click) { onRowClick(self, click); });
  }
  row.set<ListRowParts>(parts);
}

// The tint of a row: the theme's color of selected text, which text is readable on.
void colorTint(flecs::entity tint, glm::vec4 color, bool selected) {
  const auto faint = [&](float share) { return selected ? color : glm::vec4{glm::vec3{color}, color.a * share}; };
  const InteractiveColors wanted{.normal = faint(0.0F), .hovered = faint(kHoverTint), .pressed = faint(1.0F), .dropTarget = faint(1.0F), .dragging = faint(kHoverTint)};
  if (const InteractiveColors* now = tint.try_get<InteractiveColors>();
      now == nullptr || now->normal != wanted.normal || now->hovered != wanted.hovered) {
    tint.set<InteractiveColors>(wanted);
  }
}

// The tints are as large as their rows, which layout may have changed.
void fitTints(const std::vector<flecs::entity>& rows) {
  for (const flecs::entity row : rows) {
    const flecs::entity tint = row.get<ListRowParts>().tint;
    const LayoutRect* rect = row.try_get<LayoutRect>();
    if (rect != nullptr && alive(tint) && tint.get<BoxVisual>().size != rect->size) {
      tint.ensure<BoxVisual>().size = rect->size;
    }
  }
}

// --- The steps of updateListRows() ---

struct ExistingRows {
  std::vector<flecs::entity> rows;
  KeyedRows<ItemId> keyed;
  flecs::entity first;  // row or spacer
};

ExistingRows existingRows(flecs::entity container) {
  ExistingRows found;
  container.children([&](flecs::entity child) {
    const ListRow* row = child.try_get<ListRow>();
    if (row != nullptr) {
      found.rows.push_back(child);
      found.keyed.emplace_back(ItemId{.key = row->key, .nth = child.get<ListRowParts>().nth}, child);
    }
    if (!found.first.is_valid() && (row != nullptr || child.has<RowSpacer>())) {
      found.first = child;
    }
  });
  return found;
}

// The measured height stays while some row has it, so that a row that is higher than the others
// does not move all of them; when none has, the look of all changed (another text size).
float heightOf(const std::vector<flecs::entity>& rows, float known) {
  const bool still = known > 0.0F && std::ranges::any_of(rows, [known](flecs::entity row) {
                       const LayoutRect* rect = row.try_get<LayoutRect>();
                       return rect != nullptr && rect->size.y == known;
                     });
  const float measured = still ? known : measuredRowHeight(rows);
  return measured > 0.0F ? measured : known;
}

RowHeightKind heightKind(const ListItems& items, const RowSizing& sizing) {
  return items.givesHeights() ? RowHeightKind::Given : sizing.fit ? RowHeightKind::Fitted
                                                                  : RowHeightKind::Uniform;
}

// The rows there are go: what they were told of their height is nothing for the new kind.
void changeHeightKind(flecs::entity container, ListItems& items, ListData& data, RowHeightKind kind) {
  for (const flecs::entity row : existingRows(container).rows) {
    items.forget(row);
    row.destruct();
  }
  data.heights = kind;
  data.varied.reset();
  if (kind != RowHeightKind::Uniform) {
    data.varied = std::make_unique<VariedRows>(kind == RowHeightKind::Given);
  }
  data.rekeyed = true;
  data.rowHeight = 0.0F;
  data.aim.reset();
}

// The rows that are laid out, by the items there are now.
std::vector<MeasuredRow> measuredRows(const std::vector<flecs::entity>& rows, const ListData& data) {
  std::vector<MeasuredRow> measured;
  measured.reserve(rows.size());
  for (const flecs::entity row : rows) {
    const LayoutRect* rect = row.try_get<LayoutRect>();
    if (rect == nullptr) {
      continue;
    }
    const auto [key, index] = row.get<ListRow>();
    const ItemId id{.key = key, .nth = row.get<ListRowParts>().nth};
    if (const std::optional<std::size_t> slot = data.rekeyed ? data.keys.find(id) : std::optional{index}) {
      measured.push_back({.slot = *slot, .id = id, .height = rect->size.y});
    }
  }
  return measured;
}

// Whether the rows of a list were laid out in another width or text size than those measured. (A
// table knows it from its columns.)
bool measuredOtherwise(flecs::entity widget, flecs::entity container, ListData& data) {
  const LayoutRect* rect = container.try_get<LayoutRect>();
  if (container != widget || rect == nullptr) {
    return false;
  }
  const float width = std::exchange(data.width, rect->size.x);
  const float textSize = std::exchange(data.textSize, themeOf(widget.world()).textSize);
  return width > 0.0F && (width != data.width || textSize != data.textSize);
}

flecs::entity rowOfKey(const std::vector<flecs::entity>& rows, const std::optional<std::uint64_t>& key) {
  const auto at = std::ranges::find_if(rows, [&](flecs::entity row) { return key && row.get<ListRow>().key == *key; });
  return at != rows.end() ? *at : flecs::entity{};
}

// Rows measured on the way to an item that was gone to may have moved it: then the container
// scrolls on to where it is now.
void followAim(flecs::entity widget, ListData& data, const std::vector<flecs::entity>& rows, const RowsPlace& place) {
  const flecs::entity row = rowOfKey(rows, data.aim->key);
  const std::optional<std::size_t> slot = data.keys.find(data.aim->key);
  if (!row.is_valid() || !slot || !place.scroller.is_valid()) {
    data.aim.reset();
    return;
  }
  const flecs::entity shown = focusOfRow(widget, row);
  if (shown.has<ScrollIntoView>()) {
    return;  // the next frame begins it
  }
  const ScrollState& state = place.scroller.get<ScrollState>();
  const bool there = data.varied->willShow(place, *slot);
  if (!there) {
    scrollIntoView(shown);
  }
  if (!state.animating && !data.varied->settling()) {
    data.aim.reset();
    return;
  }
  data.aim->destination = there ? std::optional{state.destination().y} : std::nullopt;
}

// Whether the user, or code, scrolls elsewhere than to the aim. (Layout takes a destination back
// that is past the end.)
bool leavesAim(const ScrollAim& aim, const RowsPlace& place) {
  if (!aim.destination || !place.scroller.is_valid()) {
    return false;
  }
  const ScrollState& state = place.scroller.get<ScrollState>();
  const float now = state.destination().y;
  return now != *aim.destination && !(now < *aim.destination && now >= state.maxOffset().y - 0.5F);
}

// Rows of different heights: brings the heights known up to date and scrolls along. Returns what is
// in view; `resized`: rows or spacers have to be told other heights.
RowsInView followHeights(flecs::entity widget, flecs::entity container, ListItems& items, ListData& data, const ExistingRows& existing,
                         const RowSizing& sizing, bool changed, bool& resized) {
  VariedRows& rows = *data.varied;
  RowsPlace place = placeOfRows(container, existing.first);
  rows.begin(place);
  if (const LayoutContainer* layout = container.try_get<LayoutContainer>(); layout != nullptr && layout->gap != rows.offsets().gap()) {
    rows.setGap(layout->gap);
    resized = true;
  }
  if (data.aim && leavesAim(*data.aim, place)) {
    data.aim.reset();
  }
  const std::vector<MeasuredRow> laidOut = rows.given() || !place.scroller.is_valid() ? std::vector<MeasuredRow>{} : measuredRows(existing.rows, data);
  if (std::exchange(data.rekeyed, false)) {
    rows.setItems(data.keys, rows.given() ? items.heights() : std::vector<float>{});
    resized = true;
  } else if (rows.given() && (changed || items.heightsChanged())) {
    resized = rows.give(place, items.heights()) || resized;
  }
  if (!rows.given() && place.scroller.is_valid()) {
    if (measuredOtherwise(widget, container, data) || sizing.restyled) {
      rows.restyle();
      // Rows that are wrapped for another width have their new heights at once: a transition would
      // show the text of one over the next, and the column under the pointer lag behind.
      keepLayoutPlaces(container, place.scroller);
    }
    if (!sizing.restyled) {
      resized = rows.measure(place, laidOut, sizing.height) || resized;
    }
    if (rows.settling()) {
      requestFrame(widget.world());  // this one may have no more rounds of layout left
    }
  }
  if (const RestoredRowPlace* restored = widget.try_get<RestoredRowPlace>()) {
    const bool scrolled = place.scroller.is_valid() && place.scroller.get<ScrollState>().offset.y != 0.0F;
    if (rows.given() || scrolled || rows.scrollTo(place, data.keys, restored->place)) {
      widget.remove<RestoredRowPlace>();
    }
  }
  if (data.aim) {
    followAim(widget, data, existing.rows, place);
  }
  const RowsInView view = rows.view(place);
  rows.remember(place);
  return view;
}

// Takes over what the selection is now. Whether it differs; `goTo`: gets a new current item.
bool followSelection(const ItemSelection& selection, ListData& data, std::optional<std::uint64_t>& goTo) {
  if (selection == data.selection) {
    return false;
  }
  if (const std::optional<std::uint64_t> current = currentItem(selection); current != currentItem(data.selection)) {
    goTo = current;
    data.currentSlot.reset();  // the old one's
  }
  data.selection = selection;
  data.chosen = selection.keys;
  std::ranges::sort(data.chosen);
  return true;
}

// The current item is gone from the list: the one in its place is current now.
void replaceCurrent(ItemSelection& selection, ListData& data) {
  const std::optional<std::uint64_t> current = currentItem(data.selection);
  const std::optional<std::size_t> slot = current ? data.keys.find(*current) : std::nullopt;
  if (!slot && current && data.currentSlot && data.keys.size() > 0) {
    data.currentSlot = std::min(*data.currentSlot, data.keys.size() - 1);
    data.selection.current = data.keys[*data.currentSlot];
    selection.current = data.selection.current;
    return;
  }
  if (slot) {
    data.currentSlot = slot;
  }
}

// One Tab stop: the current item's row, else the first one shown whole. The focus of a row
// that is gone goes there too. (With a cell cursor dressCells() tells the row's cells.)
void placeTabStop(flecs::entity widget, ListData& data, const std::vector<flecs::entity>& rows, bool focusLost) {
  const flecs::world world = widget.world();
  const std::optional<std::uint64_t> current = currentItem(data.selection);
  const std::size_t slot = (current ? data.keys.find(*current) : std::nullopt).value_or(data.view.first);
  flecs::entity stop;
  for (const flecs::entity row : rows) {
    if (row.get<ListRow>().index == slot) {
      stop = row;
    }
  }
  if (!stop.is_valid() && !rows.empty()) {
    stop = rows.front();
  }
  for (const flecs::entity row : rows) {
    if (!data.cursor) {
      setTag(row, world.id<OutOfTabOrder>(), row != stop);
    }
  }
  data.stop = stop;
  if (data.cursor) {
    dressCells(widget, rows, stop);  // new ones take the focus from here on
  }
  if (focusLost && stop.is_valid()) {
    requestFocus(world, focusOfRow(widget, stop));
  }
}

// Whether a focus stands for the row it is in, as the row can be selected or has a cell cursor: it
// goes with the current item.
bool standsForRow(flecs::entity widget, const FocusInRow& focus) {
  const ItemSelection* selection = selectionOf(widget);
  const bool selects = selection != nullptr && selection->mode != SelectionMode::None;
  if (!hasCellCursor(widget) && !hasEditableCells(widget)) {
    return focus.place == 0 && focus.row.has<Focusable>() && selects;
  }
  std::vector<flecs::entity> inRow;
  collectFocusable(focus.row, inRow);
  if (focus.place >= inRow.size()) {
    return false;
  }
  const flecs::entity focused = inRow[focus.place];
  return hasCellCursor(widget) ? cellAround(focused) == focused || isCellEditor(focused) : selects && (focused == focus.row || isCellEditor(focused));
}

// The focus is in the row of an item that is gone from the list: the item after it (in `before`,
// the keys until now) that is still there takes it, else the one before it. Items out of view
// count too: they get a row for it.
std::optional<FocusHandedOn> handFocusOn(flecs::entity widget, flecs::entity container, const ItemKeys& before, const ItemKeys& now) {
  const std::optional<FocusInRow> focus = focusInRows(container);
  if (!focus || !focus->row.has<ListRow>()) {
    return std::nullopt;
  }
  const flecs::entity row = focus->row;
  const ItemId gone{.key = row.get<ListRow>().key, .nth = row.get<ListRowParts>().nth};
  if (now.find(gone) || standsForRow(widget, *focus)) {
    return std::nullopt;
  }
  const std::optional<std::size_t> slot = before.find(gone);
  if (!slot) {
    return std::nullopt;
  }
  const auto stays = [&](std::size_t s) { return now.find(before.idAt(s)).has_value(); };
  for (std::size_t s = *slot + 1; s < before.size(); ++s) {
    if (stays(s)) {
      return FocusHandedOn{.item = before.idAt(s), .place = focus->place};
    }
  }
  for (std::size_t s = *slot; s-- > 0;) {
    if (stays(s)) {
      return FocusHandedOn{.item = before.idAt(s), .place = focus->place};
    }
  }
  return std::nullopt;
}

// Exactly this height, however much its content needs: the rows after it stand by it.
void giveHeight(flecs::entity row, float height) {
  const LayoutItem* item = row.try_get<LayoutItem>();
  if (item == nullptr || item->height != SizeRule::fixed(height) || item->minSize.y != height) {
    LayoutItem& own = row.ensure<LayoutItem>();
    own.height = SizeRule::fixed(height);
    own.minSize.y = height;
    row.modified<LayoutItem>();
    markLayoutDirty(row);
  }
}

// The rows for `data.view`: made, kept or deleted. Returns them in order.
std::vector<flecs::entity> buildRows(flecs::entity container, ListItems& items, ListData& data, const KeyedRows<ItemId>& existing,
                                     const std::optional<FocusHandedOn>& handedOn, bool& focusLost) {
  const flecs::world world = container.world();
  const LayoutContainer* layout = container.try_get<LayoutContainer>();
  RowsWanted<ItemId> wanted{.count = data.keys.size(), .slots = data.view.slots, .rowHeight = data.rowHeight, .gap = layout != nullptr ? layout->gap : 0.0F, .reuse = RowReuse::Never};
  wanted.slotOf = [&data](const ItemId& id) { return data.keys.find(id); };
  if (data.varied) {
    wanted.heightOf = [&rows = data.varied->offsets()](std::size_t first, std::size_t end) {
      return static_cast<float>(rows.top(end) - rows.top(first)) - rows.gap();
    };
  }
  const bool selectable = data.selection.mode != SelectionMode::None;
  const bool current = selectable || data.cursor;
  const flecs::entity widget = widgetOfRows(container);
  const bool edited = hasEditableCells(widget);
  for (const std::optional<std::uint64_t>& key : {current ? currentItem(data.selection) : std::nullopt, data.focus, data.reveal, data.aim ? std::optional{data.aim->key} : std::nullopt, editedItem(widget)}) {
    if (key) {
      wanted.keep.push_back({.key = *key, .nth = 0});
    }
  }
  if (handedOn) {
    wanted.keep.push_back(handedOn->item);
  }
  // What is pressed in a row (a slider's knob, a dragged row) must last until it is let go.
  if (const flecs::entity pressed = childWith(container, world.id<Pressed>()); pressed.is_valid() && pressed.has<ListRow>()) {
    wanted.keep.push_back({.key = pressed.get<ListRow>().key, .nth = pressed.get<ListRowParts>().nth});
  }
  std::vector<flecs::entity> stale;  // their bindings have to run
  const VirtualRows made = buildVirtualRows(
      container, wanted, existing, [&](std::size_t slot) { return data.keys.idAt(slot); },
      [&](std::size_t slot) {
        flecs::entity row = items.makeRow(container, slot);
        if (!alive(row)) {  // no row for this item: its place stays empty
          row = world.entity().child_of(container).set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(data.varied ? data.varied->offsets().height(slot) : data.rowHeight)});
        }
        if (row.parent() != container) {
          row.child_of(container);
        }
        // The list's to make, not to be copied with it, saved in a template or moved elsewhere.
        row.add<WidgetPart>().set<ListRowParts>({});
        stale.push_back(row);
        return row;
      },
      [&](flecs::entity row, std::size_t slot) {
        const ItemId id = data.keys.idAt(slot);
        if (const ListRow* shown = row.try_get<ListRow>(); shown == nullptr || shown->key != id.key || shown->index != slot) {
          row.set<ListRow>({.key = id.key, .index = slot});
        }
        if (row.get<ListRowParts>().nth != id.nth) {
          row.ensure<ListRowParts>().nth = id.nth;
        }
        if (data.fixedHeight && (!row.has<LayoutItem>() || row.get<LayoutItem>().height != SizeRule::fixed(data.rowHeight))) {
          row.ensure<LayoutItem>().height = SizeRule::fixed(data.rowHeight);
          row.modified<LayoutItem>();
          markLayoutDirty(row);
        }
        if (data.heights == RowHeightKind::Given) {
          giveHeight(row, data.varied->offsets().height(slot));
        }
        if (items.showItem(row, slot) && (stale.empty() || stale.back() != row)) {
          stale.push_back(row);
        }
        setSelectable(row, selectable, data.cursor, edited);
        if (selectable) {
          const bool selected = std::ranges::binary_search(data.chosen, id.key);
          setTag(row, world.id<RowSelected>(), selected);
          colorTint(row.get<ListRowParts>().tint, data.tint, selected);
        }
      });
  for (const flecs::entity row : made.removed) {
    items.forget(row);
  }
  focusLost = made.focusLost;
  placeVirtualRows(container, made);
  for (const flecs::entity row : stale) {
    runBindingsIn(row);
    if (row.has<LayoutRect>()) {   // (a new one is laid out in any case)
      detectLayoutChangesIn(row);  // in this frame: its height may be another one
    }
  }
  return made.rows;
}

}  // namespace

namespace detail {

void setTag(flecs::entity e, flecs::id_t tag, bool wanted) {
  if (wanted != e.has(tag)) {
    wanted ? e.add(tag) : e.remove(tag);
  }
}

bool holdsControls(flecs::entity row) {
  bool found = false;
  row.children([&](flecs::entity child) {
    found = found || child.has<Focusable>() || child.has<Interactive>() || holdsControls(child);
  });
  return found;
}

bool textStartsWithTyped(std::string_view text, std::string_view typed) { return startsWithLower(text, typed); }

void goToTyped(flecs::entity list, TextInput& input) {
  const std::shared_ptr<ListData> data = dataOf(list);
  const ItemSelection* selection = data != nullptr ? selectionOf(list) : nullptr;
  const std::shared_ptr<ListItems> items = data != nullptr ? list.get<ListSource>().items : nullptr;
  if (selection == nullptr || selection->mode == SelectionMode::None || items == nullptr || !items->hasText() ||
      input.codepoint == U' ') {  // Space selects (KeyInput)
    return;
  }
  flecs::entity focused;
  const flecs::entity focusedRow = childWith(list, list.world().id<Focused>(), &focused);
  if (focused.is_valid() && focused.has<AcceptsText>()) {
    return;  // typing in a row
  }
  const bool more = typeForSearch(data->search, data->lastTyped, input.codepoint, widgetSeconds(list.world()));
  input.handled = true;
  if (data->version != items->version()) {
    return;  // changed in this frame: the keys are still the old ones
  }
  const std::optional<std::size_t> found =
      findTyped(data->keys.size(), keyboardSlot(*selection, *data, focusedRow), more,
                [&](std::size_t slot) { return items->textStartsWith(slot, data->search); });
  if (found) {
    selectByUser(list, *data, data->keys[*found], {});
  }
}

std::vector<flecs::entity> listRowsOf(flecs::entity widget) { return existingRows(containerOf(widget)).rows; }

std::size_t listItemCount(flecs::entity widget) {
  const std::shared_ptr<ListData> data = dataOf(widget);
  return data != nullptr ? data->keys.size() : 0;
}

void ListItems::ended() {
  if (alive(list_) && list_.has<ListSource>() && list_.get<ListSource>().items.get() == this) {
    showItems(list_, nullptr);
  }
}

void showItems(flecs::entity widget, std::shared_ptr<ListItems> items) {
  // The rows of what it showed go with it.
  std::vector<flecs::entity> old;
  containerOf(widget).children([&](flecs::entity child) {
    if (child.has<ListRow>() || child.has<RowSpacer>()) {
      old.push_back(child);
    }
  });
  for (const flecs::entity row : old) {
    row.destruct();
  }
  if (const ListSource* before = widget.try_get<ListSource>(); before != nullptr && before->items != nullptr && items != nullptr) {
    if (Bindings* bound = widget.try_get_mut<Bindings>()) {
      std::erase(bound->list, before->items);
    }
  }
  widget.set<ListState>({std::make_shared<ListData>()});
  widget.set<ListSource>({items});
  if (items != nullptr) {
    addBinding(widget, std::move(items));
  }
}

flecs::entity listTabStop(flecs::entity widget) {
  const std::shared_ptr<ListData> data = dataOf(widget);
  return data != nullptr && alive(data->stop) ? data->stop : flecs::entity{};
}

void goToItem(flecs::entity widget, std::uint64_t key) {
  const std::shared_ptr<ListData> data = dataOf(widget);
  ItemSelection* selection = data != nullptr ? selectionOf(widget) : nullptr;
  if (selection == nullptr) {
    return;
  }
  selection->current = key;
  data->focus = key;
  markSelectionChanged(widget);
  requestFrame(widget.world());
}

// The keys as the items are now, if they changed in this frame; the next update looks at all of it.
void followKeys(flecs::entity widget, ListData& data) {
  const ListSource* source = widget.try_get<ListSource>();
  if (source != nullptr && source->items != nullptr && data.version != source->items->version()) {
    data.rekeyed = data.keys.set(source->items->keysNow()) || data.rekeyed;
  }
}

void selectItemByUser(flecs::entity widget, std::uint64_t key) {
  if (const std::shared_ptr<ListData> data = dataOf(widget)) {
    followKeys(widget, *data);
    selectByUser(widget, *data, key, {});
    requestFrame(widget.world());
  }
}

std::optional<std::uint64_t> itemBeside(flecs::entity widget, std::uint64_t key, int step) {
  const std::shared_ptr<ListData> data = dataOf(widget);
  const std::optional<std::size_t> at = data != nullptr ? data->keys.find(key) : std::nullopt;
  if (!at) {
    return std::nullopt;
  }
  const auto to = static_cast<std::ptrdiff_t>(*at) + step;
  return to >= 0 && std::cmp_less(to, data->keys.size()) ? std::optional{data->keys[static_cast<std::size_t>(to)]} : std::nullopt;
}

std::optional<std::size_t> itemPlace(flecs::entity widget, std::uint64_t key) {
  const std::shared_ptr<ListData> data = dataOf(widget);
  if (data == nullptr) {
    return std::nullopt;
  }
  followKeys(widget, *data);
  return data->keys.find(key);
}

void renameItem(flecs::entity widget, std::uint64_t from, std::uint64_t to) {
  ItemSelection* selection = selectionOf(widget);
  if (selection == nullptr) {
    return;
  }
  std::ranges::replace(selection->keys, from, to);
  for (std::optional<std::uint64_t>* key : {&selection->current, &selection->anchor}) {
    if (*key == from) {
      *key = to;
    }
  }
  markSelectionChanged(widget);
}

void registerListRows(const flecs::world& world) {
  world.component<ListRow>();
  world.component<RowSelected>();
  world.component<ListSelectionChanged>();
  world.component<ListActivated>();
  world.component<ListSource>();
  world.component<ListState>();
  world.component<ListRowsIn>();
  world.component<RestoredRowPlace>();
  world.component<ListRowParts>();
  world.component<ListRowTint>();
}

void setUpListRows(flecs::entity widget, flecs::entity container) {
  if (container != widget) {
    widget.set<ListRowsIn>({container});
  }
  container.add(flecs::OrderedChildren);  // else placing the first rows adds it
  container.observe<KeyInput>([](flecs::entity self, KeyInput& input) { onRowsKey(self, input); });
}

std::optional<RowPlace> rowsScrolledTo(flecs::entity widget) {
  const std::shared_ptr<ListData> data = dataOf(widget);
  if (data == nullptr || data->heights != RowHeightKind::Fitted) {
    return std::nullopt;
  }
  const flecs::entity container = containerOf(widget);
  return data->varied->scrolledTo(placeOfRows(container, existingRows(container).first), data->keys);
}

bool rowsFitContent(flecs::entity widget) {
  const std::shared_ptr<ListData> data = dataOf(widget);
  return data != nullptr && data->heights == RowHeightKind::Fitted;
}

bool rowsScrollPending(flecs::entity widget) { return widget.has<RestoredRowPlace>(); }

void scrollRowsTo(flecs::entity widget, const RowPlace& place) { widget.set<RestoredRowPlace>({place}); }

bool updateListRows(flecs::entity widget, const RowSizing& sizing) {
  const ListSource* source = widget.try_get<ListSource>();
  if (source == nullptr || source->items == nullptr || selectionOf(widget) == nullptr) {
    return false;
  }
  // Both outlive what rows do while they are made.
  const std::shared_ptr<ListItems> items = source->items;
  const std::shared_ptr<ListData> data = dataOf(widget);
  const flecs::entity container = containerOf(widget);
  const flecs::world world = widget.world();
  items->writeBack();  // before rows go

  if (const RowHeightKind kind = heightKind(*items, sizing); kind != data->heights) {
    changeHeightKind(container, *items, *data, kind);
  }
  const bool changed = data->items != items.get() || data->version != items->version();
  std::optional<FocusHandedOn> handedOn;
  if (changed) {
    data->items = items.get();
    data->version = items->version();
    std::vector<std::uint64_t> keys = items->takeKeys();
    if (widget.has<FocusMovesToNextRow>() && !std::ranges::equal(keys, data->keys.all())) {
      const ItemKeys before = std::exchange(data->keys, ItemKeys{});
      data->keys.set(std::move(keys));
      data->rekeyed = true;
      handedOn = handFocusOn(widget, container, before, data->keys);
    } else {
      data->rekeyed = data->keys.set(std::move(keys)) || data->rekeyed;
    }
  }
  std::optional<std::uint64_t> goTo;  // set from code
  const bool selected = followSelection(*selectionOf(widget), *data, goTo);
  if (changed || selected) {
    replaceCurrent(*selectionOf(widget), *data);
  }
  const bool selectable = data->selection.mode != SelectionMode::None;
  const bool cursor = hasCellCursor(widget);
  const bool restyled = std::exchange(data->cursor, cursor) != cursor;
  const bool hasKeys = selectable || cursor;
  if (restyled) {
    container.remove<TakesScrollKeys>();
  }
  if (hasKeys != container.has<TakesScrollKeys>()) {
    hasKeys ? container.set<TakesScrollKeys>({.leftRight = cursor}) : container.remove<TakesScrollKeys>();
  }
  if (hasKeys && goTo && !staysWhereScrolled(widget, container, *goTo) && !data->focus) {
    data->reveal = goTo;
  }

  const ExistingRows existing = existingRows(container);
  data->fixedHeight = !data->varied && sizing.height > 0.0F;
  const float height = data->varied        ? 0.0F
                       : data->fixedHeight ? sizing.height
                                           : heightOf(existing.rows, data->rowHeight);
  bool resized = false;
  const RowsInView view = data->varied ? followHeights(widget, container, *items, *data, existing, sizing, changed, resized)
                                       : rowsInView(container, existing.first, height);
  const glm::vec4 tint = themeOf(world)[ThemeColor::Selection];
  if (selectable) {
    fitTints(existing.rows);
  }
  if (!changed && !selected && !restyled && !resized && !data->focus && !data->reveal && view == data->view && height == data->rowHeight &&
      tint == data->tint && existing.rows.size() == data->rows) {
    return false;
  }
  PLUM_ZONE_SCOPED_N("List rows");
  data->view = view;
  data->rowHeight = height;
  data->tint = tint;
  bool focusLost = false;
  const std::vector<flecs::entity> rows = buildRows(container, *items, *data, existing.keyed, handedOn, focusLost);
  data->rows = rows.size();
  data->stop = {};
  if (hasKeys) {
    placeTabStop(widget, *data, rows, focusLost);
  }
  if (handedOn) {
    const auto next = std::ranges::find_if(rows, [&](flecs::entity row) {
      return ItemId{.key = row.get<ListRow>().key, .nth = row.get<ListRowParts>().nth} == handedOn->item;
    });
    if (next != rows.end() && requestFocusInRow(*next, handedOn->place).is_valid()) {
      scrollIntoView(*next);
    }
  }
  // Asked for once: an item that is not in the list is not gone to later.
  const flecs::entity toFocus = rowOfKey(rows, std::exchange(data->focus, std::nullopt));
  const flecs::entity toReveal = rowOfKey(rows, std::exchange(data->reveal, std::nullopt));
  if (toFocus.is_valid()) {
    requestFocus(world, focusOfRow(widget, toFocus));
    scrollIntoView(focusOfRow(widget, toFocus));  // a frame before the focus would do it
  }
  if (toReveal.is_valid()) {
    scrollIntoView(focusOfRow(widget, toReveal));
  }
  if (const flecs::entity to = toFocus.is_valid() ? toFocus : toReveal; to.is_valid() && data->heights == RowHeightKind::Fitted) {
    data->aim = ScrollAim{.key = to.get<ListRow>().key, .destination = std::nullopt};
  }
  return true;
}

}  // namespace detail

void scrollToItem(flecs::entity list, std::uint64_t key) {
  if (const std::shared_ptr<ListData> data = dataOf(list)) {
    data->reveal = key;
    markSelectionChanged(list);  // the widgets run again
    requestFrame(list.world());
  }
}

flecs::entity listRow(flecs::entity list, std::uint64_t key) {
  return alive(list) ? rowOfKey(listRowsOf(list), key) : flecs::entity{};
}

}  // namespace plum
