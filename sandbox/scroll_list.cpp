// SPDX-License-Identifier: MIT-0
// The scroll list: reorderable rows with context menus, and the theme switch.
#include "sandbox.hpp"

#include <cmath>
#include <string>
#include <vector>

#include "plum/ecs/after_events.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/themes.hpp"
#include "plum/ecs/widgets.hpp"

namespace sandbox {

// A scrolling list of 30 rows at the bottom left: wheel over it, or Tab through its rows
// (focus scrolls them into view). Rows highlight on hover like the badges. Drag the window
// by its title or padding (rows take their presses).
flecs::entity buildScrollList(flecs::entity root, SettingsStore& store) {
  const flecs::entity frame = makeWindow(root, {.position = {20.0F, 535.0F}, .width = SizeRule::fixed(190),
                                                .padding = {8, 6, 8, 8}, .gap = 6, .layer = 3,
                                                .title = "Scroll list (drag rows to reorder)"});
  // Theme switch: every themed color (windows, widgets, focus ring, text fields) follows.
  // The list shows the world's named themes: one of the sandbox's own beside the engine's,
  // and those added in the Inspector's Theme tab. Added and changed themes and the choice
  // are kept: the next start opens in the same theme.
  flecs::world ecs = root.world();
  Theme forest = Theme::dark();
  forest.set(ThemeColor::Window, {0.09F, 0.13F, 0.11F, 0.97F});
  forest.set(ThemeColor::Surface, {0.12F, 0.18F, 0.15F, 1.0F});
  forest.set(ThemeColor::Raised, {0.18F, 0.27F, 0.22F, 1.0F});
  forest.set(ThemeColor::Accent, {0.16F, 0.52F, 0.34F, 1.0F});
  setTheme(ecs, "Forest", forest);
  // A theme that changes how things are built, too: its template group has other versions of
  // the Gallery's cards and counters (Templates page; sandbox/templates/*.parchment.plum).
  Theme parchment = Theme::light();
  parchment.set(ThemeColor::Window, {0.93F, 0.87F, 0.74F, 0.98F});
  parchment.set(ThemeColor::Surface, {0.97F, 0.93F, 0.83F, 1.0F});
  parchment.set(ThemeColor::Raised, {0.86F, 0.78F, 0.62F, 1.0F});
  parchment.set(ThemeColor::Accent, {0.48F, 0.30F, 0.14F, 1.0F});
  setTheme(ecs, "Parchment", parchment);
  setThemeTemplateGroups(ecs, "Parchment", {"Parchment"});
  keepThemes(ecs, store);
  const flecs::entity themes = spawn(frame, Dropdown{.placeholder = "Theme", .textSize = 13.0F});
  const auto showThemes = [themes] {
    const std::string current = currentTheme(themes.world());
    Dropdown& dropdown = themes.ensure<Dropdown>();
    dropdown.options.clear();
    dropdown.selected = -1;
    for (const NamedTheme& theme : themesOf(themes.world()).list) {
      if (theme.name == current) {
        dropdown.selected = static_cast<int>(dropdown.options.size());
      }
      dropdown.options.push_back(theme.name);
    }
    themes.modified<Dropdown>();
  };
  showThemes();
  ecs.observer<const Themes>().event(flecs::OnSet).each([showThemes](const Themes& changed) {
    showThemes();
    report("theme %s of %zu", changed.used.c_str(), changed.list.size());
  });
  themes.observe<SelectionChanged>([](flecs::entity self, SelectionChanged& changed) {
    useTheme(self.world(), std::string{self.get<Dropdown>().options[static_cast<std::size_t>(changed.index)]});
  });
  // Rows reorder by drag and drop (the engine widget).
  const flecs::entity list =
      spawn(frame,
            LayoutContainer{.direction = LayoutDirection::Column, .gap = 2, .align = LayoutAlign::Stretch},
            LayoutItem{SizeRule::grow(), SizeRule::fixed(104)},
            ScrollContainer{},
            Persist{"list/rows"},  // scrolled where it was left, after a restart
            Themed{.radius = ThemeRadius::Window},  // rows clip to its rounded corners
            ReorderableChildren{.kind = "row"},
            LayoutTransition{});  // a dropped row and those it passed ease to their places
  // Logs the first rows' new order, for tools/web-interaction-test.mjs.
  list.observe<Reordered>([](flecs::entity self, Reordered&) {
    std::string order;
    int shown = 0;
    self.children([&](flecs::entity row) {
      const Button* button = row.try_get<Button>();
      if (button != nullptr && shown++ < 5) {
        order += (order.empty() ? "" : ",") + button->label.get<TextVisual>().text;
      }
    });
    report("rows %s", order.c_str());
  });
  for (int i = 1; i <= 30; ++i) {
    const flecs::entity row =
        makeButton(list, "Row " + std::to_string(i),
                   {.role = i % 2 == 0 ? ThemeColor::Raised : ThemeColor::Surface, .textSize = 14.0F, .padding = {8, 4, 8, 4}, .justify = LayoutJustify::Start});
    if (i == 1 || i == 3) {
      row.set<Anchor>({"row" + std::to_string(i)});
    }
    // Right click (or Shift+F10 on a focused row): a context menu; Rename is not there yet.
    row.set<ContextMenu>({.items = {{"Move to top"}, {"Move to bottom"}, {.separator = true}, {"Rename", false}},
                          .textSize = 14.0F})
        .observe<MenuChosen>([list](flecs::entity self, MenuChosen& chosen) {
          const std::string name = self.get<Button>().label.get<TextVisual>().text;
          report("menu %s on %s", self.get<ContextMenu>().items[static_cast<std::size_t>(chosen.index)].label.c_str(),
                 name.c_str());
          // The rows are the list's children; reorder after the events (see afterEvents).
          afterEvents(list.world(), [list, row = flecs::entity{list.world(), self.id()}, top = chosen.index == 0] {
            flecs::entity first;
            flecs::entity last;
            list.children([&](flecs::entity c) {
              if (c.has<Button>()) {
                first = first.is_valid() ? first : c;
                last = c;
              }
            });
            top ? placeBefore(row, first) : placeAfter(row, last);
          });
        });
  }
  return remembered(frame, "list");
}

}  // namespace sandbox
