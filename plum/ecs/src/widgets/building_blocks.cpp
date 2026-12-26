// SPDX-License-Identifier: MPL-2.0
// Building blocks: makeLabel, makeButton, makeWindow.
#include "widget_parts.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "plum/core/profiling.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/text/utf8.hpp"

namespace plum {

using namespace detail;  // the shared helpers and per-type steps (widget_parts.hpp)

flecs::entity makeLabel(flecs::entity parent, std::string text, float size, ThemeColor role) {
  const flecs::world world = parent.world();
  const float pixels = size > 0.0F ? size : themeOf(world).textSize;
  return world.entity()
      .child_of(parent)
      .set<TextVisual>({.text = std::move(text), .size = pixels})
      .set<Themed>({.text = role});
}

flecs::entity makeButton(flecs::entity parent, std::string text, const ButtonStyle& style) {
  const flecs::world world = parent.world();
  const flecs::entity button = world.entity()
                                   .child_of(parent)
                                   .set<LayoutContainer>({.direction = LayoutDirection::Row, .padding = style.padding, .justify = style.justify})
                                   .set<BoxVisual>({})
                                   .set<Themed>({.box = style.role, .interactive = true, .radius = style.radius})
                                   .add<Interactive>()
                                   .add<Focusable>();
  flecs::entity label;
  if (!text.empty()) {
    const bool onAccent = style.role == ThemeColor::Accent || style.role == ThemeColor::Danger;
    label = makeLabel(button, std::move(text), style.textSize, onAccent ? ThemeColor::TextOnAccent : ThemeColor::Text).add<WidgetPart>();
  }
  return button.set<Button>({label});
}

flecs::entity makeWindow(flecs::entity parent, const WindowStyle& style) {
  const flecs::world world = parent.world();
  Themed themed{.box = ThemeColor::Window, .radius = ThemeRadius::Window};
  if (style.border) {
    themed.border = ThemeColor::Border;
  }
  const flecs::entity window = world.entity()
                                   .child_of(parent)
                                   .set<Transform2D>({.position = style.position})
                                   .set<DrawOrder>({.layer = style.layer})
                                   .set<LayoutContainer>({.direction = LayoutDirection::Column,
                                                          .padding = style.padding,
                                                          .gap = style.gap,
                                                          .align = style.align})
                                   .set<LayoutItem>({style.width, SizeRule::fit()})
                                   .set<BoxVisual>({})
                                   .set<Themed>(themed);
  if (style.border) {
    window.set<BorderVisual>({.width = 1.0F});
  }
  if (style.draggable) {
    window.set<Draggable>({});  // children that take presses (buttons, fields, rows) keep them
  }
  if (style.shadow) {
    window.set<ShadowVisual>({});
  }
  window.set<StackingContext>({});
  if (!style.title.empty()) {
    makeLabel(window, style.title, themeOf(world).smallTextSize, ThemeColor::TextDim).add<WidgetPart>();
  }
  return window;
}

}  // namespace plum
