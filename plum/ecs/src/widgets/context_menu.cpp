// SPDX-License-Identifier: MPL-2.0
// ContextMenu: a popup menu where the user asks for one (right click, Shift+F10, Menu key),
// with separators and submenus.
//
// Levels: 0 is the top menu (ContextMenu::popup, ::highlighted), level k > 0 the open
// submenu ContextMenu::submenus[k - 1]. Event handlers only change this state; popups are
// created, destroyed and placed in updateContextMenu() (flecs cannot create observers while
// an event is delivered, see HANDOFF "Event handlers and flecs").
#include "key_fallbacks.hpp"
#include "menu_parts.hpp"
#include "widget_parts.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/render/affine2d.hpp"

namespace plum {

using namespace detail;

namespace {

constexpr std::string_view kSubmenuArrow = "\xE2\x80\xBA";  // U+203A single right-pointing angle quotation mark
// The menu opened last (a world singleton): until its popup is made, and has the focus, keys come
// to it through a preview.
struct OpeningMenu {
  flecs::entity menu{};
};

constexpr float kSubmenuOverlap = 2.0F;  // a submenu overlaps its menu's edge by this much

// The items of a level (nullptr when the path no longer matches the items).
const std::vector<MenuItem>* itemsAt(flecs::entity menu, std::size_t level) {
  const std::vector<OpenSubmenu>& submenus = menu.get<ContextMenuState>().submenus;
  const std::vector<MenuItem>* items = &menu.get<ContextMenu>().items;
  for (std::size_t k = 0; k < level; ++k) {
    if (k >= submenus.size()) {
      return nullptr;
    }
    const int item = submenus[k].item;
    if (item < 0 || item >= static_cast<int>(items->size())) {
      return nullptr;
    }
    items = &(*items)[static_cast<std::size_t>(item)].submenu;
  }
  return items;
}

int& highlightAt(ContextMenuState& m, std::size_t level) {
  return level == 0 ? m.highlighted : m.submenus[level - 1].highlighted;
}

flecs::entity popupAt(const ContextMenuState& m, std::size_t level) {
  return level == 0 ? m.popup : m.submenus[level - 1].popup;
}

bool enabled(const std::vector<MenuItem>* items, int index) {
  return items != nullptr && index >= 0 && index < static_cast<int>(items->size()) &&
         (*items)[static_cast<std::size_t>(index)].enabled && !(*items)[static_cast<std::size_t>(index)].separator;
}

bool hasSubmenu(const std::vector<MenuItem>* items, int index) {
  return enabled(items, index) && !(*items)[static_cast<std::size_t>(index)].submenu.empty();
}

void clearPending(ContextMenuState& m) {
  m.pendingLevel = -1;
  m.pendingItem = -1;
}

// Opens the submenu of `item` at `level` (closing deeper ones); `highlightFirst` for the
// keyboard.
void openSubmenu(flecs::entity menu, std::size_t level, int item, bool highlightFirst) {
  ContextMenuState& m = menu.ensure<ContextMenuState>();
  const std::vector<MenuItem>* items = itemsAt(menu, level);
  if (!hasSubmenu(items, item)) {
    return;
  }
  m.submenus.resize(level);  // deeper ones close; their popups go in the next update
  highlightAt(m, level) = item;
  const std::vector<MenuItem>& inner = (*items)[static_cast<std::size_t>(item)].submenu;
  m.submenus.push_back({.item = item, .highlighted = highlightFirst ? nextEnabledItem(&inner, -1, 1) : -1});
  menu.modified<ContextMenuState>();
}

// A click (or Enter/Space) on an item: open its submenu, or choose it.
void activate(flecs::entity menu, std::size_t level, int index) {
  clearPending(menu.ensure<ContextMenuState>());  // a click acts at once
  const ContextMenuState& m = menu.get<ContextMenuState>();
  const std::vector<MenuItem>* items = itemsAt(menu, level);
  if (!enabled(items, index)) {
    return;
  }
  if (hasSubmenu(items, index)) {
    openSubmenu(menu, level, index, true);
    return;
  }
  std::vector<int> path;
  for (std::size_t k = 0; k < level; ++k) {
    path.push_back(m.submenus[k].item);
  }
  path.push_back(index);
  const MenuItem item = (*items)[static_cast<std::size_t>(index)];  // a copy: the handler may change them
  const flecs::entity focused = m.restoreFocus;
  closeMenu(menu, true);
  menuItemChosen(menu, item, std::move(path), focused);
}

MenuRowStyle rowStyle(flecs::entity menu) {
  const ContextMenu& m = menu.get<ContextMenu>();
  return {.size = m.textSize > 0.0F ? m.textSize : themeOf(menu.world()).textSize};
}

// A popup for `level` with a row per item.
flecs::entity createPopup(flecs::entity menu, std::size_t level) {
  const std::vector<MenuItem>* items = itemsAt(menu, level);
  const flecs::entity popup = makePopup(menu, std::nullopt).set<ContextMenuPopup>({menu, static_cast<int>(level)}).set<ContextMenuRows>({items != nullptr ? *items : std::vector<MenuItem>{}});
  const MenuRowStyle style = rowStyle(menu);
  const ShortcutStyle keys = shortcutStyleOf(menu.world());
  for (int i = 0; items != nullptr && i < static_cast<int>(items->size()); ++i) {
    const MenuItem& item = (*items)[static_cast<std::size_t>(i)];
    if (item.separator) {
      const flecs::entity line = menu.world().entity()
                                     .child_of(popup)
                                     .add<WidgetPart>()
                                     .set<LayoutContainer>({.padding = {8, 4, 8, 4}})
                                     .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
                                     .set<ContextMenuItem>({i, static_cast<int>(level)})
                                     .add<MenuSeparator>();
      menu.world().entity()
          .child_of(line)
          .add<WidgetPart>()
          .set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(1)})
          .set<BoxVisual>({})
          .set<Themed>({.box = ThemeColor::Border});
      continue;
    }
    const flecs::entity row = makeMenuRow(popup, item.label, item.checked, style)
                                  .set<ContextMenuItem>({i, static_cast<int>(level)});
    if (!item.submenu.empty()) {
      // A column of its own, so the arrow stands apart from the longest label.
      const flecs::entity arrow = menu.world().entity().child_of(row)
          .add<WidgetPart>()
          .set<LayoutItem>({SizeRule::fixed(std::round(style.size * 1.5F)), SizeRule::fit()})
          .set<TextVisual>({.text = std::string{kSubmenuArrow}, .size = style.size, .align = TextAlign::End});
      styleText(arrow, std::nullopt, ThemeColor::Text);
    } else if (const std::string shortcut = shortcutText(menuShortcut(item, keys), keys); !shortcut.empty()) {
      menu.world().entity().child_of(row).add<WidgetPart>().set<LayoutItem>({SizeRule::fixed(std::round(style.size)), SizeRule::fit()}).set<LayoutContainer>({});  // apart from the longest label
      const flecs::entity text = menu.world().entity().child_of(row).add<WidgetPart>().set<LayoutItem>({}).set<TextVisual>({.text = shortcut, .size = style.size});
      styleText(text, std::nullopt, ThemeColor::Text);
    }
    onClick(row, [menu, level, i](flecs::entity) {
      if (widgetOf<ContextMenu>(menu) != nullptr) {  // else the menu goes in the next update
        activate(menu, level, i);
      }
    });
  }
  if (level == 0) {
    // The top menu has the keyboard (presses on submenus leave it there: KeepsFocus).
    popup.add<Focusable>().add<NoFocusRing>();
    popup.observe<KeyInput>([menu](KeyInput& input) {
      if (widgetOf<ContextMenu>(menu) != nullptr) {
        onMenuKey(menu, input);
      }
    });
    // Focus went elsewhere (a click outside, Tab): close without taking it back.
    popup.observe<FocusLost>([menu] {
      if (widgetOf<ContextMenu>(menu) != nullptr) {
        closeMenu(menu, false);
      }
    });
    requestFocus(menu.world(), popup);
  }
  return popup;
}

// The row of `index` in a level's popup.
flecs::entity rowAt(flecs::entity popup, int index) {
  flecs::entity found;
  popup.children([&](flecs::entity row) {
    if (const ContextMenuItem* item = row.try_get<ContextMenuItem>(); item != nullptr && item->index == index) {
      found = row;
    }
  });
  return found;
}

std::optional<ClipRect> screenRect(flecs::entity e) {
  const WorldTransform2D* world = e.try_get<WorldTransform2D>();
  const LayoutRect* rect = e.try_get<LayoutRect>();
  if (world == nullptr || rect == nullptr) {
    return std::nullopt;
  }
  return transformedBounds(world->matrix, glm::vec2{0.0F}, rect->size);
}

// A submenu beside the row that opened it: to the right of its menu, or to the left when
// there is no room; moved up when it would leave the window at the bottom.
void placeSubmenu(flecs::entity popup, flecs::entity parentPopup, flecs::entity parentRow, const IRenderer& renderer) {
  const std::optional<ClipRect> menuRect = screenRect(parentPopup);
  const std::optional<ClipRect> row = screenRect(parentRow);
  const LayoutRect* size = popup.try_get<LayoutRect>();
  if (!menuRect || !row || size == nullptr) {
    return;
  }
  const glm::vec2 own = viewportOf(popup);  // the popup's window (several native windows)
  const glm::vec2 viewport = own.x > 0.0F ? own : renderer.viewportSize();
  const float padTop = popup.get<LayoutContainer>().padding.y;
  glm::vec2 at{menuRect->max.x - kSubmenuOverlap, row->min.y - padTop};
  if (viewport.x > 0.0F && at.x + size->size.x > viewport.x && menuRect->min.x - size->size.x >= 0.0F) {
    at.x = menuRect->min.x + kSubmenuOverlap - size->size.x;
  }
  if (viewport.y > 0.0F && at.y + size->size.y > viewport.y) {
    at.y = std::max(viewport.y - size->size.y, 0.0F);
  }
  placePopup(popup, at, at, renderer);  // converts to the popup parent's space
}

// Whether `p` lies in the triangle a, b, c (edges included).
bool inTriangle(glm::vec2 p, glm::vec2 a, glm::vec2 b, glm::vec2 c) {
  const auto side = [](glm::vec2 u, glm::vec2 v, glm::vec2 w) {
    return ((v.x - u.x) * (w.y - u.y)) - ((v.y - u.y) * (w.x - u.x));
  };
  const float d1 = side(a, b, p);
  const float d2 = side(b, c, p);
  const float d3 = side(c, a, p);
  const bool negative = d1 < 0.0F || d2 < 0.0F || d3 < 0.0F;
  const bool positive = d1 > 0.0F || d2 > 0.0F || d3 > 0.0F;
  return !(negative && positive);
}

// Whether the pointer, moving from `from` to `to`, heads for the submenu open beside
// `level`: `to` lies in the triangle from `from` to the submenu's near edge ("safe
// triangle"; a pointer that did not move aims at nothing).
bool aimingAtSubmenu(const ContextMenuState& m, std::size_t level, glm::vec2 from, glm::vec2 to) {
  constexpr float kMinMove = 0.5F;
  if (level >= m.submenus.size() || glm::distance(from, to) < kMinMove) {
    return false;
  }
  const std::optional<ClipRect> sub = screenRect(m.submenus[level].popup);
  const std::optional<ClipRect> menu = screenRect(popupAt(m, level));
  if (!sub || !menu) {
    return false;
  }
  const bool right = sub->min.x + sub->max.x >= menu->min.x + menu->max.x;
  const float edge = right ? sub->min.x : sub->max.x;
  return inTriangle(to, from, {edge, sub->min.y}, {edge, sub->max.y});
}

// What resting on `item` at `level` does to the submenus: open its own, or close the one
// beside it. False when it is already so.
bool switchesSubmenus(flecs::entity menu, std::size_t level, int item) {
  const ContextMenuState& m = menu.get<ContextMenuState>();
  const std::vector<MenuItem>* items = itemsAt(menu, level);
  if (hasSubmenu(items, item)) {
    return m.submenus.size() <= level || m.submenus[level].item != item;
  }
  return m.submenus.size() > level;
}

// Pointer hover: the highlight follows the hovered row at once (only when the hovered
// entity changed, so the keyboard keeps its highlight while the pointer rests); submenus
// switch after the pointer rested for submenuDelay, and not while it heads for the open
// submenu.
void followHover(flecs::entity menu) {
  const flecs::world world = menu.world();
  flecs::entity hovered;
  world.query_builder().with<Hovered>().build().each([&](flecs::entity e) { hovered = e; });
  const glm::vec2 pointer = world.has<PointerPosition>() ? world.get<PointerPosition>().position : glm::vec2{0.0F};
  const double now = widgetSeconds(world);
  ContextMenuState& m = menu.ensure<ContextMenuState>();
  const glm::vec2 from = m.aimFrom;
  m.aimFrom = pointer;
  if (hovered != m.lastHovered) {
    m.lastHovered = hovered;
    const ContextMenuItem* item = alive(hovered) ? hovered.try_get<ContextMenuItem>() : nullptr;
    const auto level = item != nullptr ? static_cast<std::size_t>(item->level) : 0;
    if (item != nullptr && level <= m.submenus.size() && popupAt(m, level) == hovered.parent()) {
      if (m.pendingLevel >= 0 && static_cast<std::size_t>(m.pendingLevel) < level) {
        clearPending(m);  // it reached the submenu: no switch
      }
      const bool switches = switchesSubmenus(menu, level, item->index);
      if (switches && aimingAtSubmenu(m, level, from, pointer)) {
        // On the way to the open submenu: the open row stays highlighted.
        m.pendingLevel = static_cast<int>(level);
        m.pendingItem = item->index;
        m.pendingSince = now;
      } else {
        highlightAt(m, level) = item->index;
        if (switches) {
          m.pendingLevel = static_cast<int>(level);
          m.pendingItem = item->index;
          m.pendingSince = now;
        } else if (m.pendingLevel >= static_cast<int>(level)) {
          clearPending(m);  // back on the open row
        }
      }
      menu.modified<ContextMenuState>();
    }
  }
  if (m.pendingLevel < 0) {
    return;
  }
  const auto level = static_cast<std::size_t>(m.pendingLevel);
  if (level > m.submenus.size()) {
    clearPending(m);  // its menu closed
    return;
  }
  if (aimingAtSubmenu(m, level, from, pointer)) {
    m.pendingSince = now;  // still heading for the submenu
  }
  const float delay = menu.get<ContextMenu>().submenuDelay;
  const auto waited = static_cast<float>(now - m.pendingSince);
  if (waited < delay) {
    requestFrame(world, delay - waited);
    return;
  }
  const int item = m.pendingItem;
  clearPending(m);
  highlightAt(m, level) = item;
  if (hasSubmenu(itemsAt(menu, level), item)) {
    if (switchesSubmenus(menu, level, item)) {
      openSubmenu(menu, level, item, false);
    }
  } else {
    m.submenus.resize(level);  // a plain item closes the submenus beside it
  }
  menu.modified<ContextMenuState>();
}

// Whether the open popups were made for the menu's present items, but for what is updated in
// place.
bool showsItems(flecs::entity menu) {
  const ContextMenuState& m = menu.get<ContextMenuState>();
  for (std::size_t level = 0; level <= m.submenus.size(); ++level) {
    const flecs::entity popup = popupAt(m, level);
    const std::vector<MenuItem>* items = itemsAt(menu, level);
    if (items == nullptr || (level > 0 && items->empty()) || (alive(popup) && !sameRows(popup.get<ContextMenuRows>().items, *items))) {
      return false;
    }
  }
  return true;
}

// Other items while it is open: the menu again at the same place, closed if nothing is left.
void reopenMenu(flecs::entity menu) {
  const flecs::entity back = menu.get<ContextMenuState>().restoreFocus;
  if (menu.get<ContextMenu>().items.empty()) {
    closeMenu(menu, true);
    return;
  }
  openContextMenu(menu, menu.get<ContextMenuState>().at);
  menu.ensure<ContextMenuState>().restoreFocus = back;
}

// Keys and characters between a menu's opening and its popup's being made (the rest of that
// frame's input) are the menu's, not those of what has the focus until then.
bool keyForOpeningMenu(ComingInput& input) {
  const OpeningMenu* opening = input.root.world().try_get<OpeningMenu>();
  const flecs::entity menu = opening != nullptr ? opening->menu : flecs::entity{};
  if (widgetOf<ContextMenu>(menu) == nullptr) {
    return false;
  }
  const ContextMenuState& state = menu.get<ContextMenuState>();
  if (!state.open || alive(state.popup) || !isWithin(menu, input.root) || (input.modal.is_valid() && !isWithin(menu, input.modal))) {
    return false;
  }
  if (input.key == nullptr) {
    return true;  // a character: a menu takes none
  }
  if (input.key->action == KeyAction::Release) {
    return false;  // for who heard it pressed
  }
  if (input.key->key == Key::Tab) {
    return true;
  }
  if (input.key->action == KeyAction::Press) {
    emitUserAction(menu);
  }
  KeyInput key{*input.key};
  onMenuKey(menu, key);
  if (!key.handled) {
    input.instead = topOf(menu);  // where the popup will be
  }
  return key.handled;
}

// Destroys popups no longer part of the open levels, creates the missing ones.
void syncPopups(flecs::entity menu) {
  std::vector<flecs::entity> keep;
  if (menu.get<ContextMenuState>().open && !showsItems(menu)) {
    reopenMenu(menu);
  }
  {
    ContextMenuState& m = menu.ensure<ContextMenuState>();
    if (m.open && !alive(m.popup)) {
      m.popup = flecs::entity{};
    }
    for (OpenSubmenu& sub : m.submenus) {
      if (!alive(sub.popup)) {
        sub.popup = flecs::entity{};
      }
    }
  }
  if (menu.get<ContextMenuState>().open && !menu.get<ContextMenuState>().popup.is_valid()) {
    const flecs::entity popup = createPopup(menu, 0);
    menu.ensure<ContextMenuState>().popup = popup;
  }
  for (std::size_t k = 0; k < menu.get<ContextMenuState>().submenus.size(); ++k) {
    if (!menu.get<ContextMenuState>().submenus[k].popup.is_valid()) {
      const flecs::entity popup = createPopup(menu, k + 1);
      menu.ensure<ContextMenuState>().submenus[k].popup = popup;
    }
  }
  const ContextMenuState& m = menu.get<ContextMenuState>();
  if (m.open) {
    keep.push_back(m.popup);
    for (const OpenSubmenu& sub : m.submenus) {
      keep.push_back(sub.popup);
    }
  }
  std::vector<flecs::entity> stale;
  menu.world().each([&](flecs::entity e, const ContextMenuPopup& p) {
    if (p.owner == menu && std::ranges::find(keep, e) == keep.end()) {
      stale.push_back(e);
    }
  });
  for (const flecs::entity e : stale) {
    e.destruct();
  }
}

}  // namespace

void openContextMenu(flecs::entity menu, glm::vec2 at) {
  ContextMenuState& m = menu.ensure<ContextMenuState>();
  if (menu.get<ContextMenu>().items.empty()) {
    return;
  }
  if (!m.open) {
    m.restoreFocus = focusedInWindowOf(menu);
  }
  m.open = true;
  m.at = at;
  m.highlighted = -1;
  m.submenus.clear();
  m.restore = false;
  clearPending(m);
  // Reopened elsewhere: a fresh popup at the new place (the old one goes in the update).
  m.popup = flecs::entity{};
  menu.modified<ContextMenuState>();
  menu.world().get_world().ensure<OpeningMenu>().menu = flecs::entity{menu.world().get_world(), menu.id()};
}

namespace detail {

void registerContextMenus(const flecs::world& world) {
  registerWidget<ContextMenu, ContextMenuReady, ContextMenuState>(world, WidgetUse::Attached);
  world.component<MenuChosen>();
  world.component<ContextMenuPopup>();
  world.component<ContextMenuItem>();
  world.component<ContextMenuRows>();
  world.component<MenuSeparator>();
  world.component<OpenSubmenu>();
  world.component<OpeningMenu>();
  if (!world.has<OpeningMenu>()) {
    world.set<OpeningMenu>({});
  }
  addInputPreview(world, keyForOpeningMenu);
}

bool sameRows(const std::vector<MenuItem>& before, const std::vector<MenuItem>& after) {
  return std::ranges::equal(before, after, [](const MenuItem& a, const MenuItem& b) {
    return a.label == b.label && a.separator == b.separator && a.shortcut == b.shortcut && a.role == b.role &&
           sameRows(a.submenu, b.submenu);
  });
}

void closeMenu(flecs::entity menu, bool restoreFocus) {
  ContextMenuState& m = menu.ensure<ContextMenuState>();
  if (!m.open) {
    return;
  }
  m.open = false;
  m.restore = restoreFocus;
  clearPending(m);
  m.submenus.clear();  // their popups go in the next update
  menu.modified<ContextMenuState>();
}

int nextEnabledItem(const std::vector<MenuItem>* items, int from, int step) {
  const int count = items != nullptr ? static_cast<int>(items->size()) : 0;
  for (int i = 1; i <= count; ++i) {
    const int index = (((from + (step * i)) % count) + count) % count;
    if (enabled(items, index)) {
      return index;
    }
  }
  return -1;
}

flecs::entity focusedInWindowOf(flecs::entity e) {
  const flecs::entity top = topOf(e);
  flecs::entity found;
  e.world().query_builder().with<Focused>().build().each([&](flecs::entity focused) {
    if (isWithin(focused, top)) {
      found = focused;
    }
  });
  return found;
}

// They act on the innermost open level.
void onMenuKey(flecs::entity menu, KeyInput& input) {
  if (input.event.action == KeyAction::Release) {
    return;
  }
  if (!menu.get<ContextMenuState>().open) {
    // It closed with a key before this one in the same frame; its popup is still there. The
    // keyboard may have moved on to another menu of its bar.
    input.handled = true;
    if (const flecs::entity next = openMenuInBarOf(menu); alive(next)) {
      onMenuKey(next, input);
    }
    return;
  }
  ContextMenuState& state = menu.ensure<ContextMenuState>();
  clearPending(state);  // the keyboard takes over from a resting pointer
  const std::size_t level = state.submenus.size();
  const std::vector<MenuItem>* items = itemsAt(menu, level);
  const int count = items != nullptr ? static_cast<int>(items->size()) : 0;
  int& highlighted = highlightAt(state, level);
  switch (input.event.key) {
    case Key::Up:
    case Key::Down: {
      const int step = input.event.key == Key::Up ? -1 : 1;
      const int from = highlighted >= 0 ? highlighted : (step > 0 ? -1 : count);
      highlighted = nextEnabledItem(items, from, step);
      break;
    }
    case Key::Home:
      highlighted = nextEnabledItem(items, -1, 1);
      break;
    case Key::End:
      highlighted = nextEnabledItem(items, count, -1);
      break;
    case Key::Right:
      if (hasSubmenu(items, highlighted)) {
        openSubmenu(menu, level, highlighted, true);
      } else {
        openNeighbour(menu, 1);
      }
      break;
    case Key::Left:
      if (level > 0) {
        state.submenus.pop_back();
      } else {
        openNeighbour(menu, -1);
      }
      break;
    case Key::Enter:
    case Key::Space:
      activate(menu, level, highlighted);
      break;
    case Key::Escape:
      if (level > 0) {
        state.submenus.pop_back();
      } else {
        closeMenu(menu, true);
      }
      break;
    default:
      return;  // other keys (Tab...) go on
  }
  menu.modified<ContextMenuState>();
  input.handled = true;
}

const MenuItem* menuItemOf(flecs::entity row) {
  const ContextMenuItem* at = row.try_get<ContextMenuItem>();
  const flecs::entity popup = row.parent();
  const ContextMenuPopup* owner = popup.is_valid() ? popup.try_get<ContextMenuPopup>() : nullptr;
  if (at == nullptr || owner == nullptr || !alive(owner->owner) || !owner->owner.has<ContextMenu>()) {
    return nullptr;
  }
  const std::vector<MenuItem>* items = itemsAt(owner->owner, static_cast<std::size_t>(at->level));
  const bool there = items != nullptr && at->index >= 0 && at->index < static_cast<int>(items->size());
  return there ? &(*items)[static_cast<std::size_t>(at->index)] : nullptr;
}

void setUpContextMenu(flecs::entity menu) {
  menu.add<ContextMenuReady>();
  if (menu.has<MenuBarTitle>()) {
    return;  // opened by its bar
  }
  menu.observe<ContextRequested>([menu](ContextRequested& request) {
    if (!menu.has<ContextMenu>() || menu.get<ContextMenu>().items.empty()) {
      return;
    }
    openContextMenu(menu, request.position);
    request.handled = true;
  });
}

void closeOrphanedMenus(const flecs::world& world) {
  std::vector<std::pair<flecs::entity, flecs::entity>> orphans;  // and their owners
  std::vector<flecs::entity> barless;
  world.each([&](flecs::entity e, const ContextMenuPopup& popup) {
    if (widgetOf<ContextMenu>(popup.owner) == nullptr) {
      orphans.emplace_back(e, popup.owner);
    } else if (const MenuBarTitle* title = popup.owner.try_get<MenuBarTitle>();
               title != nullptr && widgetOf<MenuBar>(title->bar) == nullptr) {
      barless.push_back(popup.owner);
    }
  });
  for (const auto& [popup, owner] : orphans) {
    const bool focused = popup.has<Focused>();
    popup.destruct();
    if (const ContextMenuState* state = alive(owner) ? owner.try_get<ContextMenuState>() : nullptr; state != nullptr) {
      if (focused && alive(state->restoreFocus)) {
        requestFocus(world, state->restoreFocus);
      }
    }
  }
  // Only now: an owner has a popup per open level, and the focus was in the first one's.
  for (const auto& [popup, owner] : orphans) {
    if (alive(owner) && owner.has<ContextMenuState>()) {
      owner.set<ContextMenuState>({});  // not open again if it is given a menu again
    }
  }
  for (const flecs::entity title : barless) {
    closeMenu(title, true);
  }
}

void updateContextMenu(flecs::entity menu, const IRenderer& renderer) {
  // A hidden owner closes its menu.
  if (menu.get<ContextMenuState>().open && hiddenInTree(menu)) {
    closeMenu(menu, false);
  }
  if (menu.get<ContextMenuState>().open) {
    followHover(menu);
  }
  syncPopups(menu);
  ContextMenuState& state = menu.ensure<ContextMenuState>();
  if (!state.open) {
    if (state.restore && alive(state.restoreFocus)) {
      requestFocus(menu.world(), state.restoreFocus);
    }
    state.popup = flecs::entity{};
    state.restore = false;
    return;
  }
  const MenuRowStyle style = rowStyle(menu);
  for (std::size_t level = 0; level <= menu.get<ContextMenuState>().submenus.size(); ++level) {
    const ContextMenuState& m = menu.get<ContextMenuState>();
    const flecs::entity popup = popupAt(m, level);
    const std::vector<MenuItem>* items = itemsAt(menu, level);
    const int highlighted = level == 0 ? m.highlighted : m.submenus[level - 1].highlighted;
    // Collected first: styling adds and removes Interactive on the rows.
    std::vector<flecs::entity> rows;
    popup.children([&](flecs::entity row) {
      if (row.has<ContextMenuItem>() && !row.has<MenuSeparator>()) {
        rows.push_back(row);
      }
    });
    for (const flecs::entity row : rows) {
      const int index = row.get<ContextMenuItem>().index;
      // A row whose submenu is open stays highlighted while the pointer is in the submenu.
      const bool open = level < m.submenus.size() && m.submenus[level].item == index;
      styleMenuRow(row, index == highlighted || open, enabled(items, index), style);
      setMenuRowChecked(row, items != nullptr && (*items)[static_cast<std::size_t>(index)].checked);
    }
    updateLayout(popup, glm::vec2{0.0F}, renderer);
    if (level == 0) {
      const auto [below, above] = menuBarAnchor(menu).value_or(std::pair{m.at, m.at});
      placePopup(popup, below, above, renderer);
    } else {
      const flecs::entity parent = popupAt(m, level - 1);
      placeSubmenu(popup, parent, rowAt(parent, m.submenus[level - 1].item), renderer);
    }
  }
}

}  // namespace detail

}  // namespace plum
