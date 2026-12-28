// SPDX-License-Identifier: MPL-2.0
// What Persist keeps of the widgets: tabs and torn-off windows, docks, split panes, resize
// grips, expanded and chosen items (see persist_kinds.hpp).
#include "persist_kinds.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "plum/ecs/layout.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/selection.hpp"
#include "plum/ecs/table_view.hpp"
#include "plum/ecs/widgets.hpp"
#include "list_rows.hpp"
#include "widget_parts.hpp"

namespace plum::detail {
namespace {

flecs::entity resizeTarget(flecs::entity handle, const ResizeHandle& resize) {
  return alive(resize.target) ? resize.target : handle.parent();
}

// The tabs' keys (Tabs::keys, else the labels): what saved tabs are matched by.
std::vector<std::string> keysOf(const Tabs& tabs) {
  return tabs.keys.size() == tabs.labels.size() ? tabs.keys : tabs.labels;
}

// The saved order applied to `labels`: saved labels first (in their order, each matched
// once), then the rest in their current order. order[i] = current index of new tab i.
std::vector<int> savedOrder(const std::vector<std::string>& labels, const std::vector<std::string>& saved) {
  std::vector<int> order;
  std::vector<bool> used(labels.size(), false);
  for (const std::string& label : saved) {
    for (std::size_t i = 0; i < labels.size(); ++i) {
      if (!used[i] && labels[i] == label) {
        used[i] = true;
        order.push_back(static_cast<int>(i));
        break;
      }
    }
  }
  for (std::size_t i = 0; i < labels.size(); ++i) {
    if (!used[i]) {
      order.push_back(static_cast<int>(i));
    }
  }
  return order;
}

// The Tabs a torn-off Tabs' requests go to, at the end of its TabsOrigin chain.
flecs::entity originOf(flecs::entity tabs) {
  flecs::entity target = tabs;
  for (int depth = 0; depth < 16; ++depth) {
    const TabsOrigin* origin = target.try_get<TabsOrigin>();
    if (origin == nullptr || !alive(origin->origin)) {
      break;
    }
    target = origin->origin;
  }
  return target;
}

// The window detachTab() made around `entity`, if it is in one.
flecs::entity detachedWindowOf(flecs::entity entity) {
  for (flecs::entity e = entity; e.is_valid(); e = e.parent()) {
    if (e.has<DetachedTabsWindow>()) {
      return e;
    }
  }
  return {};
}

std::string detachedKey(const Persist& persist, std::size_t window, std::string_view part) {
  return persistKey(persist, "detached/" + std::to_string(window) + "/" + std::string{part});
}

// Tears the tabs saved as torn off out of `origin` again, each window where it was.
void restoreDetached(flecs::entity origin, const Persist& persist, const SettingsStore& store) {
  const int count = store.get<int>(persistKey(persist, "detached/count")).value_or(0);
  for (int w = 0; w < count; ++w) {
    const auto i = static_cast<std::size_t>(w);
    const auto labels = store.get<std::vector<std::string>>(detachedKey(persist, i, "labels"));
    if (!labels) {
      continue;
    }
    const auto position = store.get<glm::vec2>(detachedKey(persist, i, "position"));
    flecs::entity window;
    flecs::entity tabs;  // the Tabs in that window
    for (const std::string& label : *labels) {
      const std::vector<std::string> left = keysOf(origin.get<Tabs>());
      const auto found = std::ranges::find(left, label);
      if (found == left.end() || left.size() < 2) {
        continue;  // gone, or the last tab (a bar is never emptied into windows)
      }
      const int index = static_cast<int>(found - left.begin());
      if (!window.is_valid()) {
        window = detachTab(origin, index, position.value_or(glm::vec2{0.0F}));
        if (!window.is_valid()) {
          break;
        }
        window.children([&](flecs::entity c) {
          if (c.has<Tabs>()) {
            tabs = c;
          }
        });
      } else if (tabs.is_valid()) {
        moveTab(origin, index, tabs, static_cast<int>(tabs.get<Tabs>().labels.size()));
      }
    }
    if (!window.is_valid()) {
      continue;
    }
    NativeWindow& native = window.ensure<NativeWindow>();
    if (position) {
      native.position = *position;
    }
    if (const auto size = store.get<glm::vec2>(detachedKey(persist, i, "size")); size && size->x >= 1.0F && size->y >= 1.0F) {
      native.size = *size;
    }
    window.modified<NativeWindow>();
    if (const auto selected = store.value(detachedKey(persist, i, "selected")); selected && tabs.is_valid()) {
      const std::vector<std::string> shown = keysOf(tabs.get<Tabs>());
      if (const auto at = std::ranges::find(shown, *selected); at != shown.end()) {
        tabs.ensure<Tabs>().selected = static_cast<int>(at - shown.begin());
        tabs.modified<Tabs>();
      }
    }
  }
}

// Writes the windows torn off `origin` (their tabs, selection, place and size), replacing
// what was saved before under key/detached/.
void saveDetached(flecs::entity origin, const Persist& persist, SettingsStore& store) {
  struct Detached {
    flecs::entity window;
    std::vector<std::string> labels;
    std::string selected;
  };
  std::vector<Detached> windows;
  origin.world().each([&](flecs::entity tabs, const Tabs& t) {
    if (!tabs.has<TabsOrigin>() || originOf(tabs) != origin || t.labels.empty()) {
      return;
    }
    const flecs::entity window = detachedWindowOf(tabs);
    if (!window.is_valid() || !window.has<NativeWindow>()) {
      return;
    }
    auto it = std::ranges::find(windows, window, &Detached::window);
    if (it == windows.end()) {
      windows.push_back({.window = window, .labels = {}, .selected = {}});
      it = windows.end() - 1;
    }
    const std::vector<std::string> keys = keysOf(t);
    it->labels.insert(it->labels.end(), keys.begin(), keys.end());
    if (it->selected.empty() && t.selected >= 0 && t.selected < static_cast<int>(t.labels.size())) {
      it->selected = tabKey(t, static_cast<std::size_t>(t.selected));
    }
  });
  SettingsValues wanted;  // nothing when nothing is torn off
  if (!windows.empty()) {
    wanted[persistKey(persist, "detached/count")] = SettingCodec<int>::encode(static_cast<int>(windows.size()));
  }
  for (std::size_t i = 0; i < windows.size(); ++i) {
    const NativeWindow& native = windows[i].window.get<NativeWindow>();
    wanted[detachedKey(persist, i, "labels")] = SettingCodec<std::vector<std::string>>::encode(windows[i].labels);
    wanted[detachedKey(persist, i, "selected")] = windows[i].selected;
    if (native.position) {
      wanted[detachedKey(persist, i, "position")] = SettingCodec<glm::vec2>::encode(*native.position);
    }
    wanted[detachedKey(persist, i, "size")] = SettingCodec<glm::vec2>::encode(native.size);
  }
  // Only real changes touch the store: keys no longer wanted go, the others are set.
  for (const std::string& key : store.keys(persistKey(persist, "detached/"))) {
    if (!wanted.contains(key)) {
      store.remove(key);
    }
  }
  for (const auto& [key, value] : wanted) {
    store.setValue(key, value);
  }
}

// Where a tab is that the user moved into `entity` in an earlier run, now built into another
// bar of the group (index -1: nowhere). Not in torn-off windows, nor in bars whose own saved
// order (for a dock space, layout) lists it: they claim it.
struct MovedTab {
  flecs::entity from;
  int index{-1};
};
MovedTab findMovedTab(flecs::entity entity, const std::string& key, const SettingsStore& store) {
  const Tabs& own = entity.get<Tabs>();
  MovedTab moved;
  if (!own.detachable || own.group.empty()) {
    return moved;
  }
  entity.world().each([&](flecs::entity other, const Tabs& tabs) {
    if (moved.index >= 0 || other == entity || !tabs.detachable || tabs.group != own.group || other.has<TabsOrigin>() ||
        detachedWindowOf(other).is_valid()) {
      return;
    }
    const std::vector<std::string> keys = keysOf(tabs);
    const auto found = std::ranges::find(keys, key);
    if (found == keys.end()) {
      return;
    }
    const flecs::entity home = tabsHome(other);
    if (const Persist* persist = home.try_get<Persist>(); persist != nullptr) {
      const auto claimed = store.get<std::vector<std::string>>(persistKey(*persist, home.has<DockSpace>() ? "layout" : "order"));
      if (claimed && std::ranges::contains(*claimed, key)) {
        return;
      }
    }
    moved = {.from = other, .index = static_cast<int>(found - keys.begin())};
  });
  return moved;
}

// Tabs the user moved from another bar of the group into this one (saved in this bar's
// order, now built into another bar): moved back here.
void takeBackMovedTabs(flecs::entity entity, const std::vector<std::string>& saved, const SettingsStore& store) {
  for (const std::string& key : saved) {
    if (std::ranges::contains(keysOf(entity.get<Tabs>()), key)) {
      continue;
    }
    const MovedTab moved = findMovedTab(entity, key, store);
    if (moved.index >= 0 && moved.from.get<Tabs>().labels.size() > 1) {  // its last tab stays
      moveTab(moved.from, moved.index, entity, static_cast<int>(entity.get<Tabs>().labels.size()));
    }
  }
}

// A tab of `home` (its own, its dock space's stacks', those of windows torn off it) with
// `key`; index -1: none.
MovedTab findTab(flecs::entity home, const std::string& key) {
  MovedTab found;
  home.world().each([&](flecs::entity entity, const Tabs& tabs) {
    if (found.index >= 0) {
      return;
    }
    const std::vector<std::string> keys = keysOf(tabs);
    if (const auto at = std::ranges::find(keys, key); at != keys.end() && tabsHome(entity) == home) {
      found = {.from = entity, .index = static_cast<int>(at - keys.begin())};
    }
  });
  return found;
}

// Closes the tabs of a Tabs or DockSpace that the user closed before: those ClosedTabs names
// if the application set one, else the saved ones.
void restoreClosed(flecs::entity home, const Persist& persist, const SettingsStore& store) {
  if (!home.has<ClosedTabs>()) {
    home.set<ClosedTabs>({store.get<std::vector<std::string>>(persistKey(persist, "closed")).value_or(std::vector<std::string>{})});
  }
  const std::vector<std::string> keys = home.get<ClosedTabs>().keys;
  for (const std::string& key : keys) {
    MovedTab tab = findTab(home, key);
    if (tab.index < 0 && home.has<Tabs>()) {
      tab = findMovedTab(home, key, store);  // moved here before it was closed
    }
    if (tab.index >= 0) {
      removeTab(tab.from, tab.index);
    }
  }
}

void saveClosed(flecs::entity home, const Persist& persist, SettingsStore& store) {
  const ClosedTabs* closed = home.try_get<ClosedTabs>();
  if (closed == nullptr || closed->keys.empty()) {
    store.remove(persistKey(persist, "closed"));
    return;
  }
  // The application added a tab of that key again: it is not closed any more.
  std::vector<std::string> keys = closed->keys;
  if (std::erase_if(keys, [home](const std::string& key) { return findTab(home, key).index >= 0; }) > 0) {
    home.ensure<ClosedTabs>().keys = keys;
  }
  store.set(persistKey(persist, "closed"), keys);
}

void restoreTabs(flecs::entity entity, const Persist& persist, const SettingsStore& store) {
  // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): what it refers to moves
  const Tabs tabs = entity.get<Tabs>();  // a copy: restoring changes it
  if (tabs.reorderable || tabs.detachable) {
    if (const auto saved = store.get<std::vector<std::string>>(persistKey(persist, "order"))) {
      takeBackMovedTabs(entity, *saved, store);
      const std::vector<int> order = savedOrder(keysOf(entity.get<Tabs>()), *saved);
      if (!std::ranges::is_sorted(order)) {
        reorderTabs(entity, order);
      }
    }
  }
  if (tabs.detachable) {
    restoreDetached(entity, persist, store);
  }
  if (tabs.rememberClosed) {
    restoreClosed(entity, persist, store);  // after the windows: a bar's last tab is not torn off
  }
  if (const auto selected = store.value(persistKey(persist, "selected"))) {
    const std::vector<std::string> keys = keysOf(entity.get<Tabs>());
    const auto found = std::ranges::find(keys, *selected);
    if (found != keys.end()) {
      entity.ensure<Tabs>().selected = static_cast<int>(found - keys.begin());
      entity.modified<Tabs>();
    }
  }
}

void saveTabs(flecs::entity entity, const Persist& persist, SettingsStore& store) {
  const Tabs& tabs = entity.get<Tabs>();
  if (tabs.reorderable || tabs.detachable) {
    store.set(persistKey(persist, "order"), keysOf(tabs));
  }
  if (tabs.selected >= 0 && tabs.selected < static_cast<int>(tabs.labels.size())) {
    store.setValue(persistKey(persist, "selected"), tabKey(tabs, static_cast<std::size_t>(tabs.selected)));
  }
  if (tabs.detachable) {
    saveDetached(entity, persist, store);
  }
  if (tabs.rememberClosed) {
    saveClosed(entity, persist, store);
  }
}

void restoreDock(flecs::entity entity, const Persist& persist, const SettingsStore& store) {
  if (entity.get<DockSpace>().rememberClosed) {
    restoreClosed(entity, persist, store);  // first: the layout does not know them and would place them
  }
  if (const auto saved = store.get<std::vector<std::string>>(persistKey(persist, "layout")); saved && !saved->empty()) {
    restoreDockLayout(entity, *saved);
  }
}

void saveDock(flecs::entity entity, const Persist& persist, SettingsStore& store) {
  if (const std::vector<std::string> layout = saveDockLayout(entity); !layout.empty()) {
    store.set(persistKey(persist, "layout"), layout);
  }
  if (entity.get<DockSpace>().rememberClosed) {
    saveClosed(entity, persist, store);
  }
}

void restoreSplit(flecs::entity entity, const Persist& persist, const SettingsStore& store) {
  if (const auto saved = store.get<std::vector<std::string>>(persistKey(persist, "ratios")); saved && !saved->empty()) {
    std::vector<float> ratios;
    for (const std::string& text : *saved) {
      char* end = nullptr;
      const float r = std::strtof(text.c_str(), &end);
      ratios.push_back(end != text.c_str() && std::isfinite(r) && r > 0.0F ? r : 1.0F);
    }
    restoreShares(entity, std::move(ratios));
  }
}

void saveSplit(flecs::entity entity, const Persist& persist, SettingsStore& store) {
  const SplitPane& split = entity.get<SplitPane>();
  if (split.ratios.empty()) {
    return;
  }
  std::vector<std::string> ratios;
  for (const float r : split.ratios) {
    char text[32];
    std::snprintf(text, sizeof text, "%.6g", static_cast<double>(r));
    ratios.emplace_back(text);
  }
  store.set(persistKey(persist, "ratios"), ratios);
}

void restoreGrip(flecs::entity entity, const Persist& persist, const SettingsStore& store) {
  const ResizeHandle resize = entity.get<ResizeHandle>();
  const flecs::entity target = resizeTarget(entity, resize);
  if (const auto size = store.get<glm::vec2>(persistKey(persist, "size")); size && alive(target)) {
    const glm::vec2 wanted = glm::clamp(*size, resize.min, glm::max(resize.max, resize.min));
    LayoutItem& item = target.ensure<LayoutItem>();
    if (resize.horizontal && size->x > 0.0F) {
      item.width = SizeRule::fixed(wanted.x);
    }
    if (resize.vertical && size->y > 0.0F) {
      item.height = SizeRule::fixed(wanted.y);
    }
    target.modified<LayoutItem>();
  }
}

void saveGrip(flecs::entity entity, const Persist& persist, SettingsStore& store) {
  const ResizeHandle& resize = entity.get<ResizeHandle>();
  const flecs::entity target = resizeTarget(entity, resize);
  const LayoutItem* item = alive(target) ? target.try_get<LayoutItem>() : nullptr;
  if (item == nullptr) {
    return;
  }
  const auto fixed = [](const SizeRule& rule) { return rule.kind == SizeRule::Kind::Fixed ? rule.value : 0.0F; };
  const glm::vec2 size{resize.horizontal ? fixed(item->width) : 0.0F, resize.vertical ? fixed(item->height) : 0.0F};
  if (size != glm::vec2{0.0F}) {
    store.set(persistKey(persist, "size"), size);
  }
}

// --- Expanded and chosen items ---

// On a list, table or tree: what was saved last. Saving runs in every update; only a change
// makes text of many keys.
struct KeptItems {
  std::optional<std::vector<std::uint64_t>> expanded{};
  std::optional<std::vector<std::uint64_t>> chosen{};
  std::optional<std::uint64_t> current{};
};

constexpr std::size_t kKeptWithoutItem = 256;  // expanded keys that are no items
constexpr std::size_t kMostChosen = 1000;

// As SettingCodec<std::vector<std::string>> writes them; digits need no escapes.
std::string encodeKeys(const std::vector<std::uint64_t>& keys) {
  std::string text;
  for (const std::uint64_t key : keys) {
    text += SettingCodec<std::uint64_t>::encode(key);
    text += ',';
  }
  return text;
}

std::optional<std::vector<std::uint64_t>> savedKeys(const SettingsStore& store, const std::string& name) {
  const auto saved = store.get<std::vector<std::string>>(name);
  if (!saved) {
    return std::nullopt;
  }
  std::vector<std::uint64_t> keys;
  for (const std::string& text : *saved) {
    if (const auto key = SettingCodec<std::uint64_t>::decode(text)) {
      keys.push_back(*key);
    }
  }
  return keys;
}

// The expanded keys, but of those that are no items only the last: some are not loaded yet, some
// are gone for good, and those must not pile up from run to run.
std::vector<std::uint64_t> expandedToKeep(const TreeView& tree) {
  if (tree.expanded.size() <= kKeptWithoutItem) {
    return tree.expanded;
  }
  std::unordered_set<std::uint64_t> items;
  for (const TreeItem& item : tree.items) {
    items.insert(item.key);
  }
  std::vector<std::uint64_t> kept;
  std::size_t others = 0;
  for (auto key = tree.expanded.rbegin(); key != tree.expanded.rend(); ++key) {
    if (items.contains(*key) || others++ < kKeptWithoutItem) {
      kept.push_back(*key);
    }
  }
  std::ranges::reverse(kept);
  return kept;
}

void restoreChosen(flecs::entity entity, const Persist& persist, const SettingsStore& store, ItemSelection& selection) {
  std::optional<std::vector<std::uint64_t>> keys = savedKeys(store, persistKey(persist, "chosen"));
  if (!keys) {
    return;
  }
  if (selection.mode == SelectionMode::Single && keys->size() > 1) {
    keys->resize(1);  // it was Multiple in an earlier version
  }
  selection.keys = std::move(*keys);
  selection.current = store.get<std::uint64_t>(persistKey(persist, "current"));
  selection.anchor = selection.current;
  entity.set<RestoredCurrent>({currentItem(selection)});
}

void saveChosen(flecs::entity entity, const Persist& persist, SettingsStore& store, const std::vector<std::uint64_t>& keys,
                const std::optional<std::uint64_t>& current) {
  KeptItems* kept = entity.try_get_mut<KeptItems>();
  if (kept == nullptr || (kept->chosen == keys && kept->current == current)) {
    return;
  }
  kept->chosen = keys;
  kept->current = current;
  store.setValue(persistKey(persist, "chosen"), keys.size() <= kMostChosen ? encodeKeys(keys) : std::string{});
  store.setValue(persistKey(persist, "current"), current ? SettingCodec<std::uint64_t>::encode(*current) : std::string{});
}

// `key/row`: the item at the top of the view and how far its row is scrolled out, where rows are as
// high as their content: `key/scroll`, in pixels, then depends on which rows were seen.
void saveRowPlace(flecs::entity entity, const Persist& persist, SettingsStore& store) {
  if (rowsScrollPending(entity)) {
    return;  // waiting: the saved place stays
  }
  const std::optional<RowPlace> place = rowsScrolledTo(entity);
  const std::string name = persistKey(persist, "row");
  if (place) {
    store.set(name, std::vector{SettingCodec<std::uint64_t>::encode(place->key), SettingCodec<float>::encode(place->into)});
  } else if (rowsFitContent(entity) && store.value(name)) {
    store.remove(name);
  }
}

template <typename Widget>
void restoreItems(flecs::entity entity, const Persist& persist, const SettingsStore& store) {
  entity.set<KeptItems>({});
  if (const auto row = store.get<std::vector<std::string>>(persistKey(persist, "row")); row && row->size() == 2) {
    const auto key = SettingCodec<std::uint64_t>::decode(row->front());
    const auto into = SettingCodec<float>::decode(row->back());
    if (key && into && std::isfinite(*into)) {
      scrollRowsTo(entity, {.key = *key, .into = *into});
    }
  }
  if (persist.selection) {
    ItemSelection selection = entity.get<Widget>().selection;
    restoreChosen(entity, persist, store, selection);
    entity.ensure<Widget>().selection = std::move(selection);
    entity.modified<Widget>();
  }
}

template <typename Widget>
void saveItems(flecs::entity entity, const Persist& persist, SettingsStore& store) {
  saveRowPlace(entity, persist, store);
  const ItemSelection& selection = entity.get<Widget>().selection;
  if (persist.selection && selection.mode != SelectionMode::None) {
    saveChosen(entity, persist, store, selection.keys, selection.current);
  }
}

void restoreTree(flecs::entity entity, const Persist& persist, const SettingsStore& store) {
  entity.set<KeptItems>({});
  if (std::optional<std::vector<std::uint64_t>> expanded = savedKeys(store, persistKey(persist, "expanded"))) {
    entity.ensure<TreeViewState>().restored = {expanded->begin(), expanded->end()};
    entity.ensure<TreeView>().expanded = std::move(*expanded);
    entity.modified<TreeView>();
  }
  if (persist.selection) {
    ItemSelection selection = entity.get<TreeView>().selection;
    restoreChosen(entity, persist, store, selection);
    if (selection != entity.get<TreeView>().selection) {
      TreeView& tree = entity.ensure<TreeView>();
      tree.selected = currentItem(selection);
      if (tree.selection.mode != SelectionMode::None) {
        tree.selection = std::move(selection);
      }
      entity.modified<TreeView>();
    }
  }
}

void saveTree(flecs::entity entity, const Persist& persist, SettingsStore& store) {
  const TreeView& tree = entity.get<TreeView>();
  if (KeptItems* kept = entity.try_get_mut<KeptItems>(); kept != nullptr && kept->expanded != tree.expanded) {
    kept->expanded = tree.expanded;
    store.setValue(persistKey(persist, "expanded"), encodeKeys(expandedToKeep(tree)));
  }
  if (persist.selection) {
    const bool several = tree.selection.mode != SelectionMode::None;
    saveChosen(entity, persist, store, several ? tree.selection.keys : std::vector<std::uint64_t>{},
               several ? tree.selection.current : tree.selected);
  }
}

}  // namespace

bool staysWhereScrolled(flecs::entity widget, flecs::entity rows, std::uint64_t current) {
  RestoredCurrent* restored = widget.try_get_mut<RestoredCurrent>();
  if (restored == nullptr || !restored->key || std::exchange(restored->key, std::nullopt) != current) {
    return false;
  }
  for (flecs::entity e = rows; e.is_valid(); e = e.parent()) {
    if (const ScrollContainer* scroll = e.try_get<ScrollContainer>(); scroll != nullptr && scroll->vertical) {
      return e.has<Persist>() || e.parent() == widget;  // a table keeps the offset of its rows
    }
  }
  return false;
}

void registerWidgetPersistence(const flecs::world& world) {
  world.component<KeptItems>();
  world.component<RestoredCurrent>();
  persistComponent<Tabs>(world, restoreTabs, saveTabs);
  persistComponent<DockSpace>(world, restoreDock, saveDock);
  persistComponent<SplitPane>(world, restoreSplit, saveSplit);
  persistComponent<ResizeHandle>(world, restoreGrip, saveGrip, true);  // at its target's corner
  persistComponent<ListView>(world, restoreItems<ListView>, saveItems<ListView>);
  persistComponent<TableView>(world, restoreItems<TableView>, saveItems<TableView>);
  persistComponent<TreeView>(world, restoreTree, saveTree);
}

}  // namespace plum::detail
