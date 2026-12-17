// Helpers the widget files share.
#include "widget_parts.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "engine/core/profiling.hpp"
#include "engine/ecs/animation.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/text_field.hpp"
#include "engine/ecs/theme.hpp"
#include "engine/render/affine2d.hpp"
#include "engine/text/utf8.hpp"

namespace engine {

using namespace detail;  // the shared helpers and per-type steps (widget_parts.hpp)

namespace detail {

bool alive(flecs::entity e) { return e.id() != 0 && e.is_alive(); }

bool takeWidgetsChanged(flecs::world& world) {
  WidgetsChanged* changed = world.try_get_mut<WidgetsChanged>();
  const bool pending = changed != nullptr && changed->pending;
  if (pending) {
    changed->pending = false;
  }
  return pending;
}

float widgetSeconds(const flecs::world& world) {
  if (const AnimationClock* clock = world.try_get<AnimationClock>(); clock != nullptr && clock->started) {
    return clock->last.seconds;
  }
  return std::chrono::duration<float>(std::chrono::steady_clock::now().time_since_epoch()).count();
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

bool hiddenInTree(flecs::entity e) {
  for (; e.id() != 0 && e.is_alive(); e = e.parent()) {
    if (e.has<Hidden>()) {
      return true;
    }
  }
  return false;
}

}  // namespace detail

}  // namespace engine
