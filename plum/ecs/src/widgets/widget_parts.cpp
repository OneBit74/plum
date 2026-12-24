// SPDX-License-Identifier: MPL-2.0
// Helpers the widget files share.
#include "widget_parts.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "plum/core/profiling.hpp"
#include "plum/ecs/animation.hpp"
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

namespace detail {

bool alive(flecs::entity e) { return e.id() != 0 && e.is_alive(); }

bool takeWidgetsChanged(const flecs::world& world) {
  WidgetsChanged* changed = world.try_get_mut<WidgetsChanged>();
  const bool pending = changed != nullptr && changed->pending;
  if (pending) {
    changed->pending = false;
  }
  return pending;
}

double widgetSeconds(const flecs::world& world) {
  if (const AnimationClock* clock = world.try_get<AnimationClock>(); clock != nullptr && clock->started) {
    return clock->last.seconds;
  }
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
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

std::optional<LocalArrow> localArrow(flecs::entity e, Key key) {
  const bool sideways = key == Key::Left || key == Key::Right;
  if (!sideways && key != Key::Up && key != Key::Down) {
    return std::nullopt;
  }
  const int along = sideways ? 0 : 1;
  const float way = key == Key::Right || key == Key::Down ? 1.0F : -1.0F;
  const WorldTransform2D* world = e.try_get<WorldTransform2D>();
  if (world == nullptr) {
    return LocalArrow{.axis = along, .sign = way};
  }
  // How much of each of its axes points along the arrow; turned by 45 degrees both do, and it
  // counts as not turned.
  const auto part = [&](int axis) {
    const glm::vec2 direction{world->matrix[axis]};
    const float length = glm::length(direction);
    return length > 0.0F ? direction[along] / length : 0.0F;
  };
  const float own = part(along);
  const float other = part(1 - along);
  const bool turned = std::abs(other) > std::abs(own) + 1e-3F;
  return LocalArrow{.axis = turned ? 1 - along : along, .sign = (turned ? other : own) < 0.0F ? -way : way};
}

bool adjusts(const KeyEvent& event) {
  return event.action != KeyAction::Release && !event.modifiers.control && !event.modifiers.alt && !event.modifiers.super;
}

void makeAdjustable(flecs::entity e) {
  e.add<Interactive>().add<Focusable>().add<NotActivated>().set<TakesScrollKeys>({});
}

void keepKeysAlong(flecs::entity e, glm::bvec2 axes) {
  TakesScrollKeys takes{.upDown = false, .leftRight = false};
  for (const Key key : {Key::Right, Key::Down}) {
    const std::optional<LocalArrow> arrow = localArrow(e, key);
    (key == Key::Right ? takes.leftRight : takes.upDown) = arrow && axes[arrow->axis];
  }
  if (TakesScrollKeys* now = e.try_get_mut<TakesScrollKeys>(); now != nullptr && !(*now == takes)) {
    *now = takes;
  }
}

}  // namespace detail

}  // namespace plum
