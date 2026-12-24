// SPDX-License-Identifier: MIT-0
// The code of lesson 6 (see lessons.hpp).
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"

#include "lessons.hpp"

namespace tutorial {
namespace {

void clickABox(flecs::entity page) {
  // clang-format off
  // guide:begin click-a-box
  const flecs::entity box =
      plum::spawn(page,
                  plum::LayoutItem{plum::SizeRule::fixed(160), plum::SizeRule::fixed(64)},
                  plum::BoxVisual{.color = {0.55F, 0.36F, 0.96F, 1.0F}},
                  plum::Interactive{});

  box.observe<plum::Click>([](flecs::entity self, plum::Click&) {
    if (self.has<plum::BorderVisual>()) {
      self.remove<plum::BorderVisual>();
    } else {
      self.set<plum::BorderVisual>({.width = 4, .color = {1.0F, 0.8F, 0.3F, 1.0F}});
    }
  });
  // guide:end
  // clang-format on
}

void hideAHint(flecs::entity page) {
  // clang-format off
  // guide:begin hide-a-hint
  const flecs::entity hint = plum::makeLabel(page, "Tick a task when it is done.");
  const flecs::entity button = plum::makeButton(page, "Got it");

  button.observe<plum::Click>([hint](plum::Click&) { hint.add<plum::Hidden>(); });
  // guide:end
  // clang-format on
}

void removeARow(flecs::entity page) {
  // clang-format off
  // guide:begin remove-a-row
  const flecs::entity row = plum::spawn(
      page, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 8,
                                  .align = plum::LayoutAlign::Center});
  plum::makeLabel(row, "Water the plants");
  const flecs::entity remove = plum::makeButton(row, "Remove");

  remove.observe<plum::Click>([row](plum::Click&) {
    plum::afterEvents(row.world(), [row] {
      if (row.is_alive()) {
        row.destruct();
      }
    });
  });
  // guide:end
  // clang-format on
}

void bubbling(flecs::entity page) {
  // clang-format off
  // guide:begin bubbling
  const flecs::entity card =
      plum::spawn(page, plum::LayoutContainer{.padding = glm::vec4{16}, .gap = 10},
                  plum::surface(plum::ThemeColor::Surface, plum::ThemeRadius::Window),
                  plum::Interactive{});
  plum::makeButton(card, "The card hears me");
  const flecs::entity quiet = plum::makeButton(card, "The card does not hear me");

  card.observe<plum::Click>([](flecs::entity self, plum::Click&) {
    if (self.has<plum::BorderVisual>()) {
      self.remove<plum::BorderVisual>();
    } else {
      self.set<plum::BorderVisual>({.width = 3, .color = {1.0F, 0.8F, 0.3F, 1.0F}});
    }
  });
  quiet.observe<plum::Click>([](plum::Click& click) { click.handled = true; });
  // guide:end
  // clang-format on
}

void showAgain(flecs::entity page) {
  // clang-format off
  // guide:begin show-again
  const flecs::entity hint = plum::makeLabel(page, "Tick a task when it is done.");
  const flecs::entity button = plum::makeButton(page, "Show or hide the hint");

  button.observe<plum::Click>([hint](plum::Click&) {
    if (hint.has<plum::Hidden>()) {
      hint.remove<plum::Hidden>();
    } else {
      hint.add<plum::Hidden>();
    }
  });
  // guide:end
  // clang-format on
}

void oneHandler(flecs::entity page) {
  // clang-format off
  // guide:begin one-handler
  const flecs::entity row = plum::spawn(
      page, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 8});
  const auto handler = [](flecs::entity self, plum::Click&) {
    self.set<plum::BoxVisual>({.color = {0.9F, 0.3F, 0.4F, 1.0F}});
  };
  for (int i = 0; i < 3; ++i) {
    plum::spawn(row, plum::LayoutItem{plum::SizeRule::fixed(60), plum::SizeRule::fixed(40)},
                plum::BoxVisual{.color = {0.3F, 0.7F, 0.5F, 1.0F}}, plum::Interactive{})
        .observe<plum::Click>(handler);
  }
  // guide:end
  // clang-format on
}

}  // namespace

std::vector<Example> clicksAndEvents() {
  return {
      {"click-a-box", "A violet box to click", clickABox},
      {"hide-a-hint", "A hint and a button that hides it", hideAHint},
      {"remove-a-row", "A task with a Remove button", removeARow},
      {"bubbling", "A card with two buttons", bubbling},
      {"show-again", "A hint and one button that hides and shows it", showAgain},
      {"one-handler", "Three colored boxes in a row", oneHandler},
  };
}

}  // namespace tutorial
