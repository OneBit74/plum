// SPDX-License-Identifier: MPL-2.0
// Tabs: a tab bar over pages, one page shown.
#include "widget_parts.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "plum/ecs/after_events.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/render/affine2d.hpp"

namespace plum {

using namespace detail;

flecs::entity detail::windowAt(const flecs::world& world, glm::vec2 screen) {
  flecs::entity found;
  std::uint32_t raised = 0;
  world.each([&](flecs::entity window, const WindowViewport& viewport) {
    const glm::vec2 at = fromScreen(window, screen);
    const bool inside = glm::all(glm::greaterThanEqual(at, glm::vec2{0.0F})) && glm::all(glm::lessThan(at, viewport.size));
    if (inside && (!found.is_valid() || viewport.raised > raised)) {
      found = window;
      raised = viewport.raised;
    }
  });
  if (!found.is_valid()) {
    return found;
  }
  // Windows shown inside the page, by their draw order.
  const flecs::entity root = found;
  const glm::vec2 at = fromScreen(root, screen);
  std::tuple<int, int> front{-1, -1};
  world.each([&](flecs::entity window, const InCanvasWindow&) {
    if (windowRootOf(window) != root || hiddenInTree(window) || !localInRect(window, at)) {
      return;
    }
    const EffectiveDrawOrder order = effectiveDrawOrder(window);
    if (const std::tuple<int, int> own{order.layer, order.stack}; own > front) {
      front = own;
      found = window;
    }
  });
  return found;
}

flecs::entity detail::windowAround(flecs::entity entity) {
  flecs::entity e = entity;
  while (!e.has<InCanvasWindow>() && e.parent().id() != 0) {
    e = e.parent();
  }
  return e;
}

namespace {

flecs::entity barOf(flecs::entity tabs) {
  flecs::entity bar;
  tabs.children([&](flecs::entity c) {
    if (c.has<TabBar>()) {
      bar = c;
    }
  });
  return bar;
}

std::vector<flecs::entity> pagesOf(flecs::entity tabs) {
  std::vector<flecs::entity> pages;
  tabs.children([&](flecs::entity c) {
    if (c.has<Transform2D>() && !c.has<TabBar>() && !c.has<Floating>()) {
      pages.push_back(c);
    }
  });
  return pages;
}

std::vector<flecs::entity> tabsIn(flecs::entity bar) {
  std::vector<flecs::entity> found;
  bar.children([&](flecs::entity c) {
    if (c.has<Tab>()) {
      found.push_back(c);
    }
  });
  return found;
}

// Shows the selected page only. Done at once when the selection changes, so the next
// layout already places the new page.
void showSelected(flecs::entity tabs) {
  const int selected = tabs.get<Tabs>().selected;
  int index = 0;
  for (const flecs::entity page : pagesOf(tabs)) {
    const bool shown = index++ == selected;
    if (shown == page.has<Hidden>()) {
      setShown(page, shown);
      noteKept(page, page.world().component<Hidden>());
    }
  }
}

void select(flecs::entity tabs, int index) {
  if (widgetOf<Tabs>(tabs) == nullptr) {
    return;
  }
  Tabs& t = tabs.ensure<Tabs>();
  const int count = static_cast<int>(t.labels.size());
  if (count == 0) {
    return;
  }
  index = std::clamp(index, 0, count - 1);
  if (index == t.selected) {
    return;
  }
  t.selected = index;
  tabs.modified<Tabs>();
  showSelected(tabs);
  tabs.emit<SelectionChanged>({index});
}

template <typename Request>
void request(flecs::entity tabs, Request event) {
  if (widgetOf<Tabs>(tabs) == nullptr) {
    return;
  }
  event.tabs = tabs;
  tabsHome(tabs).emit<Request>(event);
}

// Notes the tab's key in ClosedTabs if the home of `tabs` remembers closed ones.
void rememberClosed(flecs::entity tabs, int index) {
  const flecs::entity home = tabsHome(tabs);
  const Tabs* bar = home.try_get<Tabs>();
  const DockSpace* dock = home.try_get<DockSpace>();
  if (!(bar != nullptr && bar->rememberClosed) && !(dock != nullptr && dock->rememberClosed)) {
    return;
  }
  const auto note = [home, key = tabKey(tabs.get<Tabs>(), static_cast<std::size_t>(index))] {
    if (!alive(home)) {
      return;
    }
    std::vector<std::string>& keys = home.ensure<ClosedTabs>().keys;
    if (!std::ranges::contains(keys, key)) {
      keys.push_back(key);
    }
  };
  // Inside a handler a component that is not there yet is added when the handler returns:
  // several tabs closed in one would overwrite each other's.
  home.add<ClosedTabs>();
  if (home.has<ClosedTabs>()) {
    note();
  } else {
    afterEvents(home.world(), note);
  }
}

// How far a tab must be dragged out of its bar to be torn off.
constexpr float kDetachDistance = 40.0F;

// Whether a pointer at `point` (window pixels) has left `bar` far enough to tear a tab off:
// its distance from the bar as drawn (the point taken into the bar's own coordinates,
// clamped to its rectangle and taken back), so turned and scaled bars count in window
// pixels like upright ones.
bool tornOff(flecs::entity bar, glm::vec2 point) {
  const WorldTransform2D* world = bar.try_get<WorldTransform2D>();
  const LayoutRect* rect = bar.try_get<LayoutRect>();
  const std::optional<glm::vec2> local = toLocal(bar, point);
  if (rect == nullptr || !local) {
    return false;
  }
  const glm::vec2 nearest = transformPoint(world->matrix, glm::clamp(*local, glm::vec2{0.0F}, rect->size));
  return glm::distance(point, nearest) > kDetachDistance;
}

// The detachable bar of the same group under a screen point (in any window), other than
// `from`, and where among its tabs the point is. The point is taken into each bar's own
// coordinates (the inverse of its world transform, as drags do), so a turned or scaled bar
// is hit where it is drawn and the insertion point counts along its own axis.
std::pair<flecs::entity, int> barAt(flecs::entity from, glm::vec2 screen) {
  const Tabs& source = from.get<Tabs>();
  std::pair<flecs::entity, int> found{flecs::entity{}, 0};
  const flecs::entity front = windowAt(from.world(), screen);  // what is covered takes no drop
  from.world().each([&](flecs::entity other, const Tabs& t) {
    if (other == from || !t.detachable || t.group != source.group || found.first.is_valid() || hiddenInTree(other) ||
        (front.is_valid() && windowAround(other) != front)) {
      return;
    }
    const flecs::entity bar = barOf(other);
    if (!alive(bar)) {
      return;
    }
    // A bar without tabs has no size: then the whole Tabs takes the drop.
    const flecs::entity area = t.labels.empty() && !dockSpaceOf(other).is_valid() ? other : bar;
    const std::optional<glm::vec2> point = localInRect(area, fromScreen(windowRootOf(other), screen));
    if (!point) {
      return;
    }
    const glm::mat3 toBar = glm::inverse(area.get<WorldTransform2D>().matrix);
    // Before the first tab whose middle lies past the point, along the bar.
    int at = 0;
    for (const flecs::entity tab : tabsIn(bar)) {
      const WorldTransform2D* tabWorld = tab.try_get<WorldTransform2D>();
      const LayoutRect* tabRect = tab.try_get<LayoutRect>();
      if (tabWorld == nullptr || tabRect == nullptr) {
        continue;
      }
      const glm::vec2 middle{toBar * tabWorld->matrix * glm::vec3{tabRect->size * 0.5F, 1.0F}};
      if ((t.vertical ? point->y > middle.y : point->x > middle.x)) {
        ++at;
      }
    }
    found = {other, at};
  });
  return found;
}

// The Tabs in `window` that are not in a page of another.
std::vector<flecs::entity> topTabs(flecs::entity window) {
  std::vector<flecs::entity> found;
  const auto collect = [&found](this const auto& self, flecs::entity e) -> void {
    e.children([&](flecs::entity c) {
      if (c.has<Tabs>()) {
        found.push_back(c);
      } else {
        self(c);
      }
    });
  };
  collect(window);
  return found;
}

// Removes entry `index` (label; the page only with `destroyPage`) and keeps the selection
// on its page, or on the next one when the selected tab goes.
void removeEntry(flecs::entity tabs, int index, bool destroyPage) {
  Tabs& t = tabs.ensure<Tabs>();
  const int count = static_cast<int>(t.labels.size());
  const std::vector<flecs::entity> pages = pagesOf(tabs);
  if (destroyPage && index < static_cast<int>(pages.size())) {
    pages[static_cast<std::size_t>(index)].destruct();
  }
  if (t.keys.size() == t.labels.size()) {
    t.keys.erase(t.keys.begin() + index);
  }
  t.labels.erase(t.labels.begin() + index);
  if (index < t.selected || (index == t.selected && t.selected == count - 1)) {
    t.selected = std::max(t.selected - 1, 0);
  }
  tabs.modified<Tabs>();
  showSelected(tabs);  // the bar is rebuilt in the next update (its tab count changed)
  // A window made by detachTab() closes with its last tab (after the events: the request
  // being handled may be delivered on an entity in it).
  if (t.labels.empty()) {
    // The window around it (an in-canvas window is not its window root), bound to the world
    // itself (`tabs` may belong to a handler's stage).
    flecs::entity_t around = 0;
    for (flecs::entity e = tabs; e.id() != 0; e = e.parent()) {
      if (e.has<DetachedTabsWindow>()) {
        around = e.id();
        break;
      }
    }
    const flecs::entity window{tabs.world().get_world().c_ptr(), around};
    if (around != 0) {
      afterEvents(tabs.world(), [window] {
        // Not while another stack in it has tabs.
        if (window.is_alive() && std::ranges::all_of(topTabs(window), [](flecs::entity stack) { return stack.get<Tabs>().labels.empty(); })) {
          window.destruct();
        }
      });
    }
  }
}

flecs::entity tabAt(flecs::entity bar, int index) {
  for (const flecs::entity tab : tabsIn(bar)) {
    if (tab.get<Tab>().index == index) {
      return tab;
    }
  }
  return {};
}

// After a tab was dropped elsewhere in the bar: labels, pages and the selection follow the
// bar's new order, and the tabs are renumbered.
void applyTabOrder(flecs::entity tabs, flecs::entity bar, flecs::entity moved) {
  std::vector<int> order;  // new position -> old index
  for (const flecs::entity tab : tabsIn(bar)) {
    order.push_back(tab.get<Tab>().index);
  }
  Tabs& t = tabs.ensure<Tabs>();
  if (order.size() != t.labels.size()) {
    return;
  }
  const std::vector<flecs::entity> pages = pagesOf(tabs);
  std::vector<std::string> labels;
  std::vector<std::string> keys;
  const bool keyed = t.keys.size() == t.labels.size();
  int selected = t.selected;
  for (std::size_t to = 0; to < order.size(); ++to) {
    const auto from = static_cast<std::size_t>(order[to]);
    labels.push_back(t.labels[from]);
    if (keyed) {
      keys.push_back(t.keys[from]);
    }
    if (order[to] == t.selected) {
      selected = static_cast<int>(to);
    }
  }
  // Pages in the new order, right after the bar.
  flecs::entity previous = bar;
  for (const int from : order) {
    if (from < static_cast<int>(pages.size())) {
      placeAfter(pages[static_cast<std::size_t>(from)], previous);
      previous = pages[static_cast<std::size_t>(from)];
    }
  }
  const int movedFrom = moved.get<Tab>().index;
  int movedTo = movedFrom;
  int position = 0;
  for (const flecs::entity tab : tabsIn(bar)) {
    if (tab == moved) {
      movedTo = position;
    }
    tab.ensure<Tab>().index = position++;
  }
  t.labels = std::move(labels);
  if (keyed) {
    t.keys = std::move(keys);
  }
  t.selected = selected;
  tabs.modified<Tabs>();
  if (movedTo != movedFrom) {
    tabs.emit<TabMoved>({movedFrom, movedTo});
  }
}

// The x of a closable tab: asks to close it.
void makeCloseButton(flecs::entity tabs, flecs::entity tab, float size) {
  const float side = std::round(size * 1.1F);
  const flecs::entity close = tabs.world().entity()
                                  .child_of(tab)
                                  .add<WidgetPart>()
                                  .set<LayoutContainer>({.align = LayoutAlign::Center, .justify = LayoutJustify::Center})
                                  .set<LayoutItem>({SizeRule::fixed(side), SizeRule::fixed(side)})
                                  .set<BoxVisual>({})
                                  .set<Themed>({.radius = ThemeRadius::Round})  // colors: updateTabs
                                  .add<TabClose>()
                                  .add<Interactive>();
  makeLabel(close, "\xC3\x97", std::round(size * 0.9F), ThemeColor::TextDim).add<WidgetPart>();  // U+00D7 multiplication sign
  onClick(close, [tabs, tab](flecs::entity) { request(tabs, TabCloseRequested{.index = tab.get<Tab>().index}); });
}

// Released far from the bar: asks to move the tab to the bar under the pointer, or into a
// window of its own. Asked after the events, when a reorder has been applied.
void onTabReleased(flecs::entity tabs, flecs::entity bar, flecs::entity self, const DragEnd& end) {
  if (widgetOf<Tabs>(tabs) == nullptr || !tornOff(bar, end.pointer)) {
    return;
  }
  const glm::vec2 screen = toScreen(self, end.pointer);
  afterEvents(self.world(), [tabs, self, screen] {
    if (!alive(self) || widgetOf<Tabs>(tabs) == nullptr || !self.has<Tab>()) {
      return;
    }
    const int index = self.get<Tab>().index;
    const auto [to, at] = barAt(tabs, screen);
    if (to.is_valid()) {
      request(tabs, TabMoveRequested{.index = index, .to = to, .at = at});
      return;
    }
    // Over a stack of a dock space of the group: docked there (beside it or into it).
    if (const DockZone zone = dockZoneAt(tabs, screen); zone.stack.is_valid()) {
      if (!zone.nothing) {
        request(tabs, TabDockRequested{.index = index, .stack = zone.stack, .side = zone.side});
      }
      return;
    }
    request(tabs, TabDetachRequested{.index = index, .screenPosition = screen});
  });
}

// Moves the selected tab one place along its bar (`by`: -1 or 1), after the events: siblings
// cannot be moved while handlers run. It keeps the focus.
void moveSelectedTab(flecs::entity tabs, flecs::entity bar, int by) {
  const flecs::entity moved = tabAt(bar, tabs.get<Tabs>().selected);
  afterEvents(tabs.world(), [tabs, bar, moved, by] {
    if (widgetOf<Tabs>(tabs) == nullptr || !alive(bar) || !alive(moved) || moved.parent() != bar) {
      return;
    }
    const flecs::entity other = tabAt(bar, moved.get<Tab>().index + by);
    if (!other.is_valid()) {
      return;  // at the end of the bar
    }
    by < 0 ? placeBefore(moved, other) : placeAfter(moved, other);
    applyTabOrder(tabs, bar, moved);
  });
}

// Arrow keys move along the bar (selecting, and taking focus along), with Ctrl+Shift they
// move the tab itself if it is reorderable; Delete asks to close a closable tab.
void onTabKey(flecs::entity tabs, flecs::entity bar, flecs::entity self, KeyInput& input) {
  if (input.event.action == KeyAction::Release || widgetOf<Tabs>(tabs) == nullptr) {
    return;
  }
  const Tabs& current = tabs.get<Tabs>();
  const int count = static_cast<int>(current.labels.size());
  const int own = self.get<Tab>().index;
  // Arrows count from the selection, not from this tab: focus follows the selection
  // only in the next frame, so a second key in the same frame still arrives here.
  const int from = current.selected;
  const bool vertical = current.vertical;
  const Key key = input.event.key;
  if (input.event.modifiers == KeyModifiers{.shift = true, .control = true} && (current.reorderable || current.detachable)) {
    const bool back = key == Key::Left || (vertical && key == Key::Up);
    const bool on = key == Key::Right || (vertical && key == Key::Down);
    if (back || on) {
      input.handled = true;
      moveSelectedTab(tabs, bar, back ? -1 : 1);
      return;
    }
  }
  int target = own;
  switch (key) {
    case Key::Left: target = from - 1; break;
    case Key::Right: target = from + 1; break;
    case Key::Up:
      if (!vertical) {
        return;  // left to an outer scroll container
      }
      target = from - 1;
      break;
    case Key::Down:
      if (!vertical) {
        return;
      }
      target = from + 1;
      break;
    case Key::Home: target = 0; break;
    case Key::End: target = count - 1; break;
    case Key::Delete:
      if (current.closable) {
        input.handled = true;
        request(tabs, TabCloseRequested{.index = own});
      }
      return;
    default: return;
  }
  input.handled = true;
  target = std::clamp(target, 0, std::max(count - 1, 0));
  select(tabs, target);
  if (const flecs::entity other = tabAt(bar, target); other.is_valid()) {
    requestFocus(tabs.world(), other);
  }
}

void makeTab(flecs::entity tabs, flecs::entity bar, int index, float size) {
  const Tabs& t = tabs.get<Tabs>();
  const flecs::entity tab = tabs.world().entity()
                                .child_of(bar)
                                .add<WidgetPart>()
                                .set<LayoutContainer>({.direction = LayoutDirection::Row,
                                                       .padding = {12, 6, t.closable ? 6.0F : 12.0F, 6},
                                                       .gap = 6,
                                                       .align = LayoutAlign::Center})
                                .set<BoxVisual>({})
                                .set<Tab>({index})
                                .add<Interactive>()
                                .add<Focusable>();
  tabs.world().entity().child_of(tab).add<WidgetPart>().set<TextVisual>({.text = t.labels[static_cast<std::size_t>(index)], .size = size});
  // Handlers read the tab's index when they run: reordering renumbers the tabs.
  onClick(tab, [tabs](flecs::entity self) { select(tabs, self.get<Tab>().index); });
  if (t.closable) {
    makeCloseButton(tabs, tab, size);
    tab.observe<MiddleClick>([tabs](flecs::entity self, MiddleClick& click) {
      click.handled = true;
      request(tabs, TabCloseRequested{.index = self.get<Tab>().index});
    });
  }
  if (t.reorderable || t.detachable) {
    setUpReorderItem(bar, tab, "tab:" + std::to_string(tabs.id()));  // tabs move only within their bar
    Draggable& drag = tab.ensure<Draggable>();
    drag.horizontal = !t.vertical;  // along the bar only
    drag.vertical = t.vertical;
    // The tab stays inside its bar; where the pointer goes decides a tear-off.
    drag.confine = true;
  }
  if (t.detachable) {
    tab.observe<DragEnd>([tabs, bar](flecs::entity self, DragEnd& end) { onTabReleased(tabs, bar, self, end); });
  }
  tab.observe<KeyInput>([tabs, bar](flecs::entity self, KeyInput& input) { onTabKey(tabs, bar, self, input); });
}

void buildTabs(flecs::entity tabs, flecs::entity bar) {
  bool hadFocus = false;
  for (const flecs::entity tab : tabsIn(bar)) {
    hadFocus = hadFocus || tab.has<Focused>();
    tab.destruct();
  }
  const Tabs& t = tabs.get<Tabs>();
  const float size = t.textSize > 0.0F ? t.textSize : themeOf(tabs.world()).textSize;
  const int count = static_cast<int>(t.labels.size());
  for (int i = 0; i < count; ++i) {
    makeTab(tabs, bar, i, size);
  }
  if (hadFocus) {
    // The focused tab went with the rebuild (a tab was closed): focus the selected one.
    if (const flecs::entity selected = tabAt(bar, t.selected); selected.is_valid()) {
      requestFocus(tabs.world(), selected);
    }
  }
}

}  // namespace

namespace detail {

flecs::entity tabsHome(flecs::entity tabs) {
  flecs::entity target = tabs;
  for (int depth = 0; depth < 16; ++depth) {  // a torn-off tab of a torn-off tab...
    // A stack's dock space, which may itself be in a window torn off another.
    if (const flecs::entity dock = target.has<Tabs>() ? dockSpaceOf(target) : flecs::entity{}; dock.is_valid()) {
      target = dock;
    }
    const TabsOrigin* origin = target.try_get<TabsOrigin>();
    if (origin == nullptr || !alive(origin->origin)) {
      break;
    }
    target = origin->origin;
  }
  return target;
}

void removeTab(flecs::entity tabs, int index) { removeEntry(tabs, index, true); }

std::vector<flecs::entity> tabPages(flecs::entity tabs) { return pagesOf(tabs); }

void updateTabDropMarker(const flecs::world& world) {
  // Where the tab being torn off would land: a place in another bar of its group.
  const PointerPosition pointer = world.get<PointerPosition>();
  flecs::entity to;
  int at = 0;
  world.each([&](flecs::entity tab, const Tab&) {
    if (to.is_valid() || !tab.has<TearingOff>() || !pointer.inside) {
      return;
    }
    const TabBar* bar = tab.parent().is_valid() ? tab.parent().try_get<TabBar>() : nullptr;
    const flecs::entity window{world.c_ptr(), pointer.window};
    if (bar == nullptr || !alive(bar->owner) || !window.is_alive()) {
      return;
    }
    std::tie(to, at) = barAt(bar->owner, toScreen(window, pointer.position));
  });
  TabDropMarker& state = world.ensure<TabDropMarker>();
  if (!to.is_valid()) {
    if (alive(state.marker) && !state.marker.has<Hidden>()) {
      state.marker.add<Hidden>();
    }
    return;
  }
  if (!alive(state.marker)) {
    state.marker = world.entity()
                       .add<WidgetPart>()
                       .add<Floating>()
                       .set<Transform2D>({})
                       .set<BoxVisual>({})
                       .set<DrawOrder>({.z = 100.0F});
  }
  const flecs::entity marker = state.marker;
  const glm::vec4 accent = themeOf(world)[ThemeColor::Accent];
  const flecs::entity bar = barOf(to);
  const std::vector<flecs::entity> tabs = tabsIn(bar);
  const LayoutRect* barRect = bar.try_get<LayoutRect>();
  if (tabs.empty() || barRect == nullptr) {
    // An empty Tabs: all of it, as a dock space shows a stack.
    const LayoutRect* rect = to.try_get<LayoutRect>();
    if (rect == nullptr) {
      return;
    }
    if (marker.parent() != to) {
      marker.child_of(to);
    }
    marker.set<Transform2D>({});
    marker.set<BoxVisual>({.size = rect->size, .color = {glm::vec3{accent}, 0.22F}, .pivot = {0.0F, 0.0F},
                           .cornerRadii = CornerRadii{4.0F}});
  } else {
    // A line across the bar in the gap before tab `at` (after the last one at the end).
    const int axis = to.get<Tabs>().vertical ? 1 : 0;
    const auto start = [axis](flecs::entity tab) { return tab.get<Transform2D>().position[axis]; };
    float along = 0.0F;
    if (at < static_cast<int>(tabs.size())) {
      along = start(tabs[static_cast<std::size_t>(at)]) - 2.0F;
    } else {
      const flecs::entity last = tabs.back();
      along = start(last) + last.get<LayoutRect>().size[axis];
    }
    glm::vec2 position{0.0F};
    glm::vec2 size = barRect->size;
    position[axis] = along - 0.5F;
    size[axis] = 3.0F;
    if (marker.parent() != bar) {
      marker.child_of(bar);
    }
    marker.set<Transform2D>({.position = position});
    marker.set<BoxVisual>({.size = size, .color = accent, .pivot = {0.0F, 0.0F}, .cornerRadii = CornerRadii{1.5F}});
  }
  if (marker.has<Hidden>()) {
    marker.remove<Hidden>();
  }
}
flecs::entity tabBarOf(flecs::entity tabs) { return barOf(tabs); }

void setUpTabs(flecs::entity tabs) {
  tabs.add<TabsReady>();
  const bool vertical = tabs.get<Tabs>().vertical;
  if (!tabs.has<LayoutContainer>()) {
    tabs.set<LayoutContainer>(vertical ? LayoutContainer{.direction = LayoutDirection::Row, .gap = 12, .align = LayoutAlign::Start}
                                       : LayoutContainer{.direction = LayoutDirection::Column, .gap = 8, .align = LayoutAlign::Stretch});
  }
  // Vertical: a column of tabs as wide as the widest (each stretches to it).
  const flecs::entity bar =
      tabs.world().entity()
          .child_of(tabs)
          .add<WidgetPart>()
          .set<TabBar>({tabs})
          .set<LayoutContainer>(vertical ? LayoutContainer{.direction = LayoutDirection::Column, .gap = 2, .align = LayoutAlign::Stretch}
                                         : LayoutContainer{.direction = LayoutDirection::Row, .gap = 2});
  // The bar goes first, before pages added earlier.
  flecs::entity first;
  tabs.children([&](flecs::entity c) {
    if (!first.is_valid() && c != bar && c.has<Transform2D>()) {
      first = c;
    }
  });
  if (first.is_valid()) {
    placeBefore(bar, first);
  }
  // A tab dropped elsewhere in the bar (reorderable tabs).
  bar.observe<Reordered>([tabs, bar](Reordered& reordered) {
    if (widgetOf<Tabs>(tabs) != nullptr && alive(reordered.moved) && reordered.moved.has<Tab>()) {
      applyTabOrder(tabs, bar, reordered.moved);
    }
  });
  showSelected(tabs);
}

void updateTabs(flecs::entity tabs) {
  const flecs::entity bar = barOf(tabs);
  if (!alive(bar)) {
    return;
  }
  const Tabs& t = tabs.get<Tabs>();
  std::vector<flecs::entity> tabEntities = tabsIn(bar);
  if (tabEntities.size() != t.labels.size()) {
    buildTabs(tabs, bar);
    tabEntities = tabsIn(bar);
  }
  showSelected(tabs);  // selected may have changed from code; pages may have been added
  for (const flecs::entity tab : tabEntities) {
    const int index = tab.get<Tab>().index;
    const bool chosen = index == t.selected;
    // One Tab stop: the selected tab; arrows move between them.
    if (chosen == tab.has<OutOfTabOrder>()) {
      chosen ? tab.remove<OutOfTabOrder>() : tab.add<OutOfTabOrder>();
    }
    // The selected tab is raised; the others blend into the window until hovered.
    styleBox(tab, std::nullopt, chosen ? ThemeColor::Raised : ThemeColor::Window, true);
    styleCorners(tab, ThemeRadius::Control);
    // Dragged far enough out to be torn off: outlined in the accent color (the pointer of
    // the last frame; over another of the application's windows it is out of its bar).
    const PointerPosition pointer = tabs.world().get<PointerPosition>();
    const bool elsewhere = pointer.inside && pointer.window != windowRootOf(tab).id();
    const bool tearing =
        t.detachable && tab.has<Dragging>() && (elsewhere || (pointer.window == windowRootOf(tab).id() &&
                                                               tornOff(bar, pointer.position)));
    if (tearing != tab.has<TearingOff>()) {
      if (tearing) {
        tab.add<TearingOff>().set<BorderVisual>({.width = 2.0F});
        Themed themed = tab.get<Themed>();
        themed.border = ThemeColor::Accent;
        tab.set<Themed>(themed);
      } else {
        tab.remove<TearingOff>().remove<BorderVisual>();
      }
    }
    std::vector<flecs::entity> parts;  // collected: styling may add components
    tab.children([&](flecs::entity part) { parts.push_back(part); });
    for (const flecs::entity part : parts) {
      if (part.has<TextVisual>()) {
        setLabel(part, t.labels[static_cast<std::size_t>(index)]);
        styleText(part, std::nullopt, chosen ? ThemeColor::Text : ThemeColor::TextDim);
      }
      if (part.has<TabClose>()) {
        // Invisible until hovered, then a faint disc in the text color (any tab color,
        // either theme).
        const glm::vec4 text = themeOf(tabs.world())[ThemeColor::Text];
        const InteractiveColors colors{.normal = glm::vec4{0.0F},
                                       .hovered = {glm::vec3{text}, 0.15F},
                                       .pressed = {glm::vec3{text}, 0.25F},
                                       .dropTarget = glm::vec4{0.0F},
                                       .dragging = glm::vec4{0.0F}};
        const InteractiveColors* old = part.try_get<InteractiveColors>();
        if (old == nullptr || old->hovered != colors.hovered) {
          part.set<InteractiveColors>(colors);
        }
      }
    }
  }
}

void reorderTabs(flecs::entity tabs, std::span<const int> order) {
  Tabs& t = tabs.ensure<Tabs>();
  const std::size_t count = t.labels.size();
  const std::vector<flecs::entity> pages = pagesOf(tabs);
  std::vector<bool> seen(count, false);
  if (order.size() != count) {
    return;
  }
  for (const int from : order) {
    if (from < 0 || static_cast<std::size_t>(from) >= count || seen[static_cast<std::size_t>(from)]) {
      return;
    }
    seen[static_cast<std::size_t>(from)] = true;
  }
  std::vector<std::string> labels;
  std::vector<std::string> keys;
  const bool keyed = t.keys.size() == count;
  int selected = t.selected;
  for (std::size_t to = 0; to < count; ++to) {
    labels.push_back(t.labels[static_cast<std::size_t>(order[to])]);
    if (keyed) {
      keys.push_back(t.keys[static_cast<std::size_t>(order[to])]);
    }
    if (order[to] == t.selected) {
      selected = static_cast<int>(to);
    }
  }
  // Pages map to labels by order: the same permutation, where the pages are now.
  if (pages.size() >= count && count > 0) {
    flecs::entity previous;
    for (const int from : order) {
      const flecs::entity page = pages[static_cast<std::size_t>(from)];
      if (previous.is_valid()) {
        placeAfter(page, previous);
      } else if (page != pages.front()) {
        placeBefore(page, pages.front());
      }
      previous = page;
    }
  }
  t.labels = std::move(labels);
  if (keyed) {
    t.keys = std::move(keys);
  }
  t.selected = selected;
  tabs.modified<Tabs>();
  showSelected(tabs);
}

}  // namespace detail

const std::string& tabKey(const Tabs& tabs, std::size_t index) {
  return tabs.keys.size() == tabs.labels.size() ? tabs.keys[index] : tabs.labels[index];
}

void closeTab(flecs::entity tabs, int index) {
  const int count = static_cast<int>(tabs.get<Tabs>().labels.size());
  if (index < 0 || index >= count) {
    return;
  }
  rememberClosed(tabs, index);
  removeEntry(tabs, index, true);
}

bool moveTab(flecs::entity from, int index, flecs::entity to, int at) {
  if (!alive(from) || !alive(to) || from == to || !from.has<Tabs>() || !to.has<Tabs>()) {
    return false;
  }
  const int count = static_cast<int>(from.get<Tabs>().labels.size());
  const std::vector<flecs::entity> pages = pagesOf(from);
  if (index < 0 || index >= count || index >= static_cast<int>(pages.size())) {
    return false;
  }
  const flecs::entity page = pages[static_cast<std::size_t>(index)];
  const std::string label = from.get<Tabs>().labels[static_cast<std::size_t>(index)];
  const std::string key = tabKey(from.get<Tabs>(), static_cast<std::size_t>(index));
  removeEntry(from, index, false);
  // Into `to`: the page among its pages at `at`, the label at the same place, selected.
  const std::vector<flecs::entity> targetPages = pagesOf(to);
  Tabs& t = to.ensure<Tabs>();
  at = std::clamp(at, 0, static_cast<int>(t.labels.size()));
  page.child_of(to);
  // The page among the others (pages map to labels by order). Inside an event handler
  // the reparenting is deferred until the handler returns, so the order follows then.
  const flecs::entity before =
      at < static_cast<int>(targetPages.size()) ? targetPages[static_cast<std::size_t>(at)] : flecs::entity{};
  const flecs::entity after = before.is_valid() || targetPages.empty() ? flecs::entity{} : targetPages.back();
  const auto place = [page, before, after] {
    if (!alive(page)) {
      return;
    }
    if (alive(before)) {
      placeBefore(page, before);
    } else if (alive(after)) {
      placeAfter(page, after);
    }
  };
  if (page.parent() != to) {  // deferred (inside an event handler)
    afterEvents(to.world(), place);
  } else {
    place();
  }
  if (t.keys.size() != t.labels.size() && key != label) {
    t.keys = t.labels;  // keyed from now on: the labels were its keys so far
  }
  if (t.keys.size() == t.labels.size()) {
    t.keys.insert(t.keys.begin() + at, key);
  }
  t.labels.insert(t.labels.begin() + at, label);
  t.selected = at;
  to.modified<Tabs>();
  setShown(page, true);  // the others: updateTabs, every frame
  return true;
}

void detail::requestClosingDetachedTabs(flecs::entity window) {
  if (!window.has<DetachedTabsWindow>()) {
    return;
  }
  for (const flecs::entity tabs : topTabs(window)) {
    // Last first: closing one leaves the indices of those before it as they are.
    for (int i = static_cast<int>(tabs.get<Tabs>().labels.size()) - 1; i >= 0; --i) {
      request(tabs, TabCloseRequested{.index = i});
    }
  }
}

flecs::entity detachTab(flecs::entity tabs, int index, glm::vec2 screenPosition) {
  if (!alive(tabs) || !tabs.has<Tabs>()) {
    return {};
  }
  // A copy: making the window moves components.
  const Tabs source = tabs.get<Tabs>();  // NOLINT(performance-unnecessary-copy-initialization)
  const std::vector<flecs::entity> pages = pagesOf(tabs);
  if (index < 0 || index >= static_cast<int>(source.labels.size()) || index >= static_cast<int>(pages.size())) {
    return {};
  }
  // As large as the tabs were (the page keeps its room), the tab bar near the pointer.
  const LayoutRect* rect = tabs.try_get<LayoutRect>();
  const glm::vec2 size = rect != nullptr ? glm::max(rect->size, glm::vec2{160.0F, 100.0F}) : glm::vec2{360.0F, 240.0F};
  const flecs::entity window = makeNativeWindow(
      tabs.world(),
      {.title = source.labels[static_cast<std::size_t>(index)], .size = size + glm::vec2{16.0F},
       .position = screenPosition - glm::vec2{30.0F, 20.0F}},
      {.padding = {8.0F, 8.0F, 8.0F, 8.0F}});
  window.add<DetachedTabsWindow>();
  // Built whole here (not through moveTab): inside an event handler new entities get
  // their components only when the handler returns.
  const flecs::entity page = pages[static_cast<std::size_t>(index)];
  // Its requests go where this one's go: to a dock space for one of its stacks (the stack
  // itself may be gone by then), else to these tabs.
  const flecs::entity home = tabsHome(tabs);
  const TabsOrigin origin{flecs::entity{tabs.world().get_world().c_ptr(), home.has<DockSpace>() ? home.id() : tabs.id()}};
  // Torn off a dock space, the window is one too: other tabs can be docked beside this one.
  flecs::entity around = window;
  if (home.has<DockSpace>()) {
    around = tabs.world().entity().child_of(window).set<DockSpace>({.group = source.group});
    around.set<LayoutItem>({SizeRule::grow(), SizeRule::grow()});
    around.set<TabsOrigin>(origin);
  }
  const flecs::entity copy = tabs.world().entity().child_of(around).set<Tabs>(
      {.labels = {source.labels[static_cast<std::size_t>(index)]}, .selected = 0, .textSize = source.textSize, .vertical = source.vertical, .closable = source.closable, .reorderable = true, .detachable = true, .group = source.group, .keys = {tabKey(source, static_cast<std::size_t>(index))}});
  copy.set<LayoutItem>({SizeRule::grow(), SizeRule::grow()});
  copy.set<TabsOrigin>(origin);
  page.child_of(copy);
  setShown(page, true);
  removeEntry(tabs, index, false);
  // Bound to the world itself: inside a handler `tabs` belongs to the handler's stage,
  // which a caller must not keep using afterwards.
  return flecs::entity{tabs.world().get_world().c_ptr(), window.id()};
}

}  // namespace plum
