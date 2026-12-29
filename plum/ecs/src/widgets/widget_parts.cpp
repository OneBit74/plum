// SPDX-License-Identifier: MPL-2.0
// Helpers the widget files share.
#include "widget_parts.hpp"
#include "../double_click.hpp"
#include "animation_clock.hpp"

#include <chrono>

#include "plum/ecs/animation.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/theme.hpp"

namespace plum {

using namespace detail;  // the shared helpers and per-type steps (widget_parts.hpp)

namespace detail {

bool takeWidgetsChanged(const flecs::world& world) {
  WidgetsChanged* changed = world.try_get_mut<WidgetsChanged>();
  const bool pending = changed != nullptr && changed->pending;
  if (pending) {
    changed->pending = false;
  }
  return pending;
}

double widgetSeconds(const flecs::world& world) {
  if (const std::optional<double> seconds = animationSeconds(world)) {
    return *seconds;
  }
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

DividerMove followDivider(const flecs::world& world, DividerGesture& gesture, float along, bool released) {
  constexpr float kClickWobble = 3.0F;  // pixels the pointer may move in a click
  if (!gesture.held) {                  // the press
    gesture = {.pointer = along, .held = true, .lastClick = gesture.lastClick};
  }
  DividerMove move{.travel = along - gesture.pointer};
  gesture.moved = gesture.moved || std::abs(move.travel) > kClickWobble;
  if (released) {
    gesture.held = false;
    const double now = widgetSeconds(world);
    move.twice = !gesture.moved && gesture.lastClick >= 0.0 && now - gesture.lastClick < kDoubleClickSeconds;
    gesture.lastClick = gesture.moved || move.twice ? -1.0 : now;
  }
  return move;
}

// A part's box: an explicit color, or a theme role (resolved when drawing, so theme
// changes show at once). `interactive`: state colors (hover, press...) from it.
void styleBox(flecs::entity e, const std::optional<glm::vec4>& color, ThemeColor role, bool interactive) {
  Themed themed = e.has<Themed>() ? e.get<Themed>() : Themed{};
  if (color) {
    themed.box.reset();
    e.ensure<BoxVisual>().color = *color;
    if (interactive) {
      e.set<InteractiveColors>(InteractiveColors::fromBase(*color));
    }
  } else {
    themed.box = role;
    themed.interactive = interactive;
    if (e.has<InteractiveColors>()) {
      e.remove<InteractiveColors>();
    }
  }
  e.set<Themed>(themed);
}

// A part's corners: the theme's radius for `role` (resolved when drawing), unless the
// part already has a radius role or its own BoxVisual::cornerRadii.
void styleCorners(flecs::entity e, ThemeRadius role) {
  Themed themed = e.has<Themed>() ? e.get<Themed>() : Themed{};
  const BoxVisual* box = e.try_get<BoxVisual>();
  if (themed.radius || (box != nullptr && box->cornerRadii != CornerRadii{0.0F})) {
    return;
  }
  themed.radius = role;
  e.set<Themed>(themed);
}

// A part's text color: explicit, or a theme role.
void styleText(flecs::entity e, const std::optional<glm::vec4>& color, ThemeColor role) {
  Themed themed = e.has<Themed>() ? e.get<Themed>() : Themed{};
  if (color) {
    themed.text.reset();
    e.ensure<TextVisual>().color = *color;
  } else {
    themed.text = role;
  }
  e.set<Themed>(themed);
}
void setShown(flecs::entity e, bool shown) {
  if (shown == e.has<Hidden>()) {
    shown ? e.remove<Hidden>() : e.add<Hidden>();
  }
}

void setLabel(flecs::entity label, const std::string& text) {
  if (alive(label) && label.get<TextVisual>().text != text) {
    label.ensure<TextVisual>().text = text;
    markLayoutDirty(label);  // UiSystem lays out again after widgets only what is marked
  }
}

bool adjusts(const KeyEvent& event) {
  return event.action != KeyAction::Release && !event.modifiers.control && !event.modifiers.alt && !event.modifiers.super;
}

void makeAdjustable(flecs::entity e, Adjustable axes) {
  e.add<Interactive>().add<Focusable>().set<Adjustable>(axes);
}

}  // namespace detail

}  // namespace plum
