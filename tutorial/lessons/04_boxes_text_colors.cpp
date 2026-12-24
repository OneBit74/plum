// SPDX-License-Identifier: MIT-0
// The code of lesson 4 (see lessons.hpp).
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"

#include "lessons.hpp"

namespace tutorial {
namespace {

void textSizes(flecs::entity page) {
  // clang-format off
  // guide:begin text-sizes
  plum::makeLabel(page, "My tasks", 28.0F);
  plum::makeLabel(page, "Water the plants");
  plum::makeLabel(page, "Every Monday", 13.0F, plum::ThemeColor::TextDim);
  // guide:end
  // clang-format on
}

void longText(flecs::entity page) {
  // clang-format off
  // guide:begin long-text
  plum::spawn(
      page,
      plum::TextVisual{.text = "This text is too long for one line, so it continues below.",
                       .size = 15, .wrap = true},
      plum::Themed{.text = plum::ThemeColor::Text},
      plum::LayoutItem{.width = plum::SizeRule::fixed(200)});
  // guide:end
  // clang-format on
}

void boxLooks(flecs::entity page) {
  // clang-format off
  // guide:begin box-looks
  const plum::LayoutItem size{plum::SizeRule::fixed(120), plum::SizeRule::fixed(40)};
  const glm::vec4 violet{0.55F, 0.36F, 0.96F, 1.0F};
  const glm::vec4 halfViolet{0.55F, 0.36F, 0.96F, 0.5F};

  plum::spawn(page, size, plum::BoxVisual{.color = violet});
  plum::spawn(page, size,
              plum::BoxVisual{.color = halfViolet, .cornerRadii = glm::vec4{12}});
  plum::spawn(page, size, plum::BorderVisual{.width = 2, .color = violet});
  // guide:end
  // clang-format on
}

void taskCard(flecs::entity page) {
  // clang-format off
  // guide:begin task-card
  const flecs::entity card =
      plum::spawn(page, plum::LayoutContainer{.padding = glm::vec4{12}, .gap = 4},
                  plum::surface(plum::ThemeColor::Surface, plum::ThemeRadius::Control));
  plum::makeLabel(card, "Water the plants");
  plum::makeLabel(card, "Every Monday", 13.0F, plum::ThemeColor::TextDim);
  // guide:end
  // clang-format on
}

void pill(flecs::entity page) {
  // clang-format off
  // guide:begin pill
  const flecs::entity tag =
      plum::spawn(page, plum::LayoutContainer{.padding = {10, 3, 10, 3}},
                  plum::surface(plum::ThemeColor::Accent, plum::ThemeRadius::Round));
  plum::makeLabel(tag, "new", 13.0F, plum::ThemeColor::TextOnAccent);
  // guide:end
  // clang-format on
}

void markedCard(flecs::entity page) {
  // clang-format off
  // guide:begin marked-card
  const flecs::entity card =
      plum::spawn(page, plum::LayoutContainer{.padding = glm::vec4{12}, .gap = 4},
                  plum::BoxVisual{},
                  plum::BorderVisual{.width = 2},
                  plum::Themed{.box = plum::ThemeColor::Surface,
                               .border = plum::ThemeColor::Danger,
                               .radius = plum::ThemeRadius::Control});
  plum::makeLabel(card, "Pay the rent");
  plum::makeLabel(card, "Due today", 13.0F, plum::ThemeColor::TextDim);
  // guide:end
  // clang-format on
}

}  // namespace

std::vector<Example> boxesTextColors() {
  return {
      {"text-sizes", "A large title, a line of normal size and a small gray one", textSizes},
      {"long-text", "A sentence broken into several lines", longText},
      {"box-looks", "Three boxes: a violet one, a half transparent one with round corners, and an outline", boxLooks},
      {"task-card", "A card with the text Water the plants and a gray line below it", taskCard},
      {"pill", "A small round tag in the accent color with the text new", pill},
      {"marked-card", "The task card with a red outline", markedCard},
  };
}

}  // namespace tutorial
