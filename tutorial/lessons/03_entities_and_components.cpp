// SPDX-License-Identifier: MIT-0
// The code of lesson 3 (see lessons.hpp).
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"

#include "lessons.hpp"

namespace tutorial {
namespace {

void aBox(flecs::entity page) {
  // clang-format off
  // guide:begin a-box
  plum::spawn(page,
              plum::LayoutItem{plum::SizeRule::fixed(160), plum::SizeRule::fixed(64)},
              plum::BoxVisual{.color = {0.55F, 0.36F, 0.96F, 1.0F}});
  // guide:end
  // clang-format on
}

void moreComponents(flecs::entity page) {
  // clang-format off
  // guide:begin more-components
  const flecs::entity box =
      plum::spawn(page,
                  plum::LayoutItem{plum::SizeRule::fixed(160), plum::SizeRule::fixed(64)},
                  plum::BoxVisual{.color = {0.55F, 0.36F, 0.96F, 1.0F},
                                  .cornerRadii = glm::vec4{12}});
  box.set<plum::BorderVisual>({.width = 3, .color = {1.0F, 0.8F, 0.3F, 1.0F}});
  // guide:end
  // clang-format on
}

void aTree(flecs::entity page) {
  // clang-format off
  // guide:begin a-tree
  const flecs::entity card =
      plum::spawn(page, plum::LayoutContainer{.padding = glm::vec4{16}, .gap = 10},
                  plum::surface(plum::ThemeColor::Surface, plum::ThemeRadius::Window));
  plum::makeLabel(card, "Delete all tasks?");

  const flecs::entity buttons =
      plum::spawn(card, plum::LayoutContainer{.direction = plum::LayoutDirection::Row,
                                              .gap = 8});
  plum::makeButton(buttons, "Delete", {.role = plum::ThemeColor::Danger});
  plum::makeButton(buttons, "Cancel");
  // guide:end
  // clang-format on
}

void hideAParent(flecs::entity page) {
  // clang-format off
  // guide:begin hide-a-parent
  const flecs::entity toggle = plum::makeButton(page, "Show or hide the card");

  const flecs::entity card =
      plum::spawn(page, plum::LayoutContainer{.padding = glm::vec4{16}, .gap = 10},
                  plum::surface(plum::ThemeColor::Surface, plum::ThemeRadius::Window));
  plum::makeLabel(card, "I am a child of the card.");
  plum::makeLabel(card, "So am I.");

  toggle.observe<plum::Click>([card](plum::Click&) {
    if (card.has<plum::Hidden>()) {
      card.remove<plum::Hidden>();
    } else {
      card.add<plum::Hidden>();
    }
  });
  // guide:end
  // clang-format on
}

void cardInCard(flecs::entity page) {
  // clang-format off
  // guide:begin card-in-card
  const flecs::entity card =
      plum::spawn(page, plum::LayoutContainer{.padding = glm::vec4{16}, .gap = 10},
                  plum::surface(plum::ThemeColor::Surface, plum::ThemeRadius::Window));
  plum::makeLabel(card, "The outer card");

  const flecs::entity inner =
      plum::spawn(card, plum::LayoutContainer{.padding = glm::vec4{16}, .gap = 10},
                  plum::surface(plum::ThemeColor::Raised, plum::ThemeRadius::Window));
  plum::makeLabel(inner, "The inner card");
  // guide:end
  // clang-format on
}

void deleteTheCard(flecs::entity page) {
  // clang-format off
  // guide:begin delete-the-card
  const flecs::entity button = plum::makeButton(page, "Delete the card");

  const flecs::entity card =
      plum::spawn(page, plum::LayoutContainer{.padding = glm::vec4{16}, .gap = 10},
                  plum::surface(plum::ThemeColor::Surface, plum::ThemeRadius::Window));
  plum::makeLabel(card, "I am a child of the card.");

  button.observe<plum::Click>([card](plum::Click&) {
    if (card.is_alive()) {
      card.destruct();
    }
  });
  // guide:end
  // clang-format on
}

}  // namespace

std::vector<Example> entitiesAndComponents() {
  return {{"a-box", "A violet box", aBox},
          {"more-components", "The violet box with round corners and a yellow outline", moreComponents},
          {"a-tree", "A card with the question Delete all tasks? and two buttons side by side", aTree},
          {"hide-a-parent", "A button, and below it a card with two lines of text", hideAParent},
          {"card-in-card", "A card that holds a text and a smaller, lighter card", cardInCard},
          {"delete-the-card", "A button, and below it the card it deletes", deleteTheCard}};
}

}  // namespace tutorial
