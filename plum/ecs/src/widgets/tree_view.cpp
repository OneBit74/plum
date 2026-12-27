// SPDX-License-Identifier: MPL-2.0
// Tree view: rows for the visible items, kept per key; expand/collapse, selection, keyboard,
// moving items by dragging, by keys and for screen readers.
#include "widget_parts.hpp"
#include "../double_click.hpp"
#include "access_kinds.hpp"
#include "type_search.hpp"
#include "virtual_rows.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <span>
#include <unordered_set>
#include <utility>

#include "plum/core/profiling.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/selection.hpp"
#include "plum/ecs/theme.hpp"

namespace plum {

using namespace detail;  // the shared helpers and per-type steps (widget_parts.hpp)

namespace {

constexpr std::string_view kCollapsedArrow = "\xE2\x80\xBA";  // U+203A, as a submenu's arrow
constexpr std::string_view kExpandedArrow = "\xE2\x8C\x84";   // U+2304, as a dropdown's arrow
constexpr float kRowPadding = 2.0F;
constexpr float kRowLeft = 4.0F;
constexpr float kDragStart = 4.0F;   // pixels the pointer moves before a press drags its row
constexpr float kOpenAfter = 0.7F;   // seconds a dragged item is held over a collapsed one until that opens
constexpr float kDropLine = 2.0F;    // thickness of the line between rows that a drop goes to

// A row's parts and what they show now (so updates touch only what changed).
struct TreeRowParts {
  flecs::entity arrow;
  flecs::entity label;
  flecs::entity icon{};  // made when needed
  int shownIcon{-1};
  int depth{-1};
  bool selected{false};
  std::optional<ThemeColor> color{};  // the label's, as TreeItem::color
};

// What the rows were last built from: unchanged trees skip the rebuild.
struct TreeViewSeen {
  std::vector<TreeItem> items;
  std::vector<std::uint64_t> expanded;
  std::optional<std::uint64_t> selected;
  ItemSelection selection;
  std::vector<TreeIcon> icons;
  glm::vec4 iconColor{0.0F};      // the theme's, for icons without their own
  glm::vec4 selectedColor{0.0F};  // ... for the selected row's icon
  float size{0.0F};
  float indent{0.0F};
  std::size_t rows{0};
  SlotRange slots{};
  float rowHeight{0.0F};  // measured from a laid-out row; 0: not yet
};

float treeTextSize(const flecs::entity tree, float size) {
  return size > 0.0F ? size : themeOf(tree.world()).textSize;
}

bool hasChildrenAt(const std::vector<TreeItem>& items, std::size_t i) {
  return items[i].hasChildren || (i + 1 < items.size() && items[i + 1].depth > items[i].depth);
}

// Indices of the shown items: top-level ones and those whose ancestors are all expanded.
std::vector<std::size_t> visibleItems(const TreeView& tree) {
  const std::unordered_set<std::uint64_t> expanded(tree.expanded.begin(), tree.expanded.end());
  std::vector<std::size_t> shown;
  int hideBelow = -1;  // items deeper than this are inside a collapsed item
  for (std::size_t i = 0; i < tree.items.size(); ++i) {
    const TreeItem& item = tree.items[i];
    if (hideBelow >= 0 && item.depth > hideBelow) {
      continue;
    }
    hideBelow = -1;
    shown.push_back(i);
    if (hasChildrenAt(tree.items, i) && !expanded.contains(item.key)) {
      hideBelow = item.depth;
    }
  }
  return shown;
}

std::optional<std::size_t> indexOf(const TreeView& tree, std::uint64_t key) {
  for (std::size_t i = 0; i < tree.items.size(); ++i) {
    if (tree.items[i].key == key) {
      return i;
    }
  }
  return std::nullopt;
}

// The item `i` is nested in.
std::optional<std::size_t> parentOf(const std::vector<TreeItem>& items, std::size_t i) {
  for (std::size_t j = i; j-- > 0;) {
    if (items[j].depth < items[i].depth) {
      return j;
    }
  }
  return std::nullopt;
}

bool isInside(const std::vector<TreeItem>& items, std::size_t item, std::size_t ancestor) {
  for (std::optional<std::size_t> p = parentOf(items, item); p; p = parentOf(items, *p)) {
    if (*p == ancestor) {
      return true;
    }
  }
  return false;
}

// The end of item `i` with its subtree (the items after it that are deeper).
std::size_t subtreeEnd(const std::vector<TreeItem>& items, std::size_t i) {
  std::size_t end = i + 1;
  while (end < items.size() && items[end].depth > items[i].depth) {
    ++end;
  }
  return end;
}

// The keys of the shown items, in order.
std::vector<std::uint64_t> shownKeys(const TreeView& tree) {
  std::vector<std::uint64_t> keys;
  for (const std::size_t i : visibleItems(tree)) {
    keys.push_back(tree.items[i].key);
  }
  return keys;
}

// --- Several chosen items (TreeView::selection) ---

bool choosesSeveral(const TreeView& tree) { return tree.selection.mode == SelectionMode::Multiple; }

// Those of `keys` that are items, as they are listed, without those inside another of them.
std::vector<std::uint64_t> outermost(const std::vector<TreeItem>& items, std::span<const std::uint64_t> keys) {
  const std::unordered_set<std::uint64_t> wanted(keys.begin(), keys.end());
  std::vector<std::uint64_t> found;
  for (std::size_t i = 0; i < items.size();) {
    if (wanted.contains(items[i].key)) {
      found.push_back(items[i].key);
      i = subtreeEnd(items, i);
    } else {
      ++i;
    }
  }
  return found;
}

// What moves when the user moves `key`: all chosen items when it is one of them, else it alone.
std::vector<std::uint64_t> movedWith(const TreeView& tree, std::uint64_t key) {
  if (choosesSeveral(tree) && isSelected(tree.selection, key)) {
    return outermost(tree.items, tree.selection.keys);
  }
  return outermost(tree.items, std::span{&key, 1});
}

// The item of `moved` that `item` is or is inside of.
std::optional<std::size_t> movedAround(const std::vector<TreeItem>& items, std::size_t item, const std::vector<std::uint64_t>& moved) {
  for (std::optional<std::size_t> i = item; i; i = parentOf(items, *i)) {
    if (std::ranges::contains(moved, items[*i].key)) {
      return i;
    }
  }
  return std::nullopt;
}

// `selected` and the current item of `selection` are one: code may have set either since the
// rows were built for `seen`.
void followSelection(TreeView& t, const TreeViewSeen& seen) {
  if (t.selection.mode == SelectionMode::None) {
    return;
  }
  const bool empty = t.selection.keys.empty() && !t.selection.current;
  const bool newSelected = t.selected != seen.selected;
  if (t.selection != seen.selection && !(empty && newSelected && t.selected)) {
    t.selected = currentItem(t.selection);
  } else if (newSelected) {
    t.selection.current = t.selected;
    t.selection.anchor = t.selected;
    t.selection.keys.clear();
    if (t.selected) {
      t.selection.keys.push_back(*t.selected);
    }
  }
}

// The current item of several is gone from the tree: the next one that was shown after it and
// still is there takes its place, else the last before it.
void replaceCurrent(TreeView& t, const TreeViewSeen& seen) {
  if (t.selection.mode == SelectionMode::None || !t.selected || indexOf(t, *t.selected) || t.items == seen.items) {
    return;
  }
  const std::vector<std::uint64_t> before = shownKeys({.items = seen.items, .expanded = seen.expanded});
  const std::vector<std::uint64_t> now = shownKeys(t);
  const std::unordered_set<std::uint64_t> still(now.begin(), now.end());
  const auto isThere = [&](std::uint64_t key) { return still.contains(key); };
  const auto at = std::ranges::find(before, *t.selected);
  if (at == before.end()) {
    return;  // it never was one (yet)
  }
  std::optional<std::uint64_t> next;
  if (const auto after = std::find_if(at, before.end(), isThere); after != before.end()) {
    next = *after;
  } else if (const auto last = std::find_if(std::make_reverse_iterator(at), before.rend(), isThere); last != before.rend()) {
    next = *last;
  }
  if (next) {
    t.selected = next;
    t.selection.current = next;
  }
}

// `key` was collapsed by the user: chosen items inside it are out of sight now, and it is
// chosen in their place (an action on them all would reach what is not seen). Returns whether
// what is chosen changed.
bool chooseCollapsed(TreeView& t, std::uint64_t key) {
  const std::optional<std::size_t> item = indexOf(t, key);
  if (!item) {
    return false;
  }
  std::unordered_set<std::uint64_t> hidden;
  for (std::size_t i = *item + 1, end = subtreeEnd(t.items, *item); i < end; ++i) {
    hidden.insert(t.items[i].key);
  }
  const auto isHidden = [&](std::uint64_t k) { return hidden.contains(k); };
  if (t.selected && isHidden(*t.selected)) {
    t.selected = key;
    t.selection.current = key;
  }
  if (t.selection.anchor && isHidden(*t.selection.anchor)) {
    t.selection.anchor = key;
  }
  if (std::erase_if(t.selection.keys, isHidden) == 0) {
    return false;
  }
  if (!isSelected(t.selection, key)) {
    t.selection.keys.push_back(key);
  }
  return true;
}

flecs::entity rowOf(flecs::entity tree, std::uint64_t key) {
  flecs::entity found;
  if (!tree.is_valid()) {
    return found;
  }
  tree.children([&](flecs::entity child) {
    if (const TreeRow* row = child.try_get<TreeRow>(); row != nullptr && row->key == key && !found.is_valid()) {
      found = child;
    }
  });
  return found;
}

// The item the keyboard acts on: the one focus is moving to, else the focused row's, else
// the selected one.
std::optional<std::uint64_t> currentKey(flecs::entity tree) {
  std::optional<std::uint64_t> key = tree.get<TreeViewState>().pendingFocus;
  if (key) {
    return key;
  }
  tree.children([&](flecs::entity row) {
    if (const TreeRow* r = row.try_get<TreeRow>(); r != nullptr && row.has<Focused>()) {
      key = r->key;
    }
  });
  return key ? key : tree.get<TreeView>().selected;
}

// `gesture` counts in a tree that lets the user choose several.
void select(flecs::entity tree, std::uint64_t key, bool focus, SelectionGesture gesture = {}) {
  TreeView& t = tree.ensure<TreeView>();
  bool changed = t.selected != key;
  if (t.selection.mode != SelectionMode::None) {
    if (gesture.extend && !t.selection.anchor && !currentItem(t.selection)) {
      t.selection.anchor = currentKey(tree);  // the focused row, where nothing is selected yet
    }
    changed = selectItem(t.selection, gesture.extend ? shownKeys(t) : std::vector<std::uint64_t>{}, key, gesture);
  }
  t.selected = key;
  if (focus) {
    tree.ensure<TreeViewState>().pendingFocus = key;  // updateTreeView() asks for it once the row exists
  }
  tree.modified<TreeView>();
  if (changed) {
    tree.emit<TreeSelectionChanged>({key});
  }
}

// Expands or collapses `key` for the user: emits TreeToggled; collapsing the item around
// a selected one selects it (the selected row would disappear).
void setExpandedByUser(flecs::entity tree, std::uint64_t key, bool expanded) {
  TreeView& t = tree.ensure<TreeView>();
  if (treeExpanded(t, key) == expanded) {
    return;
  }
  if (expanded) {
    t.expanded.push_back(key);
  } else {
    std::erase(t.expanded, key);
  }
  bool selectCollapsed = false;
  bool chosenChanged = false;
  bool focusInside = false;
  if (!expanded && t.selected) {
    const std::optional<std::size_t> item = indexOf(t, key);
    const std::optional<std::size_t> selected = indexOf(t, *t.selected);
    selectCollapsed = item && selected && isInside(t.items, *selected, *item);
    tree.children([&](flecs::entity row) { focusInside = focusInside || (row.has<TreeRow>() && row.has<Focused>()); });
  }
  if (!expanded && t.selection.mode != SelectionMode::None) {
    chosenChanged = chooseCollapsed(t, key);
    if (selectCollapsed && focusInside) {
      tree.ensure<TreeViewState>().pendingFocus = key;
    }
    selectCollapsed = false;  // that was it
  }
  tree.modified<TreeView>();
  tree.emit<TreeToggled>({key, expanded});
  if (!alive(tree)) {
    return;
  }
  if (selectCollapsed) {
    select(tree, key, focusInside);
  } else if (chosenChanged) {
    tree.emit<TreeSelectionChanged>({key});
  }
}

// Whether a click at `pointer` (window pixels) is on the arrow: in the arrow's own
// coordinates, against its laid-out rect.
bool onArrow(flecs::entity arrow, glm::vec2 pointer) { return localInRect(arrow, pointer).has_value(); }

void onRowClick(flecs::entity row, Click& click) {
  click.handled = true;
  const flecs::entity tree = row.parent();
  if (!tree.is_valid() || !tree.has<TreeView>()) {
    return;
  }
  if (const TreeDrag* drag = tree.try_get<TreeDrag>(); drag != nullptr && drag->ended) {
    return;  // let go over the row the drag began on
  }
  const std::uint64_t key = row.get<TreeRow>().key;
  const TreeView& t = tree.get<TreeView>();
  const std::optional<std::size_t> index = indexOf(t, key);
  if (!index) {
    return;
  }
  const bool parent = hasChildrenAt(t.items, *index);
  // A pointer click on the arrow (keyboard and screen-reader clicks have no position over
  // the row: only a hovered row is clicked by the pointer).
  if (parent && row.has<Hovered>() && onArrow(row.get<TreeRowParts>().arrow, click.position)) {
    tree.ensure<TreeViewState>().lastClickTime = -1.0F;  // two quick arrow clicks are no double click
    setExpandedByUser(tree, key, !treeExpanded(t, key));
    return;
  }
  const SelectionGesture gesture = choosesSeveral(t) ? selectionGesture(click.modifiers, shortcutStyleOf(tree.world())) : SelectionGesture{};
  const bool plain = gesture == SelectionGesture{};
  const double now = widgetSeconds(tree.world());
  TreeViewState& state = tree.ensure<TreeViewState>();
  const bool twice = plain && state.lastClickKey == key && state.lastClickTime >= 0.0 && now - state.lastClickTime < kDoubleClickSeconds;
  state.lastClickKey = key;
  state.lastClickTime = twice || !plain ? -1.0 : now;
  select(tree, key, true, gesture);
  if (twice) {
    if (parent) {
      setExpandedByUser(tree, key, !treeExpanded(tree.get<TreeView>(), key));
    }
    tree.emit<TreeActivated>({key});
  }
}

// Escape: ends the drag of a row without a drop, though the button is still down. False if
// none is dragged.
bool cancelRowDrag(flecs::entity tree) {
  TreeDrag* drag = tree.try_get_mut<TreeDrag>();
  if (drag == nullptr || !drag->dragging) {
    return false;
  }
  const std::uint64_t key = drag->key;
  drag->dragging = false;
  drag->cancelled = true;  // until the release
  drag->target.reset();
  drag->over.reset();
  if (drag->marker.is_alive()) {
    drag->marker.add<Hidden>();
  }
  tree.children([](flecs::entity row) { row.remove<ScrollsAtEdges>(); });
  if (tree.get<TreeView>().dragOut) {
    tree.emit<TreeItemDragged>({.key = key, .position = tree.world().get<PointerPosition>().position, .cancelled = true, .keys = drag->keys});
  }
  return true;
}

// --- Moving items by keys and for screen readers ---

enum class MoveTo : std::uint8_t { Before,
                                   After,
                                   Out,
                                   Into };  // as TreeMoveRequested, relative to where it is

// The item next to `i` with the same parent, before (`step` -1) or after it (1), that is
// none of `moved`.
std::optional<std::size_t> siblingBeside(const std::vector<TreeItem>& items, std::size_t i, int step, const std::vector<std::uint64_t>& moved) {
  const int depth = items[i].depth;
  const auto count = static_cast<std::ptrdiff_t>(items.size());
  for (std::ptrdiff_t j = static_cast<std::ptrdiff_t>(i) + step; j >= 0 && j < count; j += step) {
    const TreeItem& item = items[static_cast<std::size_t>(j)];
    if (item.depth < depth) {
      break;
    }
    if (item.depth == depth && !std::ranges::contains(moved, item.key)) {
      return static_cast<std::size_t>(j);
    }
  }
  return std::nullopt;
}

// The drop that moves `key` (with all that go with it) one place that way; nullopt: there is
// none.
std::optional<TreeMoveRequested> dropFor(const TreeView& t, std::uint64_t key, MoveTo to) {
  const std::optional<std::size_t> item = indexOf(t, key);
  if (!item) {
    return std::nullopt;
  }
  std::vector<std::uint64_t> moved = movedWith(t, key);
  const std::optional<std::size_t> top = movedAround(t.items, *item, moved);
  if (!top) {
    return std::nullopt;
  }
  std::optional<std::size_t> target;
  TreeDropPlace place = TreeDropPlace::After;
  switch (to) {
    case MoveTo::Before:
      target = siblingBeside(t.items, *top, -1, moved);
      place = TreeDropPlace::Before;
      break;
    case MoveTo::After:
      target = siblingBeside(t.items, *top, 1, moved);
      break;
    case MoveTo::Out:
      target = parentOf(t.items, *top);
      break;
    case MoveTo::Into:
      target = siblingBeside(t.items, *top, -1, moved);
      place = TreeDropPlace::Inside;
      break;
  }
  if (!target) {
    return std::nullopt;
  }
  return TreeMoveRequested{.key = key, .target = t.items[*target].key, .place = place, .keys = std::move(moved)};
}

// Asks for that move, as the drag there would.
void moveByUser(flecs::entity tree, std::uint64_t key, MoveTo to) {
  if (!tree.get<TreeView>().draggable || tree.get<TreeDrag>().dragging) {
    return;
  }
  std::optional<TreeMoveRequested> drop = dropFor(tree.get<TreeView>(), key, to);
  if (drop && drop->place == TreeDropPlace::Inside) {
    // The item stays in sight: what it goes into is open, as a drag held over it opens it.
    const TreeView& t = tree.get<TreeView>();
    const std::optional<std::size_t> onto = indexOf(t, drop->target);
    if (onto && hasChildrenAt(t.items, *onto)) {
      setExpandedByUser(tree, drop->target, true);
      if (!alive(tree)) {
        return;
      }
      drop = dropFor(tree.get<TreeView>(), key, to);  // the handler may have changed the items
    } else if (!treeExpanded(t, drop->target)) {
      tree.ensure<TreeView>().expanded.push_back(drop->target);  // no news: it shows no arrow yet
      tree.modified<TreeView>();
    }
  }
  if (!drop) {
    return;
  }
  tree.ensure<TreeDrag>().reveal = key;
  tree.emit<TreeMoveRequested>(*drop);
}

std::optional<MoveTo> moveOfKey(const KeyEvent& key) {
  if (key.modifiers != KeyModifiers{.alt = true}) {
    return std::nullopt;
  }
  switch (key.key) {
    case Key::Up:
      return MoveTo::Before;
    case Key::Down:
      return MoveTo::After;
    case Key::Left:
      return MoveTo::Out;
    case Key::Right:
      return MoveTo::Into;
    default:
      return std::nullopt;
  }
}

// --- Keyboard ---

// A key as the tree takes it.
struct TreeKey {
  Key key{};
  SelectionGesture gesture{};
};

// nullopt: with these modifiers it is someone else's shortcut.
std::optional<TreeKey> treeKey(const TreeView& t, const KeyEvent& event, ShortcutStyle style) {
  KeyModifiers held = event.modifiers;
  if (!choosesSeveral(t)) {
    return held == KeyModifiers{} ? std::optional{TreeKey{.key = event.key}} : std::nullopt;
  }
  const bool mac = style == ShortcutStyle::Mac;
  if (held.alt || (mac ? held.control : held.super)) {
    return std::nullopt;
  }
  Key key = event.key;
  if (mac && held.super && (key == Key::Up || key == Key::Down)) {
    key = key == Key::Up ? Key::Home : Key::End;
    held.super = false;
  }
  return TreeKey{.key = key, .gesture = selectionGesture(held, style)};
}

// Goes to `key` and selects it as `gesture` says; Ctrl alone only goes there.
void goTo(flecs::entity tree, std::uint64_t key, SelectionGesture gesture) {
  if (!gesture.toggle || gesture.extend) {
    select(tree, key, true, gesture);
    return;
  }
  TreeView& t = tree.ensure<TreeView>();
  t.selected = key;
  t.selection.current = key;
  tree.ensure<TreeViewState>().pendingFocus = key;
  tree.modified<TreeView>();
}

void selectAll(flecs::entity tree) {
  TreeView& t = tree.ensure<TreeView>();
  if (selectAllItems(t.selection, shownKeys(t))) {
    const std::uint64_t current = t.selected.value_or(t.selection.keys.front());
    t.selected = current;
    t.selection.current = current;
    tree.modified<TreeView>();
    tree.emit<TreeSelectionChanged>({current});
  }
}

void onTreeKey(flecs::entity tree, KeyInput& input) {
  if (input.event.key == Key::Escape && input.event.action == KeyAction::Press && cancelRowDrag(tree)) {
    input.handled = true;
    return;
  }
  if (input.event.action == KeyAction::Release) {
    return;
  }
  const TreeView& t = tree.get<TreeView>();
  if (const std::optional<MoveTo> to = t.draggable ? moveOfKey(input.event) : std::nullopt) {
    input.handled = true;
    // The selected item, also when code selected another than the focused row's.
    if (const std::optional<std::uint64_t> current = t.selected ? t.selected : currentKey(tree)) {
      moveByUser(tree, *current, *to);
    }
    return;
  }
  const std::optional<TreeKey> pressed = treeKey(t, input.event, shortcutStyleOf(tree.world()));
  if (!pressed) {
    return;
  }
  const auto [key, gesture] = *pressed;
  const bool plain = gesture == SelectionGesture{};
  const std::vector<std::size_t> shown = visibleItems(t);
  if (shown.empty()) {
    return;
  }
  const std::optional<std::uint64_t> current = currentKey(tree);
  const std::optional<std::size_t> index = current ? indexOf(t, *current) : std::nullopt;
  const auto at = index ? std::ranges::find(shown, *index) : shown.end();
  const std::ptrdiff_t pos = at == shown.end() ? -1 : at - shown.begin();
  const auto count = static_cast<std::ptrdiff_t>(shown.size());
  const auto keyAt = [&](std::ptrdiff_t p) { return t.items[shown[static_cast<std::size_t>(p)]].key; };
  switch (key) {
    case Key::Down:
      goTo(tree, keyAt(pos < 0 ? 0 : std::min(pos + 1, count - 1)), gesture);
      break;
    case Key::Up:
      goTo(tree, keyAt(pos < 0 ? 0 : std::max(pos - 1, std::ptrdiff_t{0})), gesture);
      break;
    case Key::Home:
      goTo(tree, keyAt(0), gesture);
      break;
    case Key::End:
      goTo(tree, keyAt(count - 1), gesture);
      break;
    case Key::Right:
      if (!plain) {
        return;
      }
      if (pos >= 0 && hasChildrenAt(t.items, *index)) {
        if (!treeExpanded(t, *current)) {
          setExpandedByUser(tree, *current, true);
        } else if (pos + 1 < count && t.items[shown[static_cast<std::size_t>(pos + 1)]].depth > t.items[*index].depth) {
          select(tree, keyAt(pos + 1), true);  // the first child
        }
      }
      break;
    case Key::Left:
      if (!plain) {
        return;
      }
      if (pos >= 0) {
        if (hasChildrenAt(t.items, *index) && treeExpanded(t, *current)) {
          setExpandedByUser(tree, *current, false);
        } else if (const std::optional<std::size_t> parent = parentOf(t.items, *index)) {
          select(tree, t.items[*parent].key, true);
        }
      }
      break;
    case Key::Enter:
      if (pos >= 0) {
        tree.emit<TreeActivated>({*current});
      }
      break;
    case Key::Space:
      if (pos >= 0 && !choosesSeveral(t)) {
        select(tree, *current, true);
      } else if (pos >= 0 && input.event.action == KeyAction::Press) {
        // Also without Ctrl: Ctrl+Space and Cmd+Space are the system's on a Mac.
        select(tree, *current, true, {.toggle = !gesture.extend, .extend = gesture.extend});
      }
      break;
    case Key::A:
      if (!gesture.toggle || gesture.extend) {
        return;
      }
      selectAll(tree);
      break;
    default: return;
  }
  input.handled = true;
}

// "*": expands the current item's siblings and itself, those that are collapsed.
void expandSiblings(flecs::entity tree) {
  const std::optional<std::uint64_t> current = currentKey(tree);
  const TreeView& t = tree.get<TreeView>();
  const std::optional<std::size_t> index = current ? indexOf(t, *current) : std::nullopt;
  if (!index) {
    return;
  }
  // Collected first: a TreeToggled handler may load children into `items`.
  const std::optional<std::size_t> parent = parentOf(t.items, *index);
  const int depth = t.items[*index].depth;
  std::vector<std::uint64_t> keys;
  for (std::size_t i = parent ? *parent + 1 : 0; i < t.items.size() && t.items[i].depth >= depth; ++i) {
    if (t.items[i].depth == depth && hasChildrenAt(t.items, i) && !treeExpanded(t, t.items[i].key)) {
      keys.push_back(t.items[i].key);
    }
  }
  for (const std::uint64_t key : keys) {
    setExpandedByUser(tree, key, true);
  }
}

// Type-to-search (type_search.hpp) among the shown items.
void onTreeText(flecs::entity tree, TextInput& input) {
  if (input.codepoint == U' ') {
    return;  // Space selects (KeyInput)
  }
  if (input.codepoint == U'*') {  // as a character: where the key is depends on the keyboard
    expandSiblings(tree);
    input.handled = true;
    return;
  }
  const TreeView& t = tree.get<TreeView>();
  TreeViewState& typed = tree.ensure<TreeViewState>();
  const bool more = typeForSearch(typed.search, typed.lastTyped, input.codepoint, widgetSeconds(tree.world()));
  input.handled = true;
  const std::vector<std::size_t> shown = visibleItems(t);
  const std::optional<std::uint64_t> current = currentKey(tree);
  const std::optional<std::size_t> index = current ? indexOf(t, *current) : std::nullopt;
  const auto at = index ? std::ranges::find(shown, *index) : shown.end();
  const std::optional<std::size_t> pos =
      at != shown.end() ? std::optional{static_cast<std::size_t>(at - shown.begin())} : std::nullopt;
  const std::optional<std::size_t> found = findTyped(shown.size(), pos, more, [&](std::size_t i) {
    return startsWithLower(t.items[shown[i]].label, typed.search);
  });
  if (found) {
    select(tree, std::uint64_t{t.items[shown[*found]].key}, true);
  }
}

// Items Persist expanded that are shown now (`shown`: indices) and get their children only when
// asked: asks as if the user had expanded them.
void askForRestored(flecs::entity tree, const std::vector<std::size_t>& shown) {
  std::unordered_set<std::uint64_t>& restored = tree.ensure<TreeViewState>().restored;
  if (restored.empty()) {
    return;
  }
  const auto waits = [](const TreeView& t, std::size_t i) {
    const bool loaded = i + 1 < t.items.size() && t.items[i + 1].depth > t.items[i].depth;
    return t.items[i].hasChildren && !loaded && treeExpanded(t, t.items[i].key);
  };
  const TreeView& t = tree.get<TreeView>();
  std::vector<std::uint64_t> keys;
  for (const std::size_t i : shown) {
    if (restored.erase(t.items[i].key) > 0 && waits(t, i)) {
      keys.push_back(t.items[i].key);
    }
  }
  if (keys.empty()) {
    return;
  }
  requestFrame(tree.world());
  // Not from here: handlers change the items.
  afterEvents(tree.world(), [tree, keys, waits] {
    for (const std::uint64_t key : keys) {
      const TreeView* now = widgetOf<TreeView>(tree);
      const std::optional<std::size_t> i = now != nullptr ? indexOf(*now, key) : std::nullopt;
      if (i && waits(*now, *i)) {
        tree.emit<TreeToggled>({key, true});
      }
    }
  });
}

// Whether every scroll container around `tree` shows what is at `pointer` (window pixels).
bool inScrolledView(flecs::entity tree, glm::vec2 pointer) {
  for (flecs::entity e = tree.parent(); e.is_valid() && e.id() != 0; e = e.parent()) {
    if (e.has<ScrollContainer>() && !localInRect(e, pointer)) {
      return false;
    }
  }
  return true;
}

// The row under `pointer` (window pixels) and where in it, in each row's own coordinates;
// nullopt over no row. Rows scrolled out of view (some exist) take nothing.
std::optional<std::pair<flecs::entity, TreeDropPlace>> dropAt(flecs::entity tree, glm::vec2 pointer) {
  if (!inScrolledView(tree, pointer)) {
    return std::nullopt;
  }
  std::optional<std::pair<flecs::entity, TreeDropPlace>> found;
  tree.children([&](flecs::entity row) {
    const std::optional<glm::vec2> local =
        !found && row.has<TreeRow>() ? localInRect(row, pointer) : std::nullopt;
    if (!local) {
      return;
    }
    const float height = row.get<LayoutRect>().size.y;
    const float quarter = height * 0.25F;
    found.emplace(row, local->y < quarter            ? TreeDropPlace::Before
                       : local->y > height - quarter ? TreeDropPlace::After
                                                     : TreeDropPlace::Inside);
  });
  return found;
}

// Shows where the dragged item would go: a line above or below the target row (from its
// indent), or the row tinted; hidden over no row. The marker is a part of the tree placed
// in its coordinates (rows are its children), so it turns with it.
void showDropMarker(flecs::entity tree, const TreeDrag& drag, flecs::entity row) {
  if (!drag.marker.is_alive()) {
    return;
  }
  if (!row.is_valid()) {
    drag.marker.add<Hidden>();
    return;
  }
  const flecs::world world = tree.world();
  const Theme& theme = themeOf(world);
  const glm::vec2 at = row.get<Transform2D>().position;
  const glm::vec2 size = row.get<LayoutRect>().size;
  const float indent = row.has<LayoutContainer>() ? row.get<LayoutContainer>().padding.x : 0.0F;
  BoxVisual box{.pivot = {0.0F, 0.0F}};
  glm::vec2 position = at;
  if (drag.place == TreeDropPlace::Inside) {
    box.size = size;
    box.color = glm::vec4{glm::vec3{theme[ThemeColor::Accent]}, 0.3F};
    box.cornerRadii = CornerRadii{theme.radius(ThemeRadius::Control)};
  } else {
    position = at + glm::vec2{indent, (drag.place == TreeDropPlace::Before ? 0.0F : size.y) - (kDropLine * 0.5F)};
    box.size = {std::max(size.x - indent, 0.0F), kDropLine};
    box.color = theme[ThemeColor::Accent];
    box.cornerRadii = CornerRadii{kDropLine * 0.5F};
  }
  drag.marker.set<BoxVisual>(box);
  drag.marker.set<Transform2D>({.position = position});
  drag.marker.remove<Hidden>();
}

// A dragged item held inside a collapsed item for kOpenAfter seconds: the item to open now.
std::optional<std::uint64_t> itemToOpen(const flecs::world& world, const TreeView& t, TreeDrag& drag) {
  std::optional<std::uint64_t> over;
  if (drag.target && drag.place == TreeDropPlace::Inside && !treeExpanded(t, *drag.target)) {
    if (const std::optional<std::size_t> index = indexOf(t, *drag.target); index && hasChildrenAt(t.items, *index)) {
      over = drag.target;
    }
  }
  const double now = widgetSeconds(world);
  if (over != drag.over) {
    drag.over = over;
    drag.overSince = now;
  }
  if (!over) {
    return std::nullopt;
  }
  const float left = kOpenAfter - static_cast<float>(now - drag.overSince);
  if (left > 0.0F) {
    requestFrame(world, left);  // the pointer may rest until then
    return std::nullopt;
  }
  drag.over.reset();
  return over;
}

// A press held on a row of a draggable tree: past kDragStart pixels it drags the row's
// item, showing where it would go; the release over a row asks for the move.
void onRowHeld(flecs::entity row, const PointerHeld& held) {
  const flecs::entity tree = row.parent();
  if (!tree.is_valid() || !tree.has<TreeView>() || !tree.has<TreeDrag>() ||
      (!tree.get<TreeView>().draggable && !tree.get<TreeView>().dragOut)) {
    return;
  }
  TreeDrag drag = tree.get<TreeDrag>();
  if (!drag.held) {  // the press
    drag = {.held = true, .key = row.get<TreeRow>().key, .start = held.position, .marker = drag.marker};
  }
  if (!drag.dragging && !drag.cancelled && glm::distance(held.position, drag.start) >= kDragStart) {
    drag.dragging = true;
    drag.keys = movedWith(tree.get<TreeView>(), drag.key);
    if (tree.get<TreeView>().draggable) {
      row.add<ScrollsAtEdges>();
    }
  }
  std::optional<std::uint64_t> open;
  if (drag.dragging) {
    const TreeView& t = tree.get<TreeView>();
    drag.target.reset();
    flecs::entity over;
    if (const auto at = t.draggable ? dropAt(tree, held.position) : std::nullopt) {
      const std::uint64_t target = at->first.get<TreeRow>().key;
      const std::optional<std::size_t> item = indexOf(t, drag.key);
      const std::optional<std::size_t> onto = indexOf(t, target);
      // Not onto what is moved nor into its subtree.
      if (item && onto && !movedAround(t.items, *onto, drag.keys)) {
        drag.target = target;
        drag.place = at->second;
        over = at->first;
      }
    }
    showDropMarker(tree, drag, over);
    if (!held.released) {
      open = itemToOpen(tree.world(), t, drag);
    }
  }
  if (drag.dragging && tree.get<TreeView>().dragOut) {
    tree.emit<TreeItemDragged>({.key = drag.key, .position = held.position, .released = held.released, .keys = drag.keys});
  }
  if (!held.released) {
    tree.set<TreeDrag>(drag);
    if (open) {
      setExpandedByUser(tree, *open, true);
    }
    return;
  }
  row.remove<ScrollsAtEdges>();
  const bool dragged = drag.dragging || drag.cancelled;
  tree.set<TreeDrag>({.ended = dragged, .marker = drag.marker});
  if (drag.marker.is_alive()) {
    drag.marker.add<Hidden>();
  }
  if (dragged) {
    afterEvents(tree.world(), [tree] {
      if (alive(tree) && tree.has<TreeDrag>()) {
        tree.ensure<TreeDrag>().ended = false;
      }
    });
    tree.ensure<TreeViewState>().lastClickTime = -1.0F;  // a drag is no first click
    if (drag.target) {
      // (Items may have gone since the drag began.)
      tree.emit<TreeMoveRequested>({.key = drag.key, .target = *drag.target, .place = drag.place, .keys = outermost(tree.get<TreeView>().items, drag.keys)});
    }
  }
}

flecs::entity makeRow(flecs::entity tree, std::uint64_t key, float size) {
  const flecs::world world = tree.world();
  const flecs::entity row = world.entity()
                                .child_of(tree)
                                .add<WidgetPart>()
                                .set<TreeRow>({key, 0})
                                .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
                                .set<LayoutContainer>({.direction = LayoutDirection::Row,
                                                       .padding = {kRowLeft, kRowPadding, 8, kRowPadding},
                                                       .gap = 4,
                                                       .align = LayoutAlign::Center})
                                .set<BoxVisual>({})
                                .add<Interactive>()
                                .add<TracksPointer>()  // presses held: dragging (TreeView::draggable, dragOut)
                                .set<detail::FingerDrags>({.horizontal = false, .vertical = false})
                                .add<Focusable>();
  const flecs::entity arrow = world.entity()
                                  .child_of(row)
                                  .add<WidgetPart>()
                                  .add<TreeArrow>()
                                  // As high as the row: the whole height takes the click.
                                  .set<LayoutItem>({.width = SizeRule::fixed(std::round(size)),
                                                    .height = SizeRule::fit(),
                                                    .alignSelf = LayoutAlign::Stretch})
                                  .set<TextVisual>({.size = size, .align = TextAlign::Center});
  const flecs::entity label = world.entity()
                                  .child_of(row)
                                  .add<WidgetPart>()
                                  .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
                                  .set<TextVisual>({.size = size});
  row.set<TreeRowParts>({.arrow = arrow, .label = label});
  row.observe<Click>([](flecs::entity self, Click& click) { onRowClick(self, click); });
  row.observe<PointerHeld>([](flecs::entity self, PointerHeld& held) { onRowHeld(self, held); });
  return row;
}

constexpr float kIconUnits = 16.0F;  // TreeIcon's square

// An icon's drawing at `size` pixels.
PathVisual iconVisual(const TreeIcon& icon, float size, glm::vec4 color) {
  const float scale = size / kIconUnits;
  PathVisual visual;
  for (const Subpath& subpath : icon.path.subpaths()) {
    for (std::size_t i = 0; i < subpath.segments.size(); ++i) {
      const PathSegment& s = subpath.segments[i];
      if (i == 0) {
        visual.path.moveTo(s.p[0] * scale);
      }
      switch (s.kind) {
        case PathSegment::Kind::Line: visual.path.lineTo(s.p[1] * scale); break;
        case PathSegment::Kind::Quadratic: visual.path.quadTo(s.p[1] * scale, s.p[2] * scale); break;
        case PathSegment::Kind::Cubic: visual.path.cubicTo(s.p[1] * scale, s.p[2] * scale, s.p[3] * scale); break;
      }
    }
    if (subpath.closed) {
      visual.path.close();
    }
  }
  if (icon.stroke > 0.0F) {
    visual.stroke = Stroke{.width = icon.stroke * scale, .color = color, .cap = LineCap::Round, .join = LineJoin::Round};
  } else {
    visual.fill = color;
  }
  return visual;
}

// Shows icon `index` of the tree (-1: none) in a row, in `color` if given, else in its own
// or `themeColor`. `restyle`: the icons, their size or their color changed.
void showIcon(flecs::entity row, TreeRowParts& parts, const TreeView& tree, int index, float size,
              std::optional<glm::vec4> color, glm::vec4 themeColor, bool restyle) {
  if (index < 0 || static_cast<std::size_t>(index) >= tree.icons.size()) {
    index = -1;
  }
  if (index == parts.shownIcon && (index < 0 || !restyle)) {
    return;
  }
  parts.shownIcon = index;
  if (index < 0) {
    parts.icon.add<Hidden>();
    markLayoutDirty(row);
    return;
  }
  if (!parts.icon.is_valid()) {
    parts.icon = row.world().entity().child_of(row).add<WidgetPart>().add<TreeIconPart>().set<Transform2D>({});
    placeBefore(parts.icon, parts.label);
  }
  parts.icon.remove<Hidden>();
  parts.icon.set<LayoutItem>({SizeRule::fixed(size), SizeRule::fixed(size)});
  const TreeIcon& icon = tree.icons[static_cast<std::size_t>(index)];
  parts.icon.set<PathVisual>(iconVisual(icon, size, color.value_or(icon.color.value_or(themeColor))));
  markLayoutDirty(row);
}

// The drop marker of a draggable tree, made by the update (handlers cannot build it at once).
void makeDropMarker(flecs::entity tree) {
  tree.ensure<TreeDrag>().marker = tree.world()
                                       .entity()
                                       .child_of(tree)
                                       .add<WidgetPart>()
                                       .add<TreeDropMarker>()
                                       .add<Floating>()
                                       .add<Hidden>()
                                       .set<Transform2D>({})
                                       .set<BoxVisual>({.pivot = {0.0F, 0.0F}});
  tree.modified<TreeDrag>();
}

// --- The steps of updateTreeView() ---

// What all rows share.
struct RowLook {
  MenuRowStyle style;
  glm::vec4 iconColor{0.0F};      // for icons without their own
  glm::vec4 selectedColor{0.0F};  // on the selected row's accent color, where its own might not be seen
  bool restyleIcons{false};
  const std::unordered_set<std::uint64_t>* chosen{nullptr};  // TreeView::selection's; null: TreeView::selected is
};

// Brings a row up to item `i`, touching only what changed.
void updateRow(flecs::entity row, const TreeView& t, std::size_t i, const RowLook& look) {
  const TreeItem& item = t.items[i];
  if (const TreeRow& r = row.get<TreeRow>(); r.key != item.key || r.index != static_cast<int>(i)) {
    row.set<TreeRow>({item.key, static_cast<int>(i)});
  }
  const TreeRowParts before = row.get<TreeRowParts>();
  TreeRowParts parts = before;
  if (parts.depth != item.depth) {
    row.ensure<LayoutContainer>().padding.x = kRowLeft + (static_cast<float>(item.depth) * t.indent);
    markLayoutDirty(row);
    parts.depth = item.depth;
  }
  setLabel(parts.arrow, !hasChildrenAt(t.items, i) ? std::string{}
                        : treeExpanded(t, item.key) ? std::string{kExpandedArrow}
                                                    : std::string{kCollapsedArrow});
  setLabel(parts.label, item.label);
  const bool selected = look.chosen != nullptr ? look.chosen->contains(item.key) : t.selected == item.key;
  showIcon(row, parts, t, item.icon, look.style.size, selected ? std::optional{look.selectedColor} : std::nullopt,
           look.iconColor, look.restyleIcons || parts.selected != selected);
  const bool restyled = parts.selected != selected;
  if (restyled) {
    styleMenuRow(row, selected, true, look.style);
    parts.selected = selected;
  }
  if ((restyled || parts.color != item.color) && !selected) {
    styleText(parts.label, std::nullopt, item.color.value_or(ThemeColor::Text));
  }
  parts.color = item.color;
  if (parts.icon != before.icon || parts.shownIcon != before.shownIcon || parts.depth != before.depth ||
      parts.selected != before.selected || parts.color != before.color) {
    row.set<TreeRowParts>(parts);
  }
}

// The row of `key` among `rows` (invalid: none).
flecs::entity rowIn(const std::vector<flecs::entity>& rows, std::uint64_t key) {
  const auto found = std::ranges::find_if(rows, [key](flecs::entity row) { return row.get<TreeRow>().key == key; });
  return found != rows.end() ? *found : flecs::entity{};
}

// One Tab stop: the selected row, else the first. Focus stays in the tree when its row went
// (`focusLost`: an ancestor collapsed from code, items removed): on the Tab stop. Then the
// focus the tree was asked for.
void placeFocus(flecs::entity tree, const std::vector<flecs::entity>& rows, bool focusLost) {
  const TreeView& t = tree.get<TreeView>();
  flecs::entity stop = t.selected ? rowIn(rows, *t.selected) : flecs::entity{};
  if (!stop.is_valid() && !rows.empty()) {
    stop = rows.front();
  }
  for (const flecs::entity row : rows) {
    if ((row == stop) == row.has<OutOfTabOrder>()) {
      row == stop ? row.remove<OutOfTabOrder>() : row.add<OutOfTabOrder>();
    }
  }
  if (focusLost && stop.is_valid()) {
    requestFocus(tree.world(), stop);
  }
  if (const std::optional<std::uint64_t> pending = tree.get<TreeViewState>().pendingFocus) {
    if (const flecs::entity row = rowIn(rows, *pending); row.is_valid()) {
      requestFocus(tree.world(), row);
    }
  }
}

// --- Screen readers ---

// Where each item stands among those with the same parent.
struct TreeSets {
  std::vector<std::size_t> setOf;  // per item: its set, an index of `sizes`
  std::vector<int> position;       // per item: from 1
  std::vector<int> sizes;
};

// One pass over the items: a stack of the sets begun around the current one (set 0: the
// top-level items). An item may have children, so each begins a set.
TreeSets treeSets(const std::vector<TreeItem>& items) {
  struct Around {
    int parentDepth;
    std::size_t set;
  };
  TreeSets sets{.setOf = {}, .position = {}, .sizes = {0}};
  sets.setOf.reserve(items.size());
  sets.position.reserve(items.size());
  sets.sizes.reserve(items.size() + 1);
  std::vector<Around> around{{.parentDepth = -1, .set = 0}};
  for (const TreeItem& item : items) {
    while (around.size() > 1 && around.back().parentDepth >= item.depth) {
      around.pop_back();
    }
    const std::size_t set = around.back().set;
    sets.setOf.push_back(set);
    sets.position.push_back(++sets.sizes[set]);
    around.push_back({.parentDepth = item.depth, .set = sets.sizes.size()});
    sets.sizes.push_back(0);
  }
  return sets;
}

// What all rows of a tree need.
struct TreeAccess {
  TreeSets sets;
  std::unordered_set<std::uint64_t> chosen;  // unused without TreeView::selection
};

TreeAccess treeAccess(const TreeView& tree) {
  return {.sets = treeSets(tree.items), .chosen = {tree.selection.keys.begin(), tree.selection.keys.end()}};
}

std::optional<AccessDescription> describeTree(flecs::entity tree, AccessBuild& /*build*/) {
  AccessDescription d = accessGroup(tree, AccessRole::Tree);
  d.node.multiselectable = choosesSeveral(tree.get<TreeView>());
  return d;
}

// The moves of an item that is `position` of `size` among its siblings, `depth` deep. (Beside
// others that would move with it, one may turn out to lead nowhere.)
void addMoves(AccessNode& node, int position, int size, int depth) {
  const auto offer = [&](MoveTo to, const char* name) { node.customActions.push_back({.id = static_cast<int>(to), .name = name}); };
  if (position > 1) {
    offer(MoveTo::Before, "Move up");
  }
  if (position < size) {
    offer(MoveTo::After, "Move down");
  }
  if (depth > 0) {
    offer(MoveTo::Out, "Move out of the item around it");
  }
  if (position > 1) {
    offer(MoveTo::Into, "Move into the item before it");
  }
  node.keyShortcuts = "Alt+ArrowUp Alt+ArrowDown Alt+ArrowLeft Alt+ArrowRight";
}

std::optional<AccessDescription> describeTreeRow(flecs::entity e, AccessBuild& build) {
  const TreeRow& row = e.get<TreeRow>();
  const TreeView* tree = widgetOf<TreeView>(e.parent());
  const TreeItem* item = tree != nullptr ? itemAt(tree->items, row.index) : nullptr;
  if (item == nullptr) {
    return std::nullopt;
  }
  const auto index = static_cast<std::size_t>(row.index);
  const auto& [sets, chosen] = build.once<TreeAccess>(e.parent(), [&] { return treeAccess(*tree); });
  AccessDescription d = accessPressed(e, AccessRole::TreeItem, item->label);
  d.node.selected = tree->selection.mode == SelectionMode::None ? tree->selected == item->key : chosen.contains(item->key);
  d.node.level = item->depth + 1;
  d.node.setPosition = sets.position[index];
  d.node.setSize = sets.sizes[sets.setOf[index]];
  if (hasChildrenAt(tree->items, index)) {
    d.node.expanded = treeExpanded(*tree, item->key);
    d.node.actions.push_back(*d.node.expanded ? AccessAction::Collapse : AccessAction::Expand);
  }
  if (tree->draggable) {
    addMoves(d.node, *d.node.setPosition, *d.node.setSize, item->depth);
  }
  return d;
}

bool actOnTreeRow(flecs::entity row, const AccessActionRequest& request) {
  const flecs::entity tree = row.parent();
  if (widgetOf<TreeView>(tree) == nullptr) {
    return false;
  }
  const std::uint64_t key = row.get<TreeRow>().key;
  switch (request.action) {
    case AccessAction::Expand:
    case AccessAction::Collapse: {
      const TreeView& t = tree.get<TreeView>();
      if (const std::optional<std::size_t> index = indexOf(t, key); index && hasChildrenAt(t.items, *index)) {
        setExpandedByUser(tree, key, request.action == AccessAction::Expand);
      }
      return true;
    }
    case AccessAction::Custom:
      if (request.custom >= static_cast<int>(MoveTo::Before) && request.custom <= static_cast<int>(MoveTo::Into)) {
        moveByUser(tree, key, static_cast<MoveTo>(request.custom));
      }
      return true;
    default:
      return false;
  }
}

}  // namespace

bool treeExpanded(const TreeView& tree, std::uint64_t key) { return std::ranges::contains(tree.expanded, key); }

void setTreeExpanded(flecs::entity tree, std::uint64_t key, bool expanded) {
  TreeView& t = tree.ensure<TreeView>();
  if (expanded) {
    // The item and its ancestors, so that it is shown.
    if (const std::optional<std::size_t> index = indexOf(t, key)) {
      for (std::optional<std::size_t> p = parentOf(t.items, *index); p; p = parentOf(t.items, *p)) {
        if (!treeExpanded(t, t.items[*p].key)) {
          t.expanded.push_back(t.items[*p].key);
        }
      }
    }
    if (!treeExpanded(t, key)) {
      t.expanded.push_back(key);
    }
  } else {
    std::erase(t.expanded, key);
  }
  tree.modified<TreeView>();
}

flecs::entity treeRow(flecs::entity tree, std::uint64_t key) { return rowOf(tree, key); }

bool moveTreeItem(flecs::entity tree, std::uint64_t key, std::uint64_t target, TreeDropPlace place) {
  return moveTreeItems(tree, std::span{&key, 1}, target, place);
}

bool moveTreeItems(flecs::entity tree, std::span<const std::uint64_t> keys, std::uint64_t target, TreeDropPlace place) {
  TreeView& t = tree.ensure<TreeView>();
  const std::vector<std::uint64_t> moving = outermost(t.items, keys);
  const std::optional<std::size_t> onto = indexOf(t, target);
  if (moving.empty() || !onto || movedAround(t.items, *onto, moving)) {
    return false;
  }
  const std::unordered_set<std::uint64_t> wanted(moving.begin(), moving.end());
  const int depth = t.items[*onto].depth + (place == TreeDropPlace::Inside ? 1 : 0);
  std::vector<TreeItem> moved;
  std::vector<TreeItem> rest;
  rest.reserve(t.items.size());
  for (std::size_t i = 0; i < t.items.size();) {
    if (!wanted.contains(t.items[i].key)) {
      rest.push_back(std::move(t.items[i++]));
      continue;
    }
    const std::size_t end = subtreeEnd(t.items, i);
    for (const int shift = depth - t.items[i].depth; i < end; ++i) {
      moved.push_back(std::move(t.items[i]));
      moved.back().depth += shift;
    }
  }
  const auto there = static_cast<std::size_t>(std::ranges::find(rest, target, &TreeItem::key) - rest.begin());
  const std::size_t at = place == TreeDropPlace::Before ? there : subtreeEnd(rest, there);
  rest.insert(rest.begin() + static_cast<std::ptrdiff_t>(at), std::make_move_iterator(moved.begin()),
              std::make_move_iterator(moved.end()));
  t.items = std::move(rest);
  tree.modified<TreeView>();
  return true;
}

namespace detail {

void registerTreeAccess(const flecs::world& world) {
  addAccessKind(world, {.matches = isAccessKind<TreeView>, .describe = describeTree});
  addAccessKind(world, {.matches = isAccessKind<TreeRow>, .describe = describeTreeRow, .act = actOnTreeRow});
}

void setUpTreeView(flecs::entity tree) {
  if (!tree.has<LayoutContainer>()) {
    tree.set<LayoutContainer>({.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch});
  }
  // The rows' color behind them, so their rounded corners leave no seams.
  if (!tree.has<BoxVisual>()) {
    tree.set<BoxVisual>({});
    styleBox(tree, std::nullopt, ThemeColor::Surface, false);
    styleCorners(tree, ThemeRadius::Control);
  }
  // Added now: placing rows adds it otherwise, which would move the tree to another table
  // while its TreeView is read.
  tree.add(flecs::OrderedChildren);
  tree.set<TreeViewSeen>({});  // now, for the same reason
  tree.set<TreeDrag>({});
  tree.add<TreeViewReady>();
  tree.observe<KeyInput>([](flecs::entity self, KeyInput& input) {
    if (self.has<TreeView>()) {
      onTreeKey(self, input);
    }
  });
  tree.observe<TextInput>([](flecs::entity self, TextInput& input) {
    if (self.has<TreeView>()) {
      onTreeText(self, input);
    }
  });
}

void updateTreeView(flecs::entity tree) {
  if (tree.get<TreeView>().draggable && !tree.get<TreeDrag>().marker.is_alive()) {
    makeDropMarker(tree);
  }
  if (const TreeViewSeen* before = tree.try_get<TreeViewSeen>()) {
    TreeView& view = tree.ensure<TreeView>();
    followSelection(view, *before);
    replaceCurrent(view, *before);
  }
  const TreeView& t = tree.get<TreeView>();
  KeyedRows<std::uint64_t> existing;
  std::vector<flecs::entity> existingRows;
  tree.children([&](flecs::entity child) {
    if (const TreeRow* row = child.try_get<TreeRow>()) {
      existing.emplace_back(row->key, child);
      existingRows.push_back(child);
    }
  });
  const float size = treeTextSize(tree, t.textSize);
  const TreeViewSeen* seen = tree.try_get<TreeViewSeen>();
  const std::optional<std::uint64_t> pendingFocus = tree.get<TreeViewState>().pendingFocus;
  float rowHeight = seen != nullptr && seen->size == size ? seen->rowHeight : 0.0F;
  if (rowHeight <= 0.0F) {
    rowHeight = measuredRowHeight(existingRows);
  }
  const SlotRange slots = slotsInView(tree, rowHeight);
  RowLook look{.style = {.size = size}};
  if (!t.icons.empty()) {
    look.iconColor = themeOf(tree.world())[ThemeColor::TextDim];
    look.selectedColor = themeOf(tree.world())[ThemeColor::TextOnAccent];
  }
  look.restyleIcons = seen == nullptr || seen->icons != t.icons || seen->size != size ||
                      seen->iconColor != look.iconColor || seen->selectedColor != look.selectedColor;
  if (seen != nullptr && seen->rows == existing.size() && seen->items == t.items && seen->expanded == t.expanded &&
      seen->selected == t.selected && seen->selection == t.selection && seen->size == size && seen->indent == t.indent && !pendingFocus &&
      !look.restyleIcons && seen->slots == slots && seen->rowHeight == rowHeight) {
    return;
  }
  PLUM_ZONE_SCOPED_N("Tree rows");
  // Whether the selection changed since the last build (seen points into storage that the
  // rebuild below may move).
  const bool newSelection = seen == nullptr || seen->selected != t.selected;

  std::unordered_set<std::uint64_t> chosen;
  if (t.selection.mode != SelectionMode::None) {
    chosen.insert(t.selection.keys.begin(), t.selection.keys.end());
    look.chosen = &chosen;
  }
  const std::optional<std::uint64_t> moved = std::exchange(tree.ensure<TreeDrag>().reveal, std::nullopt);

  const std::vector<std::size_t> shown = visibleItems(t);
  const LayoutContainer* layout = tree.try_get<LayoutContainer>();
  // Always rows for the current item, the one focus moves to and the one a key moved (they may be scrolled away:
  // focus and the Tab stop stay on rows that exist).
  RowsWanted<std::uint64_t> wanted{.count = shown.size(), .slots = slots, .keep = {}, .rowHeight = rowHeight, .gap = layout != nullptr ? layout->gap : 0.0F};
  for (const std::optional<std::uint64_t>& key : {t.selected, pendingFocus, moved}) {
    if (key) {
      wanted.keep.push_back(*key);
    }
  }
  if (!slots.all() && !accessConnected(tree.world())) {  // else a node would become another item
    wanted.reuse = RowReuse::ForOtherItems;
  }
  const VirtualRows made = buildVirtualRows(
      tree, wanted, existing, [&](std::size_t slot) { return t.items[shown[slot]].key; },
      [&](std::size_t slot) {
        const flecs::entity row = makeRow(tree, t.items[shown[slot]].key, look.style.size);
        styleMenuRow(row, false, true, look.style);
        return row;
      },
      [&](flecs::entity row, std::size_t slot) { updateRow(row, t, shown[slot], look); });
  const std::vector<flecs::entity>& rows = made.rows;

  placeFocus(tree, rows, made.focusLost);
  // A selection made from code (not by keys or clicks, which focus its row: focus reveals
  // it) is scrolled into view, also when the tree is built with one.
  if (t.selected && !pendingFocus && newSelection && !staysWhereScrolled(tree, tree, *t.selected)) {
    if (const flecs::entity row = rowIn(rows, *t.selected); row.is_valid() && !row.has<Focused>()) {
      scrollIntoView(row);
    }
  }
  if (moved) {
    if (const flecs::entity row = rowIn(rows, *moved); row.is_valid()) {
      scrollIntoView(row);
    }
  }
  // Asked for once: a row that is not shown is not focused later.
  tree.ensure<TreeViewState>().pendingFocus.reset();
  tree.ensure<TreeViewSeen>() = TreeViewSeen{.items = t.items, .expanded = t.expanded, .selected = t.selected, .selection = t.selection, .icons = t.icons, .iconColor = look.iconColor, .selectedColor = look.selectedColor, .size = size, .indent = t.indent, .rows = rows.size(), .slots = slots, .rowHeight = rowHeight};
  placeVirtualRows(tree, made);
  askForRestored(tree, shown);
}

}  // namespace detail

}  // namespace plum
