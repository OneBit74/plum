// The scroll list: reorderable rows with context menus, and the theme switch.
#include "sandbox.hpp"

#include <cmath>
#include <string>
#include <vector>

#include "engine/ecs/after_events.hpp"
#include "engine/ecs/animation.hpp"
#include "engine/ecs/bindings.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/modal.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/theme.hpp"
#include "engine/ecs/widgets.hpp"

namespace sandbox {

// A scrolling list of 30 rows at the bottom left: wheel over it, or Tab through its rows
// (focus scrolls them into view). Rows highlight on hover like the badges. Drag the window
// by its title or padding (rows take their presses).
flecs::entity buildScrollList(flecs::entity root, SettingsStore& store) {
  const flecs::entity frame = makeWindow(root, {.position = {20.0F, 535.0F}, .width = SizeRule::fixed(190),
                                                .padding = {8, 6, 8, 8}, .gap = 6, .layer = 3,
                                                .title = "Scroll list (drag rows to reorder)"});
  // Theme switch: every themed color (windows, widgets, focus ring, text fields) follows.
  // The choice is a persistent State: the next start opens in the same theme.
  const State<int> mode = persistent(store, "theme/mode", 0);
  const flecs::entity themes =
      child(frame).set<Dropdown>({.options = {"Dark theme", "Light theme"}, .selected = 0, .size = 13.0F});
  bind(themes, &Dropdown::selected, mode);
  effect(themes, [mode](flecs::entity self) {
    flecs::world ecs = self.world();
    Theme theme = mode.get() == 1 ? Theme::light() : Theme::dark();
    theme.set(ThemeColor::Accent, themeOf(ecs)[ThemeColor::Accent]);  // keep the accent
    ecs.set<Theme>(theme);
  });
  // Rows reorder by drag and drop (the engine widget).
  const flecs::entity list =
      child(frame)
          .set<LayoutContainer>({.direction = LayoutDirection::Column, .gap = 2, .align = LayoutAlign::Stretch})
          .set<LayoutItem>({SizeRule::grow(), SizeRule::fixed(104)})
          .set<ScrollContainer>({})
          .set<Persist>({"list/rows"})  // scrolled where it was left, after a restart
          .set<Themed>({.radius = ThemeRadius::Window})  // rows clip to its rounded corners
          .set<ReorderableChildren>({.kind = "row"});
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
                   {.role = i % 2 == 0 ? ThemeColor::Raised : ThemeColor::Surface, .textSize = 14.0F, .padding = {8, 4, 8, 4}});
    if (i == 1 || i == 3) {
      row.set<Anchor>({"row" + std::to_string(i)});
    }
    // Right click (or Shift+F10 on a focused row): a context menu; Rename is not there yet.
    row.set<ContextMenu>({.items = {{"Move to top"}, {"Move to bottom"}, {.separator = true}, {"Rename", false}},
                          .size = 14.0F})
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
