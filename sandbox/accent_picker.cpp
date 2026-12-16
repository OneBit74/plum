// The accent color window: the color picker drives the theme's accent.
#include "sandbox.hpp"

#include <cmath>
#include <string>
#include <vector>

#include "engine/ecs/animation.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/modal.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/theme.hpp"
#include "engine/ecs/widgets.hpp"

namespace sandbox {

// A small window with the engine's color picker; it sets the theme's accent color, so
// buttons, highlights, the slider knob and the card header follow while you drag.
flecs::entity buildAccentPicker(flecs::entity root) {
  const flecs::entity window = makeWindow(root, {.position = {510.0F, 355.0F}, .align = LayoutAlign::Start, .layer = 3,
                                                 .title = "Accent color", .border = true});
  child(window)
      .set<ColorPicker>({.color = themeOf(window.world())[ThemeColor::Accent], .alpha = false, .size = 140.0F})
      .set<Anchor>({"AccentPicker"})
      .observe<ColorChanged>([](flecs::entity self, ColorChanged& changed) {
        flecs::world ecs = self.world();
        Theme theme = themeOf(ecs);
        theme.set(ThemeColor::Accent, changed.color);
        ecs.set<Theme>(theme);
        report("accent %s", colorToHex(changed.color, false).c_str());
      });
  return window;
}

}  // namespace sandbox
