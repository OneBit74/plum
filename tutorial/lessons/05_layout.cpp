// SPDX-License-Identifier: MIT-0
// The code of lesson 5 (see lessons.hpp).
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"

#include "lessons.hpp"

namespace tutorial {
namespace {

// A panel whose corner the reader drags, to see what the layout does with more or less room.
flecs::entity resizable(flecs::entity page) {
  const flecs::entity panel =
      plum::spawn(page, plum::LayoutContainer{.padding = glm::vec4{12}, .gap = 12, .align = plum::LayoutAlign::Stretch},
                  plum::LayoutItem{.width = plum::SizeRule::fixed(300), .height = plum::SizeRule::fixed(184), .minSize = {0, 0}},
                  plum::BoxVisual{}, plum::BorderVisual{},
                  plum::Themed{.box = plum::ThemeColor::Window, .border = plum::ThemeColor::Border});
  plum::spawn(panel, plum::ResizeHandle{.vertical = true, .min = {220, 150}, .max = {420, 300}});
  return panel;
}

void rowAndColumn(flecs::entity page) {
  // clang-format off
  // guide:begin row-and-column
  plum::makeLabel(page, "The page is a column.");
  plum::makeLabel(page, "This row is one of its items:");

  const flecs::entity row = plum::spawn(
      page, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 8});
  plum::makeButton(row, "One");
  plum::makeButton(row, "Two");
  plum::makeButton(row, "Three");
  // guide:end
  // clang-format on
}

void paddingAndGap(flecs::entity page) {
  // clang-format off
  // guide:begin padding-and-gap
  const flecs::entity card =
      plum::spawn(page, plum::LayoutContainer{.padding = glm::vec4{24}, .gap = 12},
                  plum::surface(plum::ThemeColor::Surface));
  plum::makeLabel(card, "24 pixels to every edge,");
  plum::makeLabel(card, "12 pixels to the next text.");
  // guide:end
  // clang-format on
}

void grow(flecs::entity page) {
  page = resizable(page);
  // clang-format off
  // guide:begin grow
  const flecs::entity row = plum::spawn(
      page, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 8});
  plum::spawn(row, plum::LayoutItem{.width = plum::SizeRule::grow(),
                                    .height = plum::SizeRule::fixed(30)},
              plum::surface(plum::ThemeColor::Field, plum::ThemeRadius::Control));
  plum::makeButton(row, "Add", {.role = plum::ThemeColor::Accent});
  // guide:end
  // clang-format on
}

void appFrame(flecs::entity page) {
  page = resizable(page);
  // clang-format off
  // guide:begin app-frame
  const plum::LayoutContainer rowLayout{.direction = plum::LayoutDirection::Row, .gap = 8,
                                        .align = plum::LayoutAlign::Center};

  const flecs::entity top = plum::spawn(page, rowLayout);
  plum::spawn(top, plum::LayoutItem{.width = plum::SizeRule::grow(),
                                    .height = plum::SizeRule::fixed(30)},
              plum::surface(plum::ThemeColor::Field, plum::ThemeRadius::Control));
  plum::makeButton(top, "Add", {.role = plum::ThemeColor::Accent});

  plum::spawn(page, plum::LayoutItem{.width = plum::SizeRule::grow(),
                                     .height = plum::SizeRule::grow()},
              plum::surface(plum::ThemeColor::Surface, plum::ThemeRadius::Control));

  const flecs::entity bottom = plum::spawn(page, rowLayout);
  plum::makeLabel(bottom, "3 tasks left", 0, plum::ThemeColor::TextDim);
  plum::makeButton(bottom, "Remove done").set<plum::LayoutItem>({.pushToEnd = true});
  // guide:end
  // clang-format on
}

void twoToOne(flecs::entity page) {
  page = resizable(page);
  // clang-format off
  // guide:begin two-to-one
  const flecs::entity row = plum::spawn(
      page, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 8});
  plum::spawn(row, plum::LayoutItem{.width = plum::SizeRule::grow(2),
                                    .height = plum::SizeRule::fixed(40)},
              plum::surface(plum::ThemeColor::Accent));
  plum::spawn(row, plum::LayoutItem{.width = plum::SizeRule::grow(1),
                                    .height = plum::SizeRule::fixed(40)},
              plum::surface(plum::ThemeColor::Danger));
  // guide:end
  // clang-format on
}

void inTheMiddle(flecs::entity page) {
  // clang-format off
  // guide:begin in-the-middle
  const flecs::entity box =
      plum::spawn(page, plum::LayoutContainer{.align = plum::LayoutAlign::Center,
                                              .justify = plum::LayoutJustify::Center},
                  plum::LayoutItem{plum::SizeRule::fixed(240), plum::SizeRule::fixed(100)},
                  plum::surface(plum::ThemeColor::Surface));
  plum::makeLabel(box, "Nothing to do");
  // guide:end
  // clang-format on
}

}  // namespace

std::vector<Example> layout() {
  return {
      {"row-and-column", "Two texts above a row with three buttons", rowAndColumn},
      {"padding-and-gap", "Two texts in a box, with space around and between them", paddingAndGap},
      {"grow", "A gray area that fills the row, and a button at its end", grow},
      {"app-frame", "The frame of the to-do app: an input row, a large list area and a row with a button at its end", appFrame},
      {"two-to-one", "Two boxes in a row, the left one twice as wide", twoToOne},
      {"in-the-middle", "A text in the middle of a large box", inTheMiddle},
  };
}

}  // namespace tutorial
