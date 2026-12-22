// SPDX-License-Identifier: MIT-0
// The accent color window: the color picker drives the shown theme's accent.
#include "sandbox.hpp"

#include <cmath>
#include <string>
#include <vector>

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

// A small window with the engine's color picker; it changes the accent color of the shown
// theme (named themes, see scroll_list.cpp), so buttons, highlights, the slider knob and the
// card header follow while you drag. The picker follows the theme: another one chosen, or
// the accent changed in the Inspector's Theme tab.
flecs::entity buildAccentPicker(flecs::entity root) {
  flecs::world ecs = root.world();
  const flecs::entity window = makeWindow(root, {.position = {562.0F, 420.0F}, .align = LayoutAlign::Start, .layer = 3,
                                                 .title = "Accent color", .border = true});
  const flecs::entity picker = spawn(window,
                                     ColorPicker{.color = themeOf(ecs)[ThemeColor::Accent], .alpha = false, .size = 140.0F},
                                     Anchor{"AccentPicker"});
  ecs.observer<const Theme>().event(flecs::OnSet).each([picker](const Theme& theme) {
    if (picker.get<ColorPicker>().color != theme[ThemeColor::Accent]) {
      picker.ensure<ColorPicker>().color = theme[ThemeColor::Accent];
      picker.modified<ColorPicker>();
    }
  });
  picker.observe<ColorChanged>([](flecs::entity self, ColorChanged& changed) {
    Theme theme = themeOf(self.world());
    theme.set(ThemeColor::Accent, changed.color);
    changeCurrentTheme(self.world(), theme);
    report("accent %s", colorToHex(changed.color, false).c_str());
  });
  return remembered(window, "accent");
}

}  // namespace sandbox
