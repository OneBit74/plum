#include "plum/ecs/persistence.hpp"

#include <algorithm>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/widgets.hpp"
#include "widgets/widget_parts.hpp"

namespace plum {
namespace {

// How much of a restored free-standing window stays inside the main window at least.
constexpr float kKeepVisible = 48.0F;

std::string keyOf(const Persist& persist, std::string_view part) {
  std::string key = persist.key;
  key += '/';
  key += part;
  return key;
}

// Whether the entity's position is its own to keep: layout does not place it, and it is
// no resize grip (which sits where its target's corner is).
bool placedFreely(flecs::entity entity) {
  const flecs::entity parent = entity.parent();
  const bool laidOut = parent.is_valid() && parent.has<LayoutContainer>() && !entity.has<Floating>();
  return !laidOut && !entity.has<ResizeHandle>();
}

flecs::entity resizeTarget(flecs::entity handle, const ResizeHandle& resize) {
  return detail::alive(resize.target) ? resize.target : handle.parent();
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
    if (origin == nullptr || !detail::alive(origin->origin)) {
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
  return keyOf(persist, "detached/" + std::to_string(window) + "/" + std::string{part});
}

// Tears the tabs saved as torn off out of `origin` again, each window where it was.
void restoreDetached(flecs::entity origin, const Persist& persist, const SettingsStore& store) {
  const int count = store.get<int>(keyOf(persist, "detached/count")).value_or(0);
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
    wanted[keyOf(persist, "detached/count")] = SettingCodec<int>::encode(static_cast<int>(windows.size()));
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
  for (const std::string& key : store.keys(keyOf(persist, "detached/"))) {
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
        const auto claimed = store.get<std::vector<std::string>>(keyOf(*persist, "order"));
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
  const Tabs tabs = entity.get<Tabs>();  // a copy: restoring changes it
  if (tabs.reorderable || tabs.detachable) {
    if (const auto saved = store.get<std::vector<std::string>>(keyOf(persist, "order"))) {
      takeBackMovedTabs(entity, *saved, store);
      const std::vector<int> order = savedOrder(keysOf(entity.get<Tabs>()), *saved);
      if (!std::ranges::is_sorted(order)) {
        detail::reorderTabs(entity, order);
      }
    }
  }
  if (tabs.detachable) {
    restoreDetached(entity, persist, store);
  }
  if (const auto selected = store.value(keyOf(persist, "selected"))) {
    const std::vector<std::string> keys = keysOf(entity.get<Tabs>());
    const auto found = std::ranges::find(keys, *selected);
    if (found != keys.end()) {
      entity.ensure<Tabs>().selected = static_cast<int>(found - keys.begin());
      entity.modified<Tabs>();
    }
  }
}

void restoreEntity(flecs::entity entity, const SettingsStore& store, flecs::entity mainRoot, glm::vec2 mainViewport) {
  const Persist persist = entity.get<Persist>();  // a copy: components are added below
  if (entity.has<NativeWindow>()) {
    const auto position = store.get<glm::vec2>(keyOf(persist, "position"));
    const auto size = store.get<glm::vec2>(keyOf(persist, "size"));
    const auto maximized = store.get<bool>(keyOf(persist, "maximized"));
    const auto fullscreen = store.get<bool>(keyOf(persist, "fullscreen"));
    if (position || size || maximized || fullscreen) {
      NativeWindow& window = entity.ensure<NativeWindow>();
      if (position) {
        window.position = *position;
      }
      if (size && size->x >= 1.0F && size->y >= 1.0F) {
        window.size = *size;
      }
      window.maximized = maximized.value_or(window.maximized);
      window.fullscreen = fullscreen.value_or(window.fullscreen);
      entity.modified<NativeWindow>();
    }
  } else if (entity.has<Transform2D>() && placedFreely(entity)) {
    if (auto position = store.get<glm::vec2>(keyOf(persist, "position"))) {
      // Inside the main window, which may be smaller than last time.
      if (entity.parent() == mainRoot && mainViewport.x > 0.0F && mainViewport.y > 0.0F) {
        *position = glm::clamp(*position, glm::vec2{0.0F}, glm::max(mainViewport - kKeepVisible, glm::vec2{0.0F}));
      }
      entity.ensure<Transform2D>().position = *position;
      entity.modified<Transform2D>();
    }
  }
  if (const ScrollContainer* scroll = entity.try_get<ScrollContainer>(); scroll != nullptr) {
    if (const auto offset = store.get<glm::vec2>(keyOf(persist, "scroll")); offset && *offset != scroll->offset) {
      entity.set<PendingScroll>({.offset = glm::max(*offset, glm::vec2{0.0F}), .shown = scroll->offset});
    }
  }
  if (entity.has<Tabs>()) {
    restoreTabs(entity, persist, store);
  }
  if (const TextField* field = entity.try_get<TextField>(); field != nullptr && !field->password) {
    if (auto text = store.value(keyOf(persist, "text")); text && *text != field->text()) {
      TextField& f = entity.ensure<TextField>();
      f.editor.setText(std::move(*text));
      f.revealCaret = true;
      entity.modified<TextField>();
    }
  }
  if (entity.has<DockSpace>()) {
    if (const auto saved = store.get<std::vector<std::string>>(keyOf(persist, "layout")); saved && !saved->empty()) {
      detail::restoreDockLayout(entity, *saved);
    }
  }
  if (entity.has<SplitPane>()) {
    if (const auto saved = store.get<std::vector<std::string>>(keyOf(persist, "ratios")); saved && !saved->empty()) {
      std::vector<float> ratios;
      for (const std::string& text : *saved) {
        char* end = nullptr;
        const float r = std::strtof(text.c_str(), &end);
        ratios.push_back(end != text.c_str() && std::isfinite(r) && r > 0.0F ? r : 1.0F);
      }
      entity.ensure<SplitPane>().ratios = std::move(ratios);
      entity.modified<SplitPane>();
    }
  }
  if (const ResizeHandle* handle = entity.try_get<ResizeHandle>(); handle != nullptr) {
    const ResizeHandle resize = *handle;
    const flecs::entity target = resizeTarget(entity, resize);
    if (const auto size = store.get<glm::vec2>(keyOf(persist, "size")); size && detail::alive(target)) {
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
}

void saveEntity(flecs::entity entity, const Persist& persist, SettingsStore& store) {
  if (const NativeWindow* window = entity.try_get<NativeWindow>(); window != nullptr) {
    // Maximized or in full screen: the place and size it returns to stay saved.
    if (!window->maximized && !window->fullscreen) {
      if (window->position) {
        store.set(keyOf(persist, "position"), *window->position);
      }
      store.set(keyOf(persist, "size"), window->size);
    }
    if (!window->fullscreen) {
      store.set(keyOf(persist, "maximized"), window->maximized);  // what it returns to
    }
    store.set(keyOf(persist, "fullscreen"), window->fullscreen);
  } else if (const Transform2D* transform = entity.try_get<Transform2D>(); transform != nullptr && placedFreely(entity)) {
    store.set(keyOf(persist, "position"), transform->position);
  }
  if (const ScrollContainer* scroll = entity.try_get<ScrollContainer>();
      scroll != nullptr && !entity.has<PendingScroll>()) {  // waiting: the saved value stays
    store.set(keyOf(persist, "scroll"), scroll->destination());
  }
  if (const Tabs* tabs = entity.try_get<Tabs>(); tabs != nullptr) {
    if (tabs->reorderable || tabs->detachable) {
      store.set(keyOf(persist, "order"), keysOf(*tabs));
    }
    if (tabs->selected >= 0 && tabs->selected < static_cast<int>(tabs->labels.size())) {
      store.setValue(keyOf(persist, "selected"), tabKey(*tabs, static_cast<std::size_t>(tabs->selected)));
    }
    if (tabs->detachable) {
      saveDetached(entity, persist, store);
    }
  }
  if (const TextField* field = entity.try_get<TextField>(); field != nullptr && !field->password) {
    store.setValue(keyOf(persist, "text"), field->text());  // never a password
  }
  if (entity.has<DockSpace>()) {
    if (const std::vector<std::string> layout = detail::saveDockLayout(entity); !layout.empty()) {
      store.set(keyOf(persist, "layout"), layout);
    }
  }
  if (const SplitPane* split = entity.try_get<SplitPane>(); split != nullptr && !split->ratios.empty()) {
    std::vector<std::string> ratios;
    for (const float r : split->ratios) {
      char text[32];
      std::snprintf(text, sizeof text, "%.6g", static_cast<double>(r));
      ratios.emplace_back(text);
    }
    store.set(keyOf(persist, "ratios"), ratios);
  }
  if (const ResizeHandle* resize = entity.try_get<ResizeHandle>(); resize != nullptr) {
    const flecs::entity target = resizeTarget(entity, *resize);
    const LayoutItem* item = detail::alive(target) ? target.try_get<LayoutItem>() : nullptr;
    if (item != nullptr) {
      const auto fixed = [](const SizeRule& rule) {
        return rule.kind == SizeRule::Kind::Fixed ? rule.value : 0.0F;
      };
      const glm::vec2 size{resize->horizontal ? fixed(item->width) : 0.0F,
                           resize->vertical ? fixed(item->height) : 0.0F};
      if (size != glm::vec2{0.0F}) {
        store.set(keyOf(persist, "size"), size);
      }
    }
  }
}

}  // namespace

void registerPersistenceComponents(flecs::world& world) {
  world.component<Persist>();
  world.component<PersistRestored>();
  world.component<PendingScroll>();
}

WindowConfig restoredWindowConfig(const SettingsStore& store, std::string_view key, WindowConfig config) {
  const std::string prefix{key};
  if (const auto size = store.get<glm::vec2>(prefix + "/size"); size && size->x >= 1.0F && size->y >= 1.0F) {
    config.width = static_cast<int>(std::lround(size->x));
    config.height = static_cast<int>(std::lround(size->y));
  }
  if (const auto position = store.get<glm::vec2>(prefix + "/position")) {
    config.position = *position;
  }
  config.maximized = store.get<bool>(prefix + "/maximized").value_or(config.maximized);
  config.fullscreen = store.get<bool>(prefix + "/fullscreen").value_or(config.fullscreen);
  return config;
}

void saveWindowGeometry(const IWindow& window, SettingsStore& store, std::string_view key) {
  if (!window.isVisible()) {
    return;  // minimized: its geometry is not the one to come back to
  }
  const FramebufferSize pixels = window.framebufferSize();
  const float scale = window.contentScale() > 0.0F ? window.contentScale() : 1.0F;
  if (pixels.width <= 0 || pixels.height <= 0) {
    return;
  }
  const std::string prefix{key};
  const bool maximized = window.isMaximized();
  const bool fullscreen = window.isFullscreen();
  if (!fullscreen) {
    store.set(prefix + "/maximized", maximized);  // what it returns to
  }
  store.set(prefix + "/fullscreen", fullscreen);
  if (maximized || fullscreen) {
    return;  // the place and size it returns to stay saved
  }
  store.set(prefix + "/position", window.screenPosition());
  store.set(prefix + "/size",
            glm::round(glm::vec2{static_cast<float>(pixels.width), static_cast<float>(pixels.height)} / scale));
}

void restorePersisted(flecs::world world, const SettingsStore& store, flecs::entity mainRoot, glm::vec2 mainViewport) {
  std::vector<flecs::entity> fresh;
  world.each([&](flecs::entity entity, const Persist&) {
    if (!entity.has<PersistRestored>()) {
      fresh.push_back(entity);
    }
  });
  for (const flecs::entity entity : fresh) {
    // One key, one entity: two would overwrite each other's saved state every frame.
    const std::string& key = entity.get<Persist>().key;
    world.each([&](flecs::entity other, const Persist& persist) {
      if (other != entity && other.has<PersistRestored>() && persist.key == key) {
        std::fprintf(stderr, "plum: Persist key \"%s\" is on two entities (%llu and %llu); they overwrite each other's saved state\n",
                     key.c_str(), static_cast<unsigned long long>(other.id()), static_cast<unsigned long long>(entity.id()));
      }
    });
    restoreEntity(entity, store, mainRoot, mainViewport);
    entity.add<PersistRestored>();
  }
}

bool applyPendingScrolls(flecs::world world, float seconds) {
  std::vector<flecs::entity> pending;
  world.each([&](flecs::entity entity, const PendingScroll&) { pending.push_back(entity); });
  bool applied = false;
  for (const flecs::entity entity : pending) {
    PendingScroll wait = entity.get<PendingScroll>();
    if (wait.since < 0.0F) {
      wait.since = seconds;
      entity.ensure<PendingScroll>().since = seconds;
    }
    const ScrollContainer* scroll = entity.try_get<ScrollContainer>();
    if (scroll == nullptr || scroll->destination() != wait.shown) {
      entity.remove<PendingScroll>();  // scrolled by the user or code first: theirs wins
      continue;
    }
    // Far enough to scroll there (half a pixel of rounding allowed), or waited long enough:
    // as far as the content goes now.
    const float waited = seconds - wait.since;
    if (glm::any(glm::lessThan(scroll->maxOffset() + 0.5F, wait.offset)) && waited < kScrollWaitSeconds) {
      requestFrame(world, kScrollWaitSeconds - waited);  // the frame that gives up waiting
      continue;
    }
    ScrollContainer& s = entity.ensure<ScrollContainer>();
    s.offset = glm::min(wait.offset, s.maxOffset());
    s.target = s.offset;
    s.animating = false;
    entity.modified<ScrollContainer>();
    entity.remove<PendingScroll>();
    markLayoutDirty(entity);
    applied = true;
  }
  return applied;
}

void savePersisted(flecs::world world, SettingsStore& store) {
  world.each([&](flecs::entity entity, const Persist& persist) {
    if (entity.has<PersistRestored>()) {
      saveEntity(entity, persist, store);
    }
  });
}

}  // namespace plum
