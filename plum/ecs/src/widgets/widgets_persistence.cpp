// SPDX-License-Identifier: MPL-2.0
// What Persist keeps of the widgets: tabs and torn-off windows, docks, split panes, resize
// grips (see persist_kinds.hpp).
#include "persist_kinds.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "plum/ecs/layout.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/widgets.hpp"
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

// Tabs the user moved from another bar of the group into this one (saved in this bar's
// order, now built into another bar): moved back here. Not from bars whose own saved
// order lists the label too (they claim it), nor from torn-off windows.
void takeBackMovedTabs(flecs::entity entity, const std::vector<std::string>& saved, const SettingsStore& store) {
  const Tabs& own = entity.get<Tabs>();
  if (!own.detachable || own.group.empty()) {
    return;
  }
  const std::string group = own.group;
  for (const std::string& label : saved) {
    if (std::ranges::contains(keysOf(entity.get<Tabs>()), label)) {
      continue;
    }
    flecs::entity from;
    int index = -1;
    entity.world().each([&](flecs::entity other, const Tabs& tabs) {
      if (from.is_valid() || other == entity || !tabs.detachable || tabs.group != group || other.has<TabsOrigin>()) {
        return;
      }
      const std::vector<std::string> keys = keysOf(tabs);
      const auto found = std::ranges::find(keys, label);
      if (found == keys.end() || keys.size() < 2) {
        return;  // not there, or its last tab
      }
      if (const Persist* persist = other.try_get<Persist>(); persist != nullptr) {
        const auto claimed = store.get<std::vector<std::string>>(persistKey(*persist, "order"));
        if (claimed && std::ranges::contains(*claimed, label)) {
          return;
        }
      }
      from = other;
      index = static_cast<int>(found - keys.begin());
    });
    if (from.is_valid()) {
      moveTab(from, index, entity, static_cast<int>(entity.get<Tabs>().labels.size()));
    }
  }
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
}

void restoreDock(flecs::entity entity, const Persist& persist, const SettingsStore& store) {
  if (const auto saved = store.get<std::vector<std::string>>(persistKey(persist, "layout")); saved && !saved->empty()) {
    restoreDockLayout(entity, *saved);
  }
}

void saveDock(flecs::entity entity, const Persist& persist, SettingsStore& store) {
  if (const std::vector<std::string> layout = saveDockLayout(entity); !layout.empty()) {
    store.set(persistKey(persist, "layout"), layout);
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

}  // namespace

void registerWidgetPersistence(flecs::world& world) {
  persistComponent<Tabs>(world, restoreTabs, saveTabs);
  persistComponent<DockSpace>(world, restoreDock, saveDock);
  persistComponent<SplitPane>(world, restoreSplit, saveSplit);
  persistComponent<ResizeHandle>(world, restoreGrip, saveGrip, true);  // at its target's corner
}

}  // namespace plum::detail
