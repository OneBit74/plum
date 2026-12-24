// SPDX-License-Identifier: MIT-0
// The code of lesson 10 (see lessons.hpp).
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/themes.hpp"
#include "plum/ecs/widgets.hpp"

#include "lessons.hpp"

namespace tutorial {
namespace {

void switchTheme(flecs::entity page) {
  // clang-format off
  // guide:begin switch-theme
  const flecs::entity row = plum::spawn(
      page, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 8});
  plum::makeButton(row, "Light").observe<plum::Click>([](flecs::entity self, plum::Click&) {
    plum::useTheme(self.world(), "Light");
  });
  plum::makeButton(row, "Dark").observe<plum::Click>([](flecs::entity self, plum::Click&) {
    plum::useTheme(self.world(), "Dark");
  });
  // guide:end
  // clang-format on
}

void ownTheme(flecs::entity page) {
  // clang-format off
  // guide:begin own-theme
  plum::Theme forest = plum::Theme::dark();
  forest.set(plum::ThemeColor::Window, {0.09F, 0.14F, 0.11F, 1.0F});
  forest.set(plum::ThemeColor::Surface, {0.12F, 0.19F, 0.15F, 1.0F});
  forest.set(plum::ThemeColor::Accent, {0.20F, 0.55F, 0.33F, 1.0F});
  plum::setTheme(page.world(), "Forest", forest);

  const flecs::entity button =
      plum::makeButton(page, "Into the forest", {.role = plum::ThemeColor::Accent});
  button.observe<plum::Click>([](flecs::entity self, plum::Click&) {
    plum::useTheme(self.world(), "Forest");
  });
  // guide:end
  // clang-format on
}

void roundTheme(flecs::entity page) {
  // clang-format off
  // guide:begin round-theme
  plum::Theme round = plum::Theme::light();
  round.controlRadius = 14;
  round.set(plum::ThemeColor::Accent, {0.70F, 0.20F, 0.45F, 1.0F});
  plum::setTheme(page.world(), "Round", round);

  const flecs::entity button =
      plum::makeButton(page, "Make it round", {.role = plum::ThemeColor::Accent});
  button.observe<plum::Click>([](flecs::entity self, plum::Click&) {
    plum::useTheme(self.world(), "Round");
  });
  // guide:end
  // clang-format on
}

}  // namespace

std::vector<Example> themes() {
  return {
      {"switch-theme", "Two buttons, Light and Dark", switchTheme},
      {"own-theme", "A button that switches to a theme called Forest", ownTheme},
      {"round-theme", "A button that switches to a theme with round controls", roundTheme},
  };
}

}  // namespace tutorial
