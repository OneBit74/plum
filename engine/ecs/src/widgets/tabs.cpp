// Tabs: a tab bar over pages, one page shown.
#include "widget_parts.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

#include "engine/ecs/components.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/scene.hpp"

namespace engine {

using namespace detail;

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
    setShown(page, index++ == selected);
  }
}

void select(flecs::entity tabs, int index) {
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
  int selected = t.selected;
  for (std::size_t to = 0; to < order.size(); ++to) {
    const auto from = static_cast<std::size_t>(order[to]);
    labels.push_back(t.labels[from]);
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
  t.selected = selected;
  tabs.modified<Tabs>();
  if (movedTo != movedFrom) {
    tabs.emit<TabMoved>({movedFrom, movedTo});
  }
}

void buildTabs(flecs::entity tabs, flecs::entity bar) {
  bool hadFocus = false;
  for (const flecs::entity tab : tabsIn(bar)) {
    hadFocus = hadFocus || tab.has<Focused>();
    tab.destruct();
  }
  const Tabs& t = tabs.get<Tabs>();
  const float size = t.size > 0.0F ? t.size : themeOf(tabs.world()).textSize;
  const std::string kind = "tab:" + std::to_string(tabs.id());  // tabs move only within their bar
  for (int i = 0; i < static_cast<int>(t.labels.size()); ++i) {
    const flecs::entity tab = tabs.world().entity()
                                  .child_of(bar)
                                  .set<LayoutContainer>({.direction = LayoutDirection::Row,
                                                         .padding = {12, 6, t.closable ? 6.0F : 12.0F, 6},
                                                         .gap = 6,
                                                         .align = LayoutAlign::Center})
                                  .set<BoxVisual>({})
                                  .set<Tab>({i})
                                  .add<Interactive>()
                                  .add<Focusable>();
    tabs.world().entity().child_of(tab).set<TextVisual>({.text = t.labels[static_cast<std::size_t>(i)], .size = size});
    // Handlers read the tab's index when they run: reordering renumbers the tabs.
    onClick(tab, [tabs](flecs::entity self) { select(tabs, self.get<Tab>().index); });
    if (t.closable) {
      const float side = std::round(size * 1.1F);
      const flecs::entity close = tabs.world().entity()
                                      .child_of(tab)
                                      .set<LayoutContainer>({.align = LayoutAlign::Center, .justify = LayoutJustify::Center})
                                      .set<LayoutItem>({SizeRule::fixed(side), SizeRule::fixed(side)})
                                      .set<BoxVisual>({})
                                      .set<Themed>({.radius = ThemeRadius::Round})  // colors: updateTabs
                                      .add<TabClose>()
                                      .add<Interactive>();
      makeLabel(close, "\xC3\x97", std::round(size * 0.9F), ThemeColor::TextDim);  // U+00D7 multiplication sign
      onClick(close, [tabs, tab](flecs::entity) { tabs.emit<TabCloseRequested>({tab.get<Tab>().index}); });
    }
    if (t.reorderable) {
      setUpReorderItem(bar, tab, kind);
      Draggable& drag = tab.ensure<Draggable>();
      drag.horizontal = !t.vertical;  // along the bar only
      drag.vertical = t.vertical;
    }
    // Arrow keys move along the bar (selecting, and taking focus along); Delete asks to
    // close a closable tab.
    tab.observe<KeyInput>([tabs, bar](flecs::entity self, KeyInput& input) {
      if (input.event.action == KeyAction::Release) {
        return;
      }
      const Tabs& current = tabs.get<Tabs>();
      const int count = static_cast<int>(current.labels.size());
      const int i = self.get<Tab>().index;
      const bool vertical = current.vertical;
      int target = i;
      switch (input.event.key) {
        case Key::Left: target = i - 1; break;
        case Key::Right: target = i + 1; break;
        case Key::Up:
          if (!vertical) {
            return;  // left to an outer scroll container
          }
          target = i - 1;
          break;
        case Key::Down:
          if (!vertical) {
            return;
          }
          target = i + 1;
          break;
        case Key::Home: target = 0; break;
        case Key::End: target = count - 1; break;
        case Key::Delete:
          if (current.closable) {
            input.handled = true;
            tabs.emit<TabCloseRequested>({i});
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
    });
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
    if (alive(reordered.moved) && reordered.moved.has<Tab>()) {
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

}  // namespace detail

void closeTab(flecs::entity tabs, int index) {
  Tabs& t = tabs.ensure<Tabs>();
  const int count = static_cast<int>(t.labels.size());
  if (index < 0 || index >= count) {
    return;
  }
  const std::vector<flecs::entity> pages = pagesOf(tabs);
  if (index < static_cast<int>(pages.size())) {
    pages[static_cast<std::size_t>(index)].destruct();
  }
  t.labels.erase(t.labels.begin() + index);
  if (index < t.selected || (index == t.selected && t.selected == count - 1)) {
    t.selected = std::max(t.selected - 1, 0);
  }
  tabs.modified<Tabs>();
  showSelected(tabs);  // the bar is rebuilt in the next update (its tab count changed)
}

}  // namespace engine
