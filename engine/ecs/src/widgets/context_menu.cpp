// ContextMenu: a popup menu where the user asks for one (right click, Shift+F10, Menu key).
#include "widget_parts.hpp"

#include <algorithm>

#include "engine/ecs/components.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/scene.hpp"

namespace engine {

using namespace detail;

namespace {

void close(flecs::entity menu, bool restoreFocus) {
  ContextMenu& m = menu.ensure<ContextMenu>();
  if (!m.open) {
    return;
  }
  m.open = false;
  m.restore = restoreFocus;
  menu.modified<ContextMenu>();
}

bool enabled(const ContextMenu& m, int index) {
  return index >= 0 && index < static_cast<int>(m.items.size()) && m.items[static_cast<std::size_t>(index)].enabled;
}

void choose(flecs::entity menu, int index) {
  if (!enabled(menu.get<ContextMenu>(), index)) {
    return;
  }
  close(menu, true);
  menu.emit<MenuChosen>({index});
}

// The next enabled item from `from` in `step` direction (wrapping), or -1.
int nextEnabled(const ContextMenu& m, int from, int step) {
  const int count = static_cast<int>(m.items.size());
  for (int i = 1; i <= count; ++i) {
    const int index = (((from + (step * i)) % count) + count) % count;
    if (enabled(m, index)) {
      return index;
    }
  }
  return -1;
}

flecs::entity focusedEntity(flecs::world world) {
  flecs::entity found;
  world.query_builder().with<Focused>().build().each([&](flecs::entity e) { found = e; });
  return found;
}

MenuRowStyle rowStyle(flecs::entity menu) {
  const ContextMenu& m = menu.get<ContextMenu>();
  return {.size = m.size > 0.0F ? m.size : themeOf(menu.world()).textSize};
}

flecs::entity createPopup(flecs::entity menu) {
  const ContextMenu& m = menu.get<ContextMenu>();
  const flecs::entity popup = makePopup(menu, std::nullopt)
                                  .set<ContextMenuPopup>({menu})
                                  .add<Focusable>()
                                  .add<NoFocusRing>();
  const MenuRowStyle style = rowStyle(menu);
  for (int i = 0; i < static_cast<int>(m.items.size()); ++i) {
    const flecs::entity row = makeMenuRow(popup, m.items[static_cast<std::size_t>(i)].label, false, style)
                                  .set<ContextMenuItem>({i});
    onClick(row, [menu, i](flecs::entity) { choose(menu, i); });
  }
  popup.observe<KeyInput>([menu](KeyInput& input) {
    if (input.event.action == KeyAction::Release) {
      return;
    }
    ContextMenu& state = menu.ensure<ContextMenu>();
    switch (input.event.key) {
      case Key::Up:
      case Key::Down: {
        const int step = input.event.key == Key::Up ? -1 : 1;
        const int from = state.highlighted >= 0 ? state.highlighted : (step > 0 ? -1 : static_cast<int>(state.items.size()));
        state.highlighted = nextEnabled(state, from, step);
        menu.modified<ContextMenu>();
        break;
      }
      case Key::Home:
        state.highlighted = nextEnabled(state, -1, 1);
        break;
      case Key::End:
        state.highlighted = nextEnabled(state, static_cast<int>(state.items.size()), -1);
        break;
      case Key::Enter:
      case Key::Space:
        choose(menu, state.highlighted);
        break;
      case Key::Escape:
        close(menu, true);
        break;
      default:
        return;  // other keys (Tab...) go on
    }
    input.handled = true;
  });
  // Focus went elsewhere (a click outside, Tab): close without taking it back.
  popup.observe<FocusLost>([menu] { close(menu, false); });
  requestFocus(menu.world(), popup);
  return popup;
}

}  // namespace

void openContextMenu(flecs::entity menu, glm::vec2 at) {
  ContextMenu& m = menu.ensure<ContextMenu>();
  if (m.items.empty()) {
    return;
  }
  if (!m.open) {
    m.restoreFocus = focusedEntity(menu.world());
  }
  m.open = true;
  m.at = at;
  m.highlighted = -1;
  m.restore = false;
  if (alive(m.popup)) {
    m.popup.destruct();  // reopened elsewhere: a fresh popup at the new place
    m.popup = flecs::entity{};
  }
  menu.modified<ContextMenu>();
}

namespace detail {

void setUpContextMenu(flecs::entity menu) {
  menu.add<ContextMenuReady>();
  menu.observe<ContextRequested>([menu](ContextRequested& request) {
    if (menu.get<ContextMenu>().items.empty()) {
      return;
    }
    openContextMenu(menu, request.position);
    request.handled = true;
  });
}

void updateContextMenu(flecs::entity menu, const IRenderer& renderer) {
  // A hidden owner closes its menu.
  if (menu.get<ContextMenu>().open) {
    for (flecs::entity e = menu; e.id() != 0; e = e.parent()) {
      if (e.has<Hidden>()) {
        close(menu, false);
        break;
      }
    }
  }
  const ContextMenu& m = menu.get<ContextMenu>();
  if (m.open && !alive(m.popup)) {
    const flecs::entity popup = createPopup(menu);
    menu.ensure<ContextMenu>().popup = popup;
    menu.modified<ContextMenu>();
  } else if (!m.open && alive(m.popup)) {
    m.popup.destruct();
    ContextMenu& state = menu.ensure<ContextMenu>();
    state.popup = flecs::entity{};
    if (state.restore && alive(state.restoreFocus)) {
      requestFocus(menu.world(), state.restoreFocus);
    }
    state.restore = false;
    menu.modified<ContextMenu>();
  }
  const ContextMenu& now = menu.get<ContextMenu>();
  if (!alive(now.popup)) {
    return;
  }
  const MenuRowStyle style = rowStyle(menu);
  now.popup.children([&](flecs::entity row) {
    if (const ContextMenuItem* item = row.try_get<ContextMenuItem>()) {
      styleMenuRow(row, item->index == now.highlighted, enabled(now, item->index), style);
    }
  });
  updateLayout(now.popup, glm::vec2{0.0F}, renderer);
  placePopup(now.popup, now.at, now.at, renderer);
}

}  // namespace detail

}  // namespace engine
