// Tabs: a tab bar over pages, one page shown.
#include "widget_parts.hpp"

#include <algorithm>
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

void buildTabs(flecs::entity tabs, flecs::entity bar) {
  for (const flecs::entity tab : tabsIn(bar)) {
    tab.destruct();
  }
  const Tabs& t = tabs.get<Tabs>();
  const float size = t.size > 0.0F ? t.size : themeOf(tabs.world()).textSize;
  for (int i = 0; i < static_cast<int>(t.labels.size()); ++i) {
    const flecs::entity tab = tabs.world().entity()
                                  .child_of(bar)
                                  .set<LayoutContainer>({.direction = LayoutDirection::Row, .padding = {12, 6, 12, 6}})
                                  .set<BoxVisual>({})
                                  .set<Tab>({i})
                                  .add<Interactive>()
                                  .add<Focusable>();
    tabs.world().entity().child_of(tab).set<TextVisual>({.text = t.labels[static_cast<std::size_t>(i)], .size = size});
    onClick(tab, [tabs, i](flecs::entity) { select(tabs, i); });
    // Arrow keys move along the bar (selecting, and taking focus along).
    tab.observe<KeyInput>([tabs, bar, i](KeyInput& input) {
      if (input.event.action == KeyAction::Release) {
        return;
      }
      const int count = static_cast<int>(tabs.get<Tabs>().labels.size());
      int target = i;
      const bool vertical = tabs.get<Tabs>().vertical;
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
        default: return;
      }
      input.handled = true;
      target = std::clamp(target, 0, std::max(count - 1, 0));
      select(tabs, target);
      for (const flecs::entity other : tabsIn(bar)) {
        if (other.get<Tab>().index == target) {
          requestFocus(tabs.world(), other);
        }
      }
    });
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
    tab.children([&](flecs::entity label) {
      if (label.has<TextVisual>()) {
        setLabel(label, t.labels[static_cast<std::size_t>(index)]);
        styleText(label, std::nullopt, chosen ? ThemeColor::Text : ThemeColor::TextDim);
      }
    });
  }
}

}  // namespace detail

}  // namespace engine
