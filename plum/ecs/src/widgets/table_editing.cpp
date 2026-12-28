// SPDX-License-Identifier: MPL-2.0
// Editing in the cells of tables (table_editing.hpp).
#include "table_editing.hpp"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "key_fallbacks.hpp"
#include "list_rows.hpp"
#include "table_cells.hpp"
#include "table_columns.hpp"
#include "widget_parts.hpp"

#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/table_view.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/text/utf8.hpp"

namespace plum::detail {
namespace {

constexpr float kNoteWidth = 280.0F;  // longer reasons wrap
constexpr float kNoteGap = 4.0F;      // between the cell and the reason

// Which cell is edited, and what the table made for it.
struct CellEdit {
  TableCell at;
  // Typed before there is a field (the character that started it, others in the same frame).
  bool typed{false};
  std::string text{};
  std::string shown{};  // the cell's text when the field was made
  std::string error{};  // why the text was not taken
  flecs::entity cell{};
  flecs::entity field{};
  flecs::entity note{};  // shows `error`
  glm::vec4 padding{0.0F};  // the cell's own; the field has the whole cell
};
struct TableEdits {
  std::optional<CellEdit> now;
  std::vector<CellEdit> done;  // their parts go in the next step
};

// On a table with editable columns, by the columns' numbers. The edits are behind a pointer: making
// parts moves components.
struct EditableColumns {
  std::vector<bool> columns;
  std::shared_ptr<TableEdits> edits;
};
// On the cells of such a column.
struct CellValuePart {
  std::shared_ptr<CellValue> value;
};
// On the field in a cell.
struct CellEditor {
  flecs::entity table{};
};
// World singleton: the table in which a cell is to be edited that has no field yet, so that what is
// typed meanwhile is not lost.
struct OpeningCell {
  flecs::entity table{};
};

std::shared_ptr<TableEdits> editsOf(flecs::entity table) {
  const EditableColumns* editable = alive(table) ? table.try_get<EditableColumns>() : nullptr;
  return editable != nullptr ? editable->edits : nullptr;
}

bool isEditableColumn(flecs::entity table, int column) {
  const EditableColumns* editable = alive(table) ? table.try_get<EditableColumns>() : nullptr;
  const TableView* view = editable != nullptr ? table.try_get<TableView>() : nullptr;
  return view != nullptr && itemAt(view->columns, column) != nullptr && std::cmp_less(column, editable->columns.size()) &&
         editable->columns[static_cast<std::size_t>(column)];
}

flecs::entity realOne(flecs::entity e) { return flecs::entity{e.world().get_world(), e.id()}; }

// The widgets run again in this frame, and there is a next one for the focus.
void updateSoon(flecs::entity table) {
  table.world().get_world().ensure<WidgetsChanged>().pending = true;
  requestFrame(table.world());
}

void finish(flecs::entity table, TableEdits& edits) {
  edits.done.push_back(std::move(*edits.now));
  edits.now.reset();
  if (OpeningCell& opening = table.world().get_world().ensure<OpeningCell>(); opening.table == table) {
    opening.table = {};
  }
  updateSoon(table);
}

// What the user typed goes into the item, unless it is what was there. False: the program did not
// take it, the cell is still edited.
bool commit(flecs::entity table, TableEdits& edits) {
  CellEdit& edit = *edits.now;
  const flecs::entity cell = alive(edit.cell) ? edit.cell : tableCell(table, edit.at.key, edit.at.column);
  if (!cell.is_valid() || !cell.has<CellValuePart>()) {
    finish(table, edits);  // its item is gone
    return true;
  }
  const std::shared_ptr<CellValue> value = cell.get<CellValuePart>().value;
  const bool made = alive(edit.field);
  const std::string text = made ? edit.field.get<TextField>().text : edit.text;
  if (made ? text == edit.shown : !edit.typed || text == value->text()) {
    finish(table, edits);
    return true;
  }
  const auto [before, index] = cell.parent().get<ListRow>();
  const std::shared_ptr<ListItems> items = table.get<ListSource>().items;
  std::string error;
  const std::optional<std::uint64_t> key = items->changeItem(cell.parent(), [&] { error = value->take(text); });
  if (!error.empty()) {
    edit.error = std::move(error);
    updateSoon(table);
    return false;
  }
  const int column = edit.at.column;
  finish(table, edits);
  if (key) {
    if (*key != before) {
      renameItem(table, before, *key);
    }
    table.emit<TableCellEdited>({.key = *key, .index = index, .column = column});
  }
  return true;
}

// The keyboard goes on at a cell: the cursor there, or the focus on its row. Another row is selected,
// as by an arrow key.
void goOnAt(flecs::entity table, TableCell from, TableCell to) {
  TableView* view = alive(table) ? table.try_get_mut<TableView>() : nullptr;
  if (view == nullptr) {
    return;  // a handler ended it
  }
  const std::optional<TableCell> before = tableCursor(table);
  if (view->cellCursor) {
    view->cursorColumn = to.column;
  } else if (view->selection.mode == SelectionMode::None) {  // nothing of it takes the focus
    requestFocus(table.world(), {});
    scrollToItem(table, to.key);
    return;
  }
  if (from.key != to.key) {
    selectItemByUser(table, to.key);
  } else {
    goToItem(table, to.key);
  }
  tellCursor(table, before, itemPlace(table, to.key).value_or(0));
}

// The next cell that is edited after `from`, or before it, along the rows; nullopt at the end.
std::optional<TableCell> editableBeside(flecs::entity table, TableCell from, bool backwards) {
  const TableView& view = table.get<TableView>();
  std::vector<int> columns = shownColumns(view.columns.size(), view.order);
  std::erase_if(columns, [&](int c) { return c != from.column && !isEditableColumn(table, c); });
  const auto at = std::ranges::find(columns, from.column);
  if (at == columns.end()) {
    return std::nullopt;
  }
  if (backwards ? at != columns.begin() : at + 1 != columns.end()) {
    return TableCell{from.key, backwards ? *(at - 1) : *(at + 1)};
  }
  const std::optional<std::uint64_t> row = itemBeside(table, from.key, backwards ? -1 : 1);
  return row ? std::optional{TableCell{*row, backwards ? columns.back() : columns.front()}} : std::nullopt;
}

// Tab, Enter and Escape in a cell that is edited. Whether the key is one of them.
bool useEditorKey(flecs::entity table, TableEdits& edits, const KeyEvent& key) {
  const KeyModifiers& held = key.modifiers;
  if ((key.key != Key::Tab && key.key != Key::Enter && key.key != Key::Escape) || held.control || held.alt || held.super) {
    return false;
  }
  if (key.key != Key::Tab && key.action == KeyAction::Repeat) {
    return true;
  }
  TableCell from = edits.now->at;
  const flecs::entity cell = alive(edits.now->cell) ? edits.now->cell : tableCell(table, from.key, from.column);
  if (!cell.is_valid()) {
    return true;  // its row comes with this frame
  }
  if (key.key == Key::Escape) {
    finish(table, edits);
    goOnAt(table, from, from);
    return true;
  }
  // By the order there is now: what is committed may sort the rows anew.
  TableCell to = from;
  if (key.key == Key::Enter) {
    to.key = itemBeside(table, from.key, held.shift ? -1 : 1).value_or(from.key);
  }
  const std::optional<TableCell> next = key.key == Key::Tab ? editableBeside(table, from, held.shift) : std::nullopt;
  if (!commit(table, edits) || !alive(table)) {
    return true;
  }
  if (next) {
    to = *next;
  }
  // The item may have another key now, if that was edited.
  if (const flecs::entity row = alive(cell) ? cell.parent() : flecs::entity{}; to.key == from.key && alive(row)) {
    from.key = to.key = table.get<ListSource>().items->keyOf(row).value_or(to.key);
  }
  goOnAt(table, from, to);
  if (next) {
    startEditing(table, to.key, to.column);
  }
  return true;
}

// What is typed into a cell without a field yet.
void typeAhead(CellEdit& edit, char32_t codepoint) {
  edit.typed = true;
  appendUtf8(edit.text, codepoint);
}

bool startsText(char32_t c) { return c > U' ' && c != 0x7F; }

// Sees the keys and characters before what has the focus does (addInputPreview()).
bool previewInput(ComingInput& input) {
  const flecs::entity focused = input.focused;
  const flecs::world world = input.root.world().get_world();
  const bool pressed = input.key != nullptr && input.key->action != KeyAction::Release;
  flecs::entity table;
  const OpeningCell* waiting = world.try_get<OpeningCell>();
  const bool opening = waiting != nullptr && alive(waiting->table) && !hiddenInTree(waiting->table) && isWithin(waiting->table, input.modal.is_valid() ? input.modal : input.root);
  if (opening) {
    table = waiting->table;
  } else if (alive(focused) && focused.has<CellEditor>()) {
    table = focused.get<CellEditor>().table;
  } else if (input.text == nullptr || !alive(focused) || !focused.has<CellValuePart>()) {
    return false;
  }
  if (!alive(table)) {  // a character for the cell under the cursor: it replaces the text
    table = tableOf(focused);
    if (!startsText(input.text->codepoint) || !startEditing(table, focused.parent().get<ListRow>().key, focused.get<TableCellPart>().column)) {
      return false;
    }
    emitUserAction(realOne(focused));
    typeAhead(*editsOf(table)->now, input.text->codepoint);
    return true;
  }
  const std::shared_ptr<TableEdits> edits = editsOf(table);
  if (edits == nullptr || (!pressed && input.text == nullptr)) {
    return false;
  }
  if (!edits->now || (!opening && edits->now->field != focused)) {
    // Its field goes with this frame: what is typed on is for where the cursor went.
    const std::optional<TableCell> cursor = tableCursor(table);
    if (input.text != nullptr && !edits->now && cursor && startsText(input.text->codepoint) && startEditing(table, cursor->key, cursor->column)) {
      typeAhead(*edits->now, input.text->codepoint);
    }
    return true;
  }
  if (input.text != nullptr) {
    if (opening) {
      typeAhead(*edits->now, input.text->codepoint);
    }
    return opening;
  }
  if (!opening && !focused.get<TextFieldState>().composition.empty()) {
    return input.key->key == Key::Tab;  // the keyboard is the input method's until it is done
  }
  if (input.key->action == KeyAction::Press && (input.key->key == Key::Tab || input.key->key == Key::Enter)) {
    emitUserAction(table);
  }
  return useEditorKey(table, *edits, *input.key) || opening;
}

// --- The field and the reason, in the table's step ---

void deleteParts(const CellEdit& edit) {
  for (const flecs::entity part : {edit.field, edit.note}) {
    if (alive(part)) {
      part.destruct();
    }
  }
  if (edit.field.id() != 0 && alive(edit.cell)) {
    if (const flecs::entity text = edit.cell.get<TableCellPart>().text; alive(text)) {
      setShown(text, true);
    }
    edit.cell.ensure<LayoutContainer>().padding = edit.padding;
    markLayoutDirty(edit.cell);
  }
}

// Its text stands where the cell's own does.
void makeField(flecs::entity table, CellEdit& edit) {
  const TableView& view = table.get<TableView>();
  const TableColumn& column = view.columns[static_cast<std::size_t>(edit.at.column)];
  const flecs::entity text = edit.cell.get<TableCellPart>().text;
  const float size = alive(text) ? text.get<TextVisual>().size : 0.0F;
  edit.shown = edit.cell.get<CellValuePart>().value->text();
  edit.padding = edit.cell.get<LayoutContainer>().padding;
  const TextField options{.text = edit.typed ? edit.text : edit.shown,
                          .textSize = size,
                          .padding = {edit.padding.x, edit.padding.y},
                          .align = textAlignOf(column.align)};
  const Accessible named{.name = column.title};
  if (alive(text)) {
    setShown(text, false);
  }
  edit.cell.ensure<LayoutContainer>().padding = glm::vec4{0.0F};
  markLayoutDirty(edit.cell);
  // As high as the cell, whatever a text field would like: the row must not change under it. (One as
  // high as its content would, without the text.)
  const LayoutRect* rect = view.fitRows ? edit.cell.try_get<LayoutRect>() : nullptr;
  const float height = rect != nullptr ? rect->size.y : 0.0F;
  edit.field = spawn(edit.cell, WidgetPart{}, CellEditor{table}, options, named,
                     LayoutItem{.width = SizeRule::grow(), .minSize = {0.0F, height}, .alignSelf = LayoutAlign::Stretch});
  ringInside(edit.field);
  if (!edit.typed) {
    edit.field.ensure<TextFieldState>().editor.selectAll();
  }
  onClick(edit.field, [](flecs::entity) {});  // no click on the row
  // The reason does not hold for another text.
  edit.field.observe<TextChanged>([table](flecs::entity self) {
    if (const std::shared_ptr<TableEdits> edits = editsOf(table); edits != nullptr && edits->now && edits->now->field == self && !edits->now->error.empty()) {
      edits->now->error.clear();
      updateSoon(table);
    }
  });
  edit.field.observe<FocusLost>([table](flecs::entity self) {
    if (const std::shared_ptr<TableEdits> edits = editsOf(table); edits != nullptr && edits->now && edits->now->field == self) {
      commit(table, *edits);
    }
  });
}

// The part of the cell that shows, in window pixels.
std::optional<ClipRect> shownPart(flecs::entity cell) {
  const LayoutRect* rect = cell.try_get<LayoutRect>();
  const WorldTransform2D* world = cell.try_get<WorldTransform2D>();
  if (rect == nullptr || world == nullptr) {
    return std::nullopt;
  }
  ClipRect bounds = transformedBounds(world->matrix, glm::vec2{0.0F}, rect->size);
  if (const std::optional<ClipRect> clip = visibleClip(cell)) {
    bounds = intersect(bounds, *clip);
  }
  return bounds.empty() ? std::nullopt : std::optional{bounds};
}

// Below the cell, over what is there: it says why the text was not taken.
void showNote(CellEdit& edit, const IRenderer& renderer) {
  const std::optional<ClipRect> bounds = edit.error.empty() ? std::nullopt : shownPart(edit.cell);
  if (edit.field.get<Accessible>().description != edit.error) {
    edit.field.ensure<Accessible>().description = edit.error;
    if (edit.error.empty()) {
      edit.field.remove<BorderVisual>();
    } else {
      edit.field.set<BorderVisual>({.width = 1.0F});
    }
    edit.field.ensure<Themed>().border = edit.error.empty() ? std::nullopt : std::optional{ThemeColor::Danger};
  }
  if (!bounds) {
    if (alive(edit.note)) {
      edit.note.destruct();
    }
    edit.note = {};
    return;
  }
  if (!alive(edit.note)) {
    edit.note = makePopup(edit.cell, std::nullopt);
    edit.note.set<Accessible>({.live = AccessLive::Polite});
    edit.note.ensure<LayoutContainer>().padding = {8, 4, 8, 5};
    edit.note.ensure<LayoutItem>().maxSize.x = kNoteWidth;
    styleCorners(edit.note, ThemeRadius::Control);
    const flecs::entity label = spawn(edit.note, WidgetPart{}, TextVisual{.size = themeOf(edit.note.world()).smallTextSize, .wrap = true});
    styleText(label, std::nullopt, ThemeColor::Danger);
  }
  edit.note.children([&](flecs::entity label) {
    if (label.has<TextVisual>()) {
      setLabel(label, edit.error);
    }
  });
  updateLayout(edit.note, glm::vec2{0.0F}, renderer);
  placePopup(edit.note, {bounds->min.x, bounds->max.y + kNoteGap}, {bounds->min.x, bounds->min.y - kNoteGap}, renderer);
}

}  // namespace

bool hasEditableCells(flecs::entity widget) { return widget.has<EditableColumns>(); }
bool isEditable(flecs::entity cell) { return cell.has<CellValuePart>(); }
bool isCellEditor(flecs::entity e) { return e.has<CellEditor>(); }

std::optional<std::uint64_t> editedItem(flecs::entity widget) {
  const std::shared_ptr<TableEdits> edits = editsOf(widget);
  return edits != nullptr && edits->now ? std::optional{edits->now->at.key} : std::nullopt;
}

bool startEditing(flecs::entity table, std::uint64_t key, int column) {
  if (!isEditableColumn(table, column)) {
    return false;
  }
  const std::shared_ptr<TableEdits> edits = editsOf(table);
  if (edits->now && edits->now->at == TableCell{key, column} && alive(edits->now->field)) {
    requestFocus(table.world(), edits->now->field);  // left with a text that was not taken
    requestFrame(table.world());
    return true;
  }
  if (edits->now) {
    finish(table, *edits);
  }
  edits->now = CellEdit{.at = {key, column}};
  table.world().get_world().ensure<OpeningCell>().table = realOne(table);
  updateSoon(table);
  return true;
}

bool startEditingRow(flecs::entity table, std::uint64_t key) {
  const TableView& view = table.get<TableView>();
  const std::vector<int> shown = shownColumns(view.columns.size(), view.order);
  const auto first = std::ranges::find_if(shown, [&](int c) { return isEditableColumn(table, c); });
  return first != shown.end() && startEditing(table, key, *first);
}

bool startEditingAt(flecs::entity table, flecs::entity row, glm::vec2 point) {
  const flecs::entity cell = hasEditableCells(table) ? cellAtPoint(row, point) : flecs::entity{};
  return cell.is_valid() && isEditable(cell) && startEditing(table, row.get<ListRow>().key, cell.get<TableCellPart>().column);
}

void updateEditing(flecs::entity table, const IRenderer& renderer) {
  const std::shared_ptr<TableEdits> edits = editsOf(table);
  if (edits == nullptr) {
    return;
  }
  for (const CellEdit& edit : std::exchange(edits->done, {})) {
    deleteParts(edit);
  }
  if (!edits->now) {
    return;
  }
  CellEdit& edit = *edits->now;
  const flecs::entity cell = tableCell(table, edit.at.key, edit.at.column);
  const bool gone = edit.field.id() != 0 && !alive(edit.field);  // with its row
  if (gone || !cell.is_valid() || !isEditableColumn(table, edit.at.column)) {
    finish(table, *edits);
    return;
  }
  if (!alive(edit.field) && table.get<TableView>().fitRows && !cell.has<LayoutRect>()) {
    requestFrame(table.world());
    return;  // its row was made just now: how high it is shows after the next layout
  }
  if (!alive(edit.field)) {
    edit.cell = cell;
    makeField(table, edit);
    table.world().get_world().ensure<OpeningCell>().table = {};
    requestFocus(table.world(), edit.field);
    requestFrame(table.world());
  }
  showNote(edit, renderer);
}

void setEditableColumns(flecs::entity table, std::vector<bool> columns) {
  if (editsOf(table) != nullptr) {  // of the rows before
    if (OpeningCell& opening = table.world().get_world().ensure<OpeningCell>(); opening.table == table) {
      opening.table = {};
    }
  }
  if (std::ranges::contains(columns, true)) {
    table.set<EditableColumns>({std::move(columns), std::make_shared<TableEdits>()});
  } else if (table.has<EditableColumns>()) {
    table.remove<EditableColumns>();
  }
}

void makeCellEditable(flecs::entity cell, std::shared_ptr<CellValue> value) { cell.set<CellValuePart>({std::move(value)}); }

void registerTableEditing(const flecs::world& world) {
  world.component<TableCellEdited>();
  world.component<EditableColumns>();
  world.component<CellValuePart>();
  world.component<CellEditor>();
  world.component<OpeningCell>();
  if (!world.has<OpeningCell>()) {
    world.set<OpeningCell>({});
  }
  addInputPreview(world, previewInput);
}

}  // namespace plum::detail

namespace plum {

void editTableCell(flecs::entity table, std::uint64_t key, int column) {
  if (!detail::startEditing(table, key, column)) {
    return;
  }
  TableView& view = table.ensure<TableView>();
  if (view.cellCursor) {
    view.cursorColumn = column;
  }
  if (view.cellCursor || view.selection.mode != SelectionMode::None) {
    detail::goToItem(table, key);
  } else {
    scrollToItem(table, key);
  }
}

}  // namespace plum
