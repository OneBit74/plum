#include "engine/ecs/persistence.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include "engine/ecs/components.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/native_window.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/widgets.hpp"
#include "widgets/widget_parts.hpp"

namespace engine {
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

void restoreTabs(flecs::entity entity, const Persist& persist, const SettingsStore& store) {
  const Tabs& tabs = entity.get<Tabs>();
  if (tabs.reorderable || tabs.detachable) {
    if (const auto saved = store.get<std::vector<std::string>>(keyOf(persist, "order"))) {
      const std::vector<int> order = savedOrder(tabs.labels, *saved);
      if (!std::ranges::is_sorted(order)) {
        detail::reorderTabs(entity, order);
      }
    }
  }
  if (const auto selected = store.value(keyOf(persist, "selected"))) {
    const std::vector<std::string>& labels = entity.get<Tabs>().labels;
    const auto found = std::ranges::find(labels, *selected);
    if (found != labels.end()) {
      entity.ensure<Tabs>().selected = static_cast<int>(found - labels.begin());
      entity.modified<Tabs>();
    }
  }
}

void restoreEntity(flecs::entity entity, const SettingsStore& store, flecs::entity mainRoot, glm::vec2 mainViewport) {
  const Persist persist = entity.get<Persist>();  // a copy: components are added below
  if (entity.has<NativeWindow>()) {
    const auto position = store.get<glm::vec2>(keyOf(persist, "position"));
    const auto size = store.get<glm::vec2>(keyOf(persist, "size"));
    if (position || size) {
      NativeWindow& window = entity.ensure<NativeWindow>();
      if (position) {
        window.position = *position;
      }
      if (size && size->x >= 1.0F && size->y >= 1.0F) {
        window.size = *size;
      }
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
    if (window->position) {
      store.set(keyOf(persist, "position"), *window->position);
    }
    store.set(keyOf(persist, "size"), window->size);
  } else if (const Transform2D* transform = entity.try_get<Transform2D>(); transform != nullptr && placedFreely(entity)) {
    store.set(keyOf(persist, "position"), transform->position);
  }
  if (const ScrollContainer* scroll = entity.try_get<ScrollContainer>();
      scroll != nullptr && !entity.has<PendingScroll>()) {  // waiting: the saved value stays
    store.set(keyOf(persist, "scroll"), scroll->destination());
  }
  if (const Tabs* tabs = entity.try_get<Tabs>(); tabs != nullptr) {
    if (tabs->reorderable || tabs->detachable) {
      store.set(keyOf(persist, "order"), tabs->labels);
    }
    if (tabs->selected >= 0 && tabs->selected < static_cast<int>(tabs->labels.size())) {
      store.setValue(keyOf(persist, "selected"), tabs->labels[static_cast<std::size_t>(tabs->selected)]);
    }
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
    restoreEntity(entity, store, mainRoot, mainViewport);
    entity.add<PersistRestored>();
  }
}

bool applyPendingScrolls(flecs::world world) {
  std::vector<flecs::entity> pending;
  world.each([&](flecs::entity entity, const PendingScroll&) { pending.push_back(entity); });
  bool applied = false;
  for (const flecs::entity entity : pending) {
    const PendingScroll wait = entity.get<PendingScroll>();
    const ScrollContainer* scroll = entity.try_get<ScrollContainer>();
    if (scroll == nullptr || scroll->destination() != wait.shown) {
      entity.remove<PendingScroll>();  // scrolled by the user or code first: theirs wins
      continue;
    }
    // Far enough to scroll there (half a pixel of rounding allowed).
    if (glm::any(glm::lessThan(scroll->maxOffset() + 0.5F, wait.offset))) {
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

}  // namespace engine
