// SPDX-License-Identifier: MIT-0
// The code of lesson 15 (see lessons.hpp). What it changes in the app is in examples/tasks.
#include <string>

#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"

#include "lessons.hpp"

namespace tutorial {
namespace {

// clang-format off
// guide:begin card-bundle
struct Card : plum::Bundle {
  plum::LayoutContainer layout{.padding = glm::vec4{16}, .gap = 8};
  plum::LayoutItem item{.width = plum::SizeRule::fixed(220)};
  plum::Surface look = plum::surface(plum::ThemeColor::Surface,
                                     plum::ThemeRadius::Window);
};
// guide:end

void cards(flecs::entity page) {
  // guide:begin cards
  const flecs::entity first = plum::spawn(page, Card{});
  plum::makeLabel(first, "A card");

  const flecs::entity wide =
      plum::spawn(page, Card{.item = {.width = plum::SizeRule::fixed(320)}});
  plum::makeLabel(wide, "A wider card");
  // guide:end
}

// guide:begin card-function
// A card with a heading. Returns the card, so that the caller can put more into it.
flecs::entity makeCard(flecs::entity parent, const std::string& title) {
  const flecs::entity card = plum::spawn(parent, Card{});
  plum::makeLabel(card, title, 20.0F);
  return card;
}
// guide:end

void cardFunction(flecs::entity page) {
  // guide:begin card-function-use
  const flecs::entity today = makeCard(page, "Today");
  plum::makeLabel(today, "Water the plants");
  const flecs::entity tomorrow = makeCard(page, "Tomorrow");
  plum::makeLabel(tomorrow, "Call Ada");
  // guide:end
}

// guide:begin hint-bundle
struct Hint : plum::Bundle {
  plum::TextVisual text{.size = 13};
  plum::Themed theme{.text = plum::ThemeColor::TextDim};
};
// guide:end

void hint(flecs::entity page) {
  // guide:begin hint-use
  plum::spawn(page, Hint{.text = {.text = "Tick a task when it is done.", .size = 13}});
  // guide:end
}

// guide:begin urgent-card
struct UrgentCard : plum::Bundle {
  Card card;
  plum::BorderVisual border{.width = 2};
};
// guide:end

void urgentCard(flecs::entity page) {
  // guide:begin urgent-card-use
  const flecs::entity card = plum::spawn(page, UrgentCard{});
  card.ensure<plum::Themed>().border = plum::ThemeColor::Danger;
  plum::makeLabel(card, "Pay the rent");
  // guide:end
}
// clang-format on

}  // namespace

std::vector<Example> buildingBlocks() {
  return {
      {"cards", "Two cards, the second one wider", cards},
      {"card-function-use", "Two cards with the headings Today and Tomorrow", cardFunction},
      {"hint-use", "A line of small, dim text", hint},
      {"urgent-card-use", "A card with a red outline", urgentCard},
  };
}

}  // namespace tutorial
