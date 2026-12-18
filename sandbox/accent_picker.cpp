// The accent color window: the color picker drives the theme's accent.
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
#include "plum/ecs/widgets.hpp"

namespace sandbox {

// A small window with the engine's color picker; it sets the theme's accent color, so
// buttons, highlights, the slider knob and the card header follow while you drag. The
// color is a persistent State: the next start shows it again.
flecs::entity buildAccentPicker(flecs::entity root, SettingsStore& store) {
  const flecs::entity window = makeWindow(root, {.position = {510.0F, 355.0F}, .align = LayoutAlign::Start, .layer = 3,
                                                 .title = "Accent color", .border = true});
  const State<glm::vec4> accent = persistent(store, "theme/accent", themeOf(window.world())[ThemeColor::Accent]);
  const flecs::entity picker = child(window)
                                   .set<ColorPicker>({.color = accent.peek(), .alpha = false, .size = 140.0F})
                                   .set<Anchor>({"AccentPicker"});
  bind(picker, &ColorPicker::color, accent);
  effect(picker, [accent](flecs::entity self) {
    flecs::world ecs = self.world();
    Theme theme = themeOf(ecs);
    theme.set(ThemeColor::Accent, accent.get());
    ecs.set<Theme>(theme);
  });
  picker.observe<ColorChanged>(
      [](ColorChanged& changed) { report("accent %s", colorToHex(changed.color, false).c_str()); });
  return remembered(window, "accent");
}

}  // namespace sandbox
