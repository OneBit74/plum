// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/persistence.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

#include "describe.hpp"
#include "persist_kinds.hpp"
#include "plum/core/message.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"

namespace plum {
namespace {

// World singleton: what else keeps view state (addPersistKind()).
struct PersistKinds {
  std::vector<detail::PersistKind> kinds;
};

// Calls `visit(kind)` for each kind the entity is of.
template <typename Visit>
void eachKindOf(flecs::entity entity, const Visit& visit) {
  if (const PersistKinds* added = entity.world().try_get<PersistKinds>(); added != nullptr) {
    for (const detail::PersistKind& kind : added->kinds) {
      if (kind.matches(entity)) {
        visit(kind);
      }
    }
  }
}

// How much of a restored free-standing window stays inside the main window at least.
constexpr float kKeepVisible = 48.0F;

// Whether the entity's position is its own to keep: neither layout nor its kind places it (a
// resize grip sits where its target's corner is).
bool placedFreely(flecs::entity entity) {
  const flecs::entity parent = entity.parent();
  const bool laidOut = parent.is_valid() && parent.has<LayoutContainer>() && !entity.has<Floating>();
  if (laidOut) {
    return false;
  }
  bool placed = false;
  eachKindOf(entity, [&](const detail::PersistKind& kind) { placed = placed || kind.placed; });
  return !placed;
}

void restoreEntity(flecs::entity entity, const SettingsStore& store, flecs::entity mainRoot, glm::vec2 mainViewport) {
  // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): what it refers to moves
  const Persist persist = entity.get<Persist>();  // a copy: components are added below
  if (entity.has<NativeWindow>()) {
    const auto position = store.get<glm::vec2>(detail::persistKey(persist, "position"));
    const auto size = store.get<glm::vec2>(detail::persistKey(persist, "size"));
    const auto maximized = store.get<bool>(detail::persistKey(persist, "maximized"));
    const auto fullscreen = store.get<bool>(detail::persistKey(persist, "fullscreen"));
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
    if (auto position = store.get<glm::vec2>(detail::persistKey(persist, "position"))) {
      // Inside the main window, which may be smaller than last time.
      if (entity.parent() == mainRoot && mainViewport.x > 0.0F && mainViewport.y > 0.0F) {
        *position = glm::clamp(*position, glm::vec2{0.0F}, glm::max(mainViewport - kKeepVisible, glm::vec2{0.0F}));
      }
      entity.ensure<Transform2D>().position = *position;
      entity.modified<Transform2D>();
    }
  }
  if (const ScrollState* scroll = entity.try_get<ScrollState>(); scroll != nullptr) {
    if (const auto offset = store.get<glm::vec2>(detail::persistKey(persist, "scroll")); offset && *offset != scroll->offset) {
      entity.set<PendingScroll>({.offset = glm::max(*offset, glm::vec2{0.0F}), .shown = scroll->offset});
    }
  }
  if (const TextField* field = entity.try_get<TextField>(); field != nullptr && !field->password && !field->readOnly) {
    if (auto text = store.value(detail::persistKey(persist, "text")); text && *text != field->text) {
      TextField& f = entity.ensure<TextField>();
      f.text = std::move(*text);
      entity.modified<TextField>();
    }
  }
  eachKindOf(entity, [&](const detail::PersistKind& kind) { kind.restore(entity, persist, store); });
}

void saveEntity(flecs::entity entity, const Persist& persist, SettingsStore& store) {
  if (const NativeWindow* window = entity.try_get<NativeWindow>(); window != nullptr) {
    // Maximized or in full screen: the place and size it returns to stay saved.
    if (!window->maximized && !window->fullscreen) {
      if (window->position) {
        store.set(detail::persistKey(persist, "position"), *window->position);
      }
      store.set(detail::persistKey(persist, "size"), window->size);
    }
    if (!window->fullscreen) {
      store.set(detail::persistKey(persist, "maximized"), window->maximized);  // what it returns to
    }
    store.set(detail::persistKey(persist, "fullscreen"), window->fullscreen);
  } else if (const Transform2D* transform = entity.try_get<Transform2D>(); transform != nullptr && placedFreely(entity)) {
    store.set(detail::persistKey(persist, "position"), transform->position);
  }
  if (const ScrollState* scroll = entity.try_get<ScrollState>();
      scroll != nullptr && !entity.has<PendingScroll>()) {  // waiting: the saved value stays
    store.set(detail::persistKey(persist, "scroll"), scroll->destination());
  }
  if (const TextField* field = entity.try_get<TextField>(); field != nullptr && field->password) {
    store.remove(detail::persistKey(persist, "text"));  // an older version may have saved it
  } else if (field != nullptr && !field->readOnly) {
    store.setValue(detail::persistKey(persist, "text"), field->text);  // never a password
  }
  eachKindOf(entity, [&](const detail::PersistKind& kind) { kind.save(entity, persist, store); });
}

}  // namespace

std::string detail::persistKey(const Persist& persist, std::string_view part) {
  std::string key = persist.key;
  key += '/';
  key += part;
  return key;
}

void detail::addPersistKind(const flecs::world& world, const PersistKind& kind) {
  std::vector<PersistKind>& kinds = world.ensure<PersistKinds>().kinds;
  if (std::ranges::none_of(kinds, [&](const PersistKind& k) { return k.restore == kind.restore && k.save == kind.save; })) {
    kinds.push_back(kind);
  }
}

void registerPersistenceComponents(const flecs::world& world) {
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

void saveWindowGeometry(const IWindow& window, SettingsStore& store, std::string_view key, bool placed) {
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
  if (placed) {
    store.set(prefix + "/position", window.screenPosition());
  } else {
    static_cast<void>(store.get<glm::vec2>(prefix + "/position"));  // used: kept for a run that has places
  }
  store.set(prefix + "/size",
            glm::round(glm::vec2{static_cast<float>(pixels.width), static_cast<float>(pixels.height)} / scale));
}

void restorePersisted(const flecs::world& world, const SettingsStore& store, flecs::entity mainRoot, glm::vec2 mainViewport) {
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
        detail::say(MessageLevel::Warning, "plum", "Persist key \"%s\" is on two entities (%llu and %llu); they overwrite each other's saved state",
                    key.c_str(), static_cast<unsigned long long>(other.id()), static_cast<unsigned long long>(entity.id()));
      }
    });
    restoreEntity(entity, store, mainRoot, mainViewport);
    entity.add<PersistRestored>();
  }
}

bool applyPendingScrolls(const flecs::world& world, double seconds) {
  std::vector<flecs::entity> pending;
  world.each([&](flecs::entity entity, const PendingScroll&) { pending.push_back(entity); });
  bool applied = false;
  for (const flecs::entity entity : pending) {
    PendingScroll wait = entity.get<PendingScroll>();
    if (wait.since < 0.0F) {
      wait.since = seconds;
      entity.ensure<PendingScroll>().since = seconds;
    }
    const ScrollState* scroll = entity.try_get<ScrollState>();
    if (scroll == nullptr || scroll->destination() != wait.shown) {
      entity.remove<PendingScroll>();  // scrolled by the user or code first: theirs wins
      continue;
    }
    // Far enough to scroll there (half a pixel of rounding allowed), or waited long enough:
    // as far as the content goes now.
    const auto waited = static_cast<float>(seconds - wait.since);
    if (glm::any(glm::lessThan(scroll->maxOffset() + 0.5F, wait.offset)) && waited < kScrollWaitSeconds) {
      requestFrame(world, kScrollWaitSeconds - waited);  // the frame that gives up waiting
      continue;
    }
    ScrollState& s = entity.ensure<ScrollState>();
    s.offset = glm::min(wait.offset, s.maxOffset());
    s.target = s.offset;
    s.animating = false;
    entity.modified<ScrollState>();
    entity.remove<PendingScroll>();
    markLayoutDirty(entity);
    applied = true;
  }
  return applied;
}

void savePersisted(const flecs::world& world, SettingsStore& store) {
  world.each([&](flecs::entity entity, const Persist& persist) {
    if (entity.has<PersistRestored>()) {
      saveEntity(entity, persist, store);
    }
  });
}

void detail::describePersistence(const flecs::world& world) {
  as<Persist>(world, kEditable).member(&Persist::key, "key").member(&Persist::selection, "selection");
  internal<PersistRestored, PendingScroll>(world);
  inGroup<Persist>(world, ComponentGroup::Other);
}

}  // namespace plum
