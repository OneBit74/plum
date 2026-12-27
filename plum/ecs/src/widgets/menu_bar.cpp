// SPDX-License-Identifier: MPL-2.0
// MenuBar: the menus of a program, as a row of titles in the window or in the system's menu
// bar (ISystemMenu).
//
// In the window each title is a part with a ContextMenu of its own, whose popup, submenus and
// keys are context_menu.cpp's; here is what moves between them. Shortcuts and the key that
// goes to the bar come after everything that has the focus had them (key_fallbacks.hpp).
//
// A bar too narrow for its titles shows the first ones that fit and one more, "»", whose
// menu has the others as submenus. Titles are measured by themselves, once per text, and layout
// is told widths that do not depend on which are shown (PartLayout), so one pass decides.
#include "menu_bar.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "key_fallbacks.hpp"
#include "menu_parts.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scene.hpp"
#include "widget_parts.hpp"

namespace plum {

using namespace detail;

namespace detail {
namespace {

// What the system's menu bar shows (a world singleton).
struct SystemMenuState {
  flecs::entity bar{};           // whose menus (invalid: none)
  std::vector<MenuItem> sent{};  // as they were sent
  std::vector<Shortcut> inWindow{};
  bool quit{false};
};

constexpr const char* kMoreMenus = "\u00BB";  // the title of the menus that do not fit

// On a title: its width, and what it was measured with.
struct TitleWidth {
  std::string label{};
  float textSize{0.0F};
  float contentScale{0.0F};
  float width{0.0F};
};

bool inSystemMenu(flecs::entity bar) { return bar.get<MenuBarState>().inSystemMenu; }

const MenuItem* itemAtPath(const std::vector<MenuItem>& menus, const std::vector<int>& path) {
  const std::vector<MenuItem>* items = &menus;
  const MenuItem* item = nullptr;
  for (const int index : path) {
    item = itemAt(*items, index);
    if (item == nullptr || item->separator) {
      return nullptr;
    }
    items = &item->submenu;
  }
  return item;
}

// The window's modal that keeps input from `bar`.
bool behindModal(flecs::entity bar) {
  const flecs::entity modal = activeModal(topOf(bar));
  return modal.is_valid() && !isWithin(bar, modal);
}

// The index of the title that stands for the menus that do not fit: after all others.
int moreIndex(const MenuBarState& state) { return static_cast<int>(state.titles.size()); }
bool showsMore(const MenuBarState& state) { return state.shown < moreIndex(state) && alive(state.more); }

// A title that is in the bar now.
flecs::entity titleAt(flecs::entity bar, int index) {
  const MenuBarState& state = bar.get<MenuBarState>();
  if (index == moreIndex(state)) {
    return showsMore(state) ? state.more : flecs::entity{};
  }
  return index >= 0 && index < state.shown ? state.titles[static_cast<std::size_t>(index)] : flecs::entity{};
}
flecs::entity barOf(flecs::entity title) {
  const MenuBarTitle* part = title.try_get<MenuBarTitle>();
  return part != nullptr && alive(part->bar) && part->bar.has<MenuBar>() ? part->bar : flecs::entity{};
}
bool isOpen(flecs::entity title) {
  const ContextMenuState* menu = alive(title) ? title.try_get<ContextMenuState>() : nullptr;
  return menu != nullptr && menu->open;
}
flecs::entity openTitle(flecs::entity bar) {
  const MenuBarState& state = bar.get<MenuBarState>();
  const auto found = std::ranges::find_if(state.titles, isOpen);
  return found != state.titles.end() ? *found : isOpen(state.more) ? state.more
                                                                   : flecs::entity{};
}
// The title the keyboard is on while no menu is open.
flecs::entity focusedTitle(flecs::entity bar) {
  const flecs::entity focused = focusedInWindowOf(bar);
  return alive(focused) && barOf(focused) == bar ? focused : flecs::entity{};
}

bool usable(const MenuItem* menu) { return menu != nullptr && menu->enabled && !menu->separator && !menu->submenu.empty(); }
// Whether the title at `index` is in the bar and has a menu to open.
bool opens(flecs::entity bar, int index) {
  return alive(titleAt(bar, index)) &&
         (index == moreIndex(bar.get<MenuBarState>()) || usable(itemAt(bar.get<MenuBar>().menus, index)));
}

// What gets the focus back once the bar is left.
flecs::entity focusBeforeBar(flecs::entity bar) {
  if (const flecs::entity open = openTitle(bar); alive(open)) {
    return open.get<ContextMenuState>().restoreFocus;
  }
  return alive(focusedTitle(bar)) ? bar.get<MenuBarState>().restoreFocus : focusedInWindowOf(bar);
}

// Opens a title's menu and closes another's; `highlightFirst` for the keyboard.
void openMenuAt(flecs::entity bar, int index, bool highlightFirst) {
  const flecs::entity title = titleAt(bar, index);
  if (!opens(bar, index)) {
    return;
  }
  const flecs::entity back = focusBeforeBar(bar);
  if (const flecs::entity open = openTitle(bar); alive(open) && open != title) {
    closeMenu(open, false);
  }
  openContextMenu(title, menuBarAnchor(title).value_or(std::pair{glm::vec2{0.0F}, glm::vec2{0.0F}}).first);
  ContextMenuState& menu = title.ensure<ContextMenuState>();
  menu.restoreFocus = back;
  if (highlightFirst) {
    menu.highlighted = nextEnabledItem(&title.get<ContextMenu>().items, -1, 1);
  }
  title.modified<ContextMenuState>();
}

// The next title from `from` whose menu can be opened (wrapping).
int nextTitle(flecs::entity bar, int from, int step) {
  const int count = moreIndex(bar.get<MenuBarState>()) + 1;
  for (int i = 1; i <= count; ++i) {
    const int index = (((from + (step * i)) % count) + count) % count;
    if (opens(bar, index)) {
      return index;
    }
  }
  return -1;
}

// Gives the keyboard back, whether a menu is open or a title is focused.
void leaveBar(flecs::entity bar) {
  if (const flecs::entity open = openTitle(bar); alive(open)) {
    closeMenu(open, true);
  } else if (alive(focusedTitle(bar))) {
    requestFocus(bar.world(), bar.get<MenuBarState>().restoreFocus);
  }
}

// F10, or Alt: to the first title, or back.
void enterOrLeaveBar(flecs::entity bar) {
  if (alive(openTitle(bar)) || alive(focusedTitle(bar))) {
    leaveBar(bar);
    return;
  }
  if (const flecs::entity title = titleAt(bar, nextTitle(bar, -1, 1)); alive(title)) {
    bar.ensure<MenuBarState>().restoreFocus = focusedInWindowOf(bar);
    requestFocus(bar.world(), title);
  }
}

// The keys of a focused title whose menu is closed.
void onTitleKey(flecs::entity title, KeyInput& input) {
  const flecs::entity bar = barOf(title);
  if (input.event.action == KeyAction::Release || !alive(bar)) {
    return;
  }
  const int index = title.get<MenuBarTitle>().index;
  const auto go = [&](int from, int step) {
    if (const flecs::entity to = titleAt(bar, nextTitle(bar, from, step)); alive(to)) {
      requestFocus(bar.world(), to);
    }
  };
  switch (input.event.key) {
    case Key::Left:
      go(index, -1);
      break;
    case Key::Right:
      go(index, 1);
      break;
    case Key::Home:
      go(-1, 1);
      break;
    case Key::End:
      go(0, -1);
      break;
    case Key::Up:
    case Key::Down:
    case Key::Enter:
    case Key::Space:
      openMenuAt(bar, index, true);
      break;
    case Key::Escape:
      leaveBar(bar);
      break;
    default:
      return;
  }
  input.handled = true;
}

flecs::entity makeTitle(flecs::entity bar, int index) {
  const flecs::world world = bar.world();
  const flecs::entity title = world.entity()
                                  .child_of(bar)
                                  .add<WidgetPart>()
                                  .set<LayoutContainer>({.padding = {8, 4, 8, 4}, .align = LayoutAlign::Center})
                                  .set<LayoutItem>({})
                                  .set<BoxVisual>({})
                                  .add<Interactive>()
                                  .add<KeepsFocus>()  // clicks leave it: edit commands need it
                                  .add<NoFocusRing>()
                                  .set<MenuBarTitle>({.bar = bar, .index = index})
                                  .set<ContextMenu>({});
  const flecs::entity label =
      world.entity().child_of(title).add<WidgetPart>().set<LayoutItem>({}).set<TextVisual>({});
  styleText(label, std::nullopt, ThemeColor::Text);
  styleCorners(title, ThemeRadius::Control);
  onClick(title, [title](flecs::entity) {
    const flecs::entity owner = barOf(title);
    if (!alive(owner)) {
      return;
    }
    if (isOpen(title)) {
      closeMenu(title, true);
    } else {
      openMenuAt(owner, title.get<MenuBarTitle>().index, false);
    }
  });
  title.observe<KeyInput>([title](KeyInput& input) { onTitleKey(title, input); });
  return title;
}

// Invalid when a program deleted it.
flecs::entity labelOf(flecs::entity title) {
  flecs::entity found;
  title.children([&](flecs::entity label) {
    if (label.has<TextVisual>()) {
      found = label;
    }
  });
  return found;
}

void setTitleText(flecs::entity title, const std::string& text, float size) {
  const float textSize = size > 0.0F ? size : themeOf(title.world()).textSize;
  const flecs::entity label = labelOf(title);
  if (!label.is_valid()) {
    return;
  }
  setLabel(label, text);
  if (label.get<TextVisual>().size != textSize) {
    label.ensure<TextVisual>().size = textSize;
    markLayoutDirty(label);
  }
}

// How wide the title is, whether it is shown or not. Laid out by itself when its text is new.
float titleWidth(flecs::entity title, const IRenderer& renderer) {
  const flecs::entity label = labelOf(title);
  static const TextVisual kNone;
  const TextVisual& text = label.is_valid() ? label.get<TextVisual>() : kNone;
  const float scale = renderer.contentScale();
  if (const TitleWidth* known = title.try_get<TitleWidth>();
      known != nullptr && known->label == text.text && known->textSize == text.size && known->contentScale == scale) {
    return known->width;
  }
  TitleWidth measured{.label = text.text, .textSize = text.size, .contentScale = scale};
  updateLayout(title, glm::vec2{0.0F}, renderer);
  markLayoutDirty(title);  // its place and size in the bar are the bar's to say
  measured.width = title.get<LayoutRect>().size.x;
  title.set<TitleWidth>(measured);
  return measured.width;
}

void styleTitle(flecs::entity title, bool canOpen) {
  const bool lit = isOpen(title) || title.has<Focused>();
  styleBox(title, std::nullopt, lit ? ThemeColor::Accent : ThemeColor::Surface, canOpen);
  const flecs::entity label = labelOf(title);
  if (!label.is_valid()) {
    return;
  }
  styleText(label, std::nullopt, !canOpen ? ThemeColor::TextDim : lit ? ThemeColor::TextOnAccent
                                                                      : ThemeColor::Text);
}

// `fits`: it is in the bar, not in the last title's menu.
void updateTitle(flecs::entity title, const MenuItem& menu, float size, bool fits) {
  setShown(title, !menu.separator && fits);
  if (!fits) {
    closeMenu(title, true);
    return;
  }
  ContextMenu& own = title.ensure<ContextMenu>();
  own.textSize = size;
  if (own.items != menu.submenu) {
    own.items = menu.submenu;  // an open menu follows (updateContextMenu)
  }
  if (isOpen(title) && !menu.enabled) {
    closeMenu(title, true);
  }
  styleTitle(title, usable(&menu));
}

// --- Menus that do not fit ---

// Whether the bar places its titles in one row, which may get too narrow for them.
bool canRunOut(flecs::entity bar) {
  const LayoutContainer* layout = bar.try_get<LayoutContainer>();
  return layout != nullptr && layout->direction == LayoutDirection::Row && !layout->wrap && layout->columns.empty();
}

// What the program put into the bar beside the titles needs at least, gaps included.
float roomOfOthers(flecs::entity bar, float gap) {
  float sum = 0.0F;
  bar.children([&](flecs::entity child) {
    if (child.has<MenuBarTitle>() || !isLayoutItem(child)) {
      return;
    }
    const LayoutItem& item = layoutItemOf(child);
    const LayoutRect* rect = child.try_get<LayoutRect>();
    const float content = item.width.kind == SizeRule::Kind::Fixed ? item.width.value : rect != nullptr ? rect->contentMin.x
                                                                                                        : 0.0F;
    sum += std::max(content, item.minSize.x) + gap;
  });
  return sum;
}

// The title for the menus that do not fit, after the others; made when it is first needed.
flecs::entity moreTitle(flecs::entity bar) {
  if (const flecs::entity more = bar.get<MenuBarState>().more; alive(more)) {
    return more;
  }
  const flecs::entity more = makeTitle(bar, moreIndex(bar.get<MenuBarState>()));
  more.add<Hidden>();
  bar.ensure<MenuBarState>().more = more;
  placeAfter(more, bar.get<MenuBarState>().titles.back());
  return more;
}

// How many of the titles are in the bar: all, or as many of the first as leave room for the
// one that stands for the others.
int titlesThatFit(flecs::entity bar, const std::vector<MenuItem>& menus, const std::vector<flecs::entity>& titles,
                  float size, const IRenderer& renderer) {
  const int count = static_cast<int>(titles.size());
  if (count == 0 || !canRunOut(bar)) {
    if (bar.has<PartLayout>()) {
      bar.remove<PartLayout>();
      markLayoutDirty(bar);
    }
    return count;
  }
  const LayoutContainer& layout = bar.get<LayoutContainer>();
  const float gap = layout.gap;
  const float padding = layout.padding.x + layout.padding.z;
  const float others = roomOfOthers(bar, gap);
  float all = -gap;
  for (std::size_t i = 0; i < titles.size(); ++i) {
    all += menus[i].separator ? 0.0F : titleWidth(titles[i], renderer) + gap;
  }
  const LayoutRect* rect = bar.try_get<LayoutRect>();
  constexpr float kRounding = 0.5F;
  const float room = rect != nullptr ? rect->size.x - padding - others + kRounding : all;
  int fitting = count;
  float moreWidth = 0.0F;
  if (all > room) {
    const flecs::entity more = moreTitle(bar);
    setTitleText(more, kMoreMenus, size);
    moreWidth = titleWidth(more, renderer);
    float used = moreWidth;
    fitting = 0;
    for (std::size_t i = 0; i < titles.size(); ++i) {
      used += menus[i].separator ? 0.0F : titleWidth(titles[i], renderer) + gap;
      if (used > room) {
        break;
      }
      ++fitting;
    }
  }
  // Layout: the bar asks for the room of all titles, whichever are shown, and can do with less.
  const PartLayout wanted{.preferredWidth = fitting < count ? all + padding + others : -1.0F,
                          .minimumWidth = moreWidth + padding + others};
  if (const PartLayout* now = bar.try_get<PartLayout>(); now == nullptr || *now != wanted) {
    bar.set<PartLayout>(wanted);
    markLayoutDirty(bar);
  }
  return fitting;
}

// Whether `items` are `menus` as the last title shows them.
bool collects(const std::vector<MenuItem>& items, std::span<const MenuItem> menus) {
  return std::ranges::equal(items, menus, [](const MenuItem& item, const MenuItem& menu) {
    return item.label == menu.label && item.enabled == usable(&menu) && item.separator == menu.separator &&
           item.submenu == menu.submenu;
  });
}

void updateMore(flecs::entity bar, const std::vector<MenuItem>& menus, float size) {
  const MenuBarState& state = bar.get<MenuBarState>();
  const flecs::entity more = state.more;
  if (!alive(more)) {
    return;
  }
  more.ensure<MenuBarTitle>().index = moreIndex(state);
  const bool shown = showsMore(state);
  if (!shown) {
    if (isOpen(more) || more.has<Focused>()) {
      leaveBar(bar);  // the menus are in the bar again
    }
    setShown(more, false);
    return;
  }
  setShown(more, true);
  setTitleText(more, kMoreMenus, size);
  ContextMenu& own = more.ensure<ContextMenu>();
  own.textSize = size;
  if (const std::span rest = std::span{menus}.subspan(static_cast<std::size_t>(state.shown)); !collects(own.items, rest)) {
    own.items.assign(rest.begin(), rest.end());
    for (MenuItem& item : own.items) {
      item.enabled = usable(&item);  // one without items is no command
    }
  }
  if (const flecs::entity focused = focusedTitle(bar); alive(focused) && focused != more && focused.has<Hidden>()) {
    requestFocus(bar.world(), more);
  }
  styleTitle(more, true);
}

// While a menu is open, the title the pointer comes to opens its own.
void followHover(flecs::entity bar) {
  flecs::entity hovered;
  for (const flecs::entity title : bar.get<MenuBarState>().titles) {
    if (title.has<Hovered>()) {
      hovered = title;
    }
  }
  if (const flecs::entity more = bar.get<MenuBarState>().more; alive(more) && more.has<Hovered>()) {
    hovered = more;
  }
  MenuBarState& state = bar.ensure<MenuBarState>();
  if (std::exchange(state.lastHovered, hovered) == hovered || !alive(hovered)) {
    return;  // only when it changed: the keyboard keeps its menu while the pointer rests
  }
  if (const flecs::entity open = openTitle(bar); alive(open) && open != hovered) {
    openMenuAt(bar, hovered.get<MenuBarTitle>().index, false);
  }
}

// --- Shortcuts ---

// Calls `use(item, path)` for every item that can be chosen, until it returns true.
template <typename Use>
bool eachItem(const std::vector<MenuItem>& items, std::vector<int>& path, const Use& use) {
  for (std::size_t i = 0; i < items.size(); ++i) {
    const MenuItem& item = items[i];
    if (item.separator || !item.enabled) {
      continue;
    }
    path.push_back(static_cast<int>(i));
    const bool done = !item.submenu.empty() ? eachItem(item.submenu, path, use) : path.size() > 1 && use(item, path);
    if (done) {
      return true;
    }
    path.pop_back();
  }
  return false;
}

// MenuChosen on the program's entity, then what a role does unless the program did it.
void emitChosen(flecs::entity to, const MenuItem& item, std::vector<int> path) {
  const flecs::world world = to.world();
  MenuChosen chosen{.index = path.back(), .path = std::move(path), .id = item.id, .role = item.role};
  const MenuRole role = item.role;  // the handler may change the menus
  to.emit<MenuChosen>(chosen);
  if (role == MenuRole::Quit && !chosen.handled) {
    world.get_world().ensure<SystemMenuState>().quit = true;
  }
}

bool useShortcut(flecs::entity bar, const DeliveredKey& key, ShortcutStyle style) {
  const bool system = inSystemMenu(bar);
  std::vector<int> path;
  MenuItem found;
  const bool any = eachItem(bar.get<MenuBar>().menus, path, [&](const MenuItem& item, const std::vector<int>&) {
    const Shortcut shortcut = menuShortcut(item, style);
    const bool edit = isEditRole(item.role);
    // The system's bar chooses by the character on the key, so a key with Cmd that gets here is
    // none of its shortcuts, or one that is disabled. Edit commands come here from it.
    if ((system && shortcut.primary && !edit) || (key.event.action == KeyAction::Repeat && !edit)) {
      return false;
    }
    if (!matchesShortcut(shortcut, key.event, style)) {
      return false;
    }
    found = item;
    return true;
  });
  if (!any) {
    return false;
  }
  leaveBar(bar);
  emitChosen(bar, found, std::move(path));
  return true;
}

bool menuBarKey(const DeliveredKey& key) {
  if (key.handled) {
    return false;
  }
  const flecs::world world = key.root.world();
  const ShortcutStyle style = shortcutStyleOf(world);
  std::vector<flecs::entity> bars;
  world.each([&](flecs::entity bar, const MenuBar&) {
    const bool system = inSystemMenu(bar);
    const bool reached = key.modal.is_valid() ? isWithin(bar, key.modal) : system || isWithin(bar, key.root);
    if (reached && (system ? world.get<SystemMenuState>().bar == bar : !hiddenInTree(bar))) {
      bars.push_back(bar);
    }
  });
  if (key.event.action != KeyAction::Release) {
    for (const flecs::entity bar : bars) {
      if (useShortcut(bar, key, style)) {
        return true;
      }
    }
  }
  const bool mac = style == ShortcutStyle::Mac;
  const bool pressed = key.event.action == KeyAction::Press;
  const bool enters = (pressed && key.event.key == Key::F10 && key.event.modifiers == KeyModifiers{}) ||
                      (pressed && mac && key.event.key == Key::F2 && key.event.modifiers == KeyModifiers{.control = true}) ||
                      (key.altTapped && !mac);
  if (enters) {
    for (const flecs::entity bar : bars) {
      if (!inSystemMenu(bar)) {
        enterOrLeaveBar(bar);
        return true;
      }
    }
  }
  return false;
}

// `menus` with nothing to choose but what works behind a modal window too.
std::vector<MenuItem> blockedMenus(std::vector<MenuItem> menus) {
  for (MenuItem& item : menus) {
    if (!item.submenu.empty()) {
      item.submenu = blockedMenus(std::move(item.submenu));
    } else if (!isEditRole(item.role) && item.role != MenuRole::Quit) {
      item.enabled = false;
    }
  }
  return menus;
}

}  // namespace

std::optional<std::pair<glm::vec2, glm::vec2>> menuBarAnchor(flecs::entity menu) {
  const WorldTransform2D* world = menu.try_get<WorldTransform2D>();
  const LayoutRect* rect = menu.try_get<LayoutRect>();
  if (!menu.has<MenuBarTitle>() || world == nullptr || rect == nullptr) {
    return std::nullopt;
  }
  return std::pair{glm::vec2{world->matrix * glm::vec3{0.0F, rect->size.y, 1.0F}},
                   glm::vec2{world->matrix * glm::vec3{0.0F, 0.0F, 1.0F}}};
}

bool openNeighbour(flecs::entity menu, int step) {
  const flecs::entity bar = barOf(menu);
  if (!alive(bar)) {
    return false;
  }
  openMenuAt(bar, nextTitle(bar, menu.get<MenuBarTitle>().index, step), true);
  return true;
}

flecs::entity openMenuInBarOf(flecs::entity menu) {
  const flecs::entity bar = barOf(menu);
  return alive(bar) ? openTitle(bar) : flecs::entity{};
}

void menuItemChosen(flecs::entity owner, const MenuItem& item, std::vector<int> path, flecs::entity focused) {
  if (isEditRole(item.role)) {
    const flecs::entity top = topOf(owner);
    const flecs::entity modal = activeModal(top);
    KeyInput input{keyOf(menuShortcut({.role = item.role}, shortcutStyleOf(owner.world())), shortcutStyleOf(owner.world()))};
    if (bubble(alive(focused) ? focused : (modal.is_valid() ? modal : top), input, modal) || !alive(owner)) {
      return;
    }
  }
  const flecs::entity bar = barOf(owner);
  if (alive(bar)) {
    if (const MenuBarState& state = bar.get<MenuBarState>(); owner == state.more) {
      path.front() += state.shown;  // its items are the menus from there on
    } else {
      path.insert(path.begin(), owner.get<MenuBarTitle>().index);
    }
  }
  emitChosen(alive(bar) ? bar : owner, item, std::move(path));
}

void registerMenuBar(const flecs::world& world) {
  registerWidget<MenuBar, MenuBarReady, MenuBarState>(world);
  world.component<MenuBarTitle>();
  world.component<TitleWidth>();
  world.component<SystemMenuState>();
  if (!world.has<SystemMenuState>()) {
    world.set<SystemMenuState>({});
  }
  addKeyFallback(world, menuBarKey);
}

void setUpMenuBar(flecs::entity bar) {
  bar.add<MenuBarReady>();
  MenuBarState& state = bar.ensure<MenuBarState>();
  state = {.inSystemMenu = state.inSystemMenu};  // a copy's titles are the original's
  if (!bar.has<LayoutContainer>()) {
    bar.set<LayoutContainer>({.direction = LayoutDirection::Row, .padding = {4, 2, 4, 2}, .gap = 2, .align = LayoutAlign::Center});
  }
  if (!bar.has<LayoutItem>()) {
    bar.set<LayoutItem>({SizeRule::grow(), SizeRule::fit()});
  }
  if (!bar.has<BoxVisual>()) {
    bar.set<BoxVisual>({});
    styleBox(bar, std::nullopt, ThemeColor::Surface, false);
  }
}

void updateMenuBar(flecs::entity bar, const IRenderer& renderer) {
  const std::vector<MenuItem> menus = bar.get<MenuBar>().menus;  // a copy: titles are made meanwhile
  std::vector<flecs::entity> titles = bar.get<MenuBarState>().titles;
  const std::size_t before = titles.size();
  std::erase_if(titles, [](flecs::entity title) { return !alive(title); });
  while (titles.size() > menus.size()) {
    titles.back().destruct();
    titles.pop_back();
  }
  const bool added = titles.size() < menus.size();
  while (titles.size() < menus.size()) {
    titles.push_back(makeTitle(bar, static_cast<int>(titles.size())));
  }
  for (std::size_t i = 0; i < titles.size(); ++i) {
    titles[i].ensure<MenuBarTitle>().index = static_cast<int>(i);
  }
  {
    MenuBarState& state = bar.ensure<MenuBarState>();
    state.titles = titles;
    if (titles.size() != before) {
      state.shown = static_cast<int>(titles.size());
    }
    if (added && alive(state.more)) {
      placeAfter(state.more, titles.back());
    }
  }
  const float size = bar.get<MenuBar>().textSize;
  followHover(bar);
  for (std::size_t i = 0; i < titles.size(); ++i) {
    setTitleText(titles[i], menus[i].label, size);
  }
  if (!hiddenInTree(bar)) {  // else nothing says how wide it is
    const int fitting = titlesThatFit(bar, menus, titles, size, renderer);
    bar.ensure<MenuBarState>().shown = fitting;
  }
  const int shown = bar.get<MenuBarState>().shown;
  for (std::size_t i = 0; i < titles.size(); ++i) {
    updateTitle(titles[i], menus[i], size, static_cast<int>(i) < shown);
  }
  updateMore(bar, menus, size);
}

void placeMenuBars(const flecs::world& world, bool available, std::span<const flecs::entity> windows,
                   flecs::entity focused) {
  std::vector<flecs::entity> bars;
  world.each([&bars](flecs::entity bar, const MenuBar&) { bars.push_back(bar); });
  std::ranges::sort(bars, {}, [](flecs::entity bar) { return static_cast<std::uint32_t>(bar.id()); });  // as made
  std::vector<flecs::entity> chosen(windows.size());
  if (available) {
    for (const flecs::entity bar : bars) {
      const bool hidden = bar.has<Hidden>() && !inSystemMenu(bar);
      if (hidden || bar.get<MenuBar>().inWindow || hiddenInTree(bar.parent())) {
        continue;
      }
      for (std::size_t i = 0; i < windows.size(); ++i) {
        if (!alive(chosen[i]) && isWithin(bar, windows[i])) {
          chosen[i] = bar;
        }
      }
    }
  }
  for (const flecs::entity bar : bars) {
    const bool placed = std::ranges::contains(chosen, bar);
    if (placed != inSystemMenu(bar)) {
      bar.ensure<MenuBarState>().inSystemMenu = placed;
      noteKept(bar, bar.world().component<Hidden>());
      if (placed) {
        leaveBar(bar);
        bar.add<Hidden>();
      } else {
        bar.remove<Hidden>();
      }
    }
  }
  // The window with the keyboard decides; one without a bar (a tool window) leaves it as it is.
  SystemMenuState& state = world.ensure<SystemMenuState>();
  const auto at = std::ranges::find(windows, focused);
  const flecs::entity own = at != windows.end() ? chosen[static_cast<std::size_t>(at - windows.begin())] : flecs::entity{};
  if (alive(own)) {
    state.bar = own;
  } else if (!alive(state.bar) || !inSystemMenu(state.bar)) {
    const auto first = std::ranges::find_if(chosen, alive);
    state.bar = first != chosen.end() ? *first : flecs::entity{};
  }
}

bool applySystemMenuChoices(const flecs::world& world, ISystemMenu& system, bool blocked) {
  const std::vector<std::vector<int>> choices = system.takeChoices();
  for (const std::vector<int>& path : choices) {
    const SystemMenuState& state = world.get<SystemMenuState>();
    const flecs::entity bar = state.bar;
    if (!alive(bar) || !bar.has<MenuBar>() || path.empty()) {
      continue;
    }
    // The program may have changed its menus since the user saw them: then not another item.
    const MenuItem* shown = itemAtPath(state.sent, path);
    const MenuItem* now = itemAtPath(bar.get<MenuBar>().menus, path);
    if (shown == nullptr || now == nullptr || shown->id != now->id || shown->label != now->label || !now->enabled ||
        ((blocked || behindModal(bar)) && now->role != MenuRole::Quit)) {
      continue;
    }
    const MenuItem item = *now;
    emitUserAction(bar);
    if (alive(bar)) {
      emitChosen(bar, item, path);
    }
  }
  return !choices.empty();
}

void sendSystemMenu(const flecs::world& world, ISystemMenu& system, bool blocked) {
  SystemMenuState& state = world.ensure<SystemMenuState>();
  if (!system.available()) {
    // The shortcuts of the bars in the window, for a browser to leave alone; those of the edit
    // commands it needs itself (pasting is its event).
    std::vector<Shortcut> shortcuts;
    world.each([&](flecs::entity bar, const MenuBar& menuBar) {
      if (hiddenInTree(bar)) {
        return;
      }
      std::vector<int> path;
      eachItem(menuBar.menus, path, [&](const MenuItem& item, const std::vector<int>&) {
        const Shortcut shortcut = menuShortcut(item, shortcutStyleOf(world));
        if (shortcut.set() && !isEditRole(item.role) && (shortcut.primary || shortcut.alt || (shortcut.key >= Key::F1 && shortcut.key <= Key::F12))) {
          shortcuts.push_back(shortcut);
        }
        return false;
      });
    });
    if (shortcuts != state.inWindow) {
      system.setWindowShortcuts(shortcuts);
      state.inWindow = std::move(shortcuts);
    }
    return;
  }
  std::vector<MenuItem> menus;
  if (alive(state.bar) && state.bar.has<MenuBar>()) {
    menus = state.bar.get<MenuBar>().menus;
    if (blocked || behindModal(state.bar)) {
      menus = blockedMenus(std::move(menus));
    }
  }
  if (menus != state.sent) {
    system.setMenus(menus);
    state.sent = std::move(menus);
  }
}

bool takeQuitChosen(const flecs::world& world) { return std::exchange(world.ensure<SystemMenuState>().quit, false); }

}  // namespace detail

std::string shortcutText(const Shortcut& shortcut, ShortcutStyle style) {
  if (!shortcut.set()) {
    return {};
  }
  const bool mac = style == ShortcutStyle::Mac;
  std::string text;
  if (mac) {
    text += shortcut.alt ? "\u2325" : "";    // option
    text += shortcut.shift ? "\u21E7" : "";  // shift
    text += shortcut.primary ? "\u2318" : "";  // command
  } else {
    text += shortcut.primary ? "Ctrl+" : "";
    text += shortcut.shift ? "Shift+" : "";
    text += shortcut.alt ? "Alt+" : "";
  }
  const auto from = [&shortcut](Key first) { return static_cast<int>(shortcut.key) - static_cast<int>(first); };
  if (shortcut.key >= Key::A && shortcut.key <= Key::Z) {
    return text + static_cast<char>('A' + from(Key::A));
  }
  if (shortcut.key >= Key::Num0 && shortcut.key <= Key::Num9) {
    return text + static_cast<char>('0' + from(Key::Num0));
  }
  if (shortcut.key >= Key::F1 && shortcut.key <= Key::F12) {
    return text + "F" + std::to_string(1 + from(Key::F1));
  }
  switch (shortcut.key) {
    case Key::Space:
      return text + "Space";
    case Key::Enter:
      return text + (mac ? "\u21A9" : "Enter");
    case Key::Tab:
      return text + (mac ? "\u21E5" : "Tab");
    case Key::Backspace:
      return text + (mac ? "\u232B" : "Backspace");
    case Key::Delete:
      return text + (mac ? "\u2326" : "Del");
    case Key::Escape:
      return text + (mac ? "\u238B" : "Esc");
    case Key::Insert:
      return text + "Ins";
    case Key::Left:
      return text + (mac ? "\u2190" : "Left");
    case Key::Right:
      return text + (mac ? "\u2192" : "Right");
    case Key::Up:
      return text + (mac ? "\u2191" : "Up");
    case Key::Down:
      return text + (mac ? "\u2193" : "Down");
    case Key::Home:
      return text + (mac ? "\u2196" : "Home");
    case Key::End:
      return text + (mac ? "\u2198" : "End");
    case Key::PageUp:
      return text + (mac ? "\u21DE" : "PgUp");
    case Key::PageDown:
      return text + (mac ? "\u21DF" : "PgDn");
    case Key::Comma:
      return text + ",";
    case Key::Period:
      return text + ".";
    case Key::Slash:
      return text + "/";
    case Key::Semicolon:
      return text + ";";
    case Key::Apostrophe:
      return text + "'";
    case Key::Minus:
      return text + "-";
    case Key::Equal:
      return text + "=";
    case Key::LeftBracket:
      return text + "[";
    case Key::RightBracket:
      return text + "]";
    case Key::Backslash:
      return text + "\\";
    case Key::GraveAccent:
      return text + "`";
    default:
      return {};  // a modifier alone is no shortcut
  }
}

}  // namespace plum
