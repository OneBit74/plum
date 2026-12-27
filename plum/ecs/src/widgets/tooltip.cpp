// SPDX-License-Identifier: MPL-2.0
// Tooltip: a small popup below the hovered entity after a delay.
#include "widget_parts.hpp"

#include <algorithm>

#include "plum/ecs/animation.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/render/affine2d.hpp"

namespace plum {

using namespace detail;

namespace {

constexpr float kMaxWidth = 280.0F;  // longer text wraps
constexpr float kGap = 4.0F;         // between the entity and the tooltip
constexpr float kBelowPointer = 20.0F;  // clears the arrow cursor

// The entity's rectangle in window pixels: its LayoutRect, else its box.
std::optional<ClipRect> screenBounds(flecs::entity e) {
  const WorldTransform2D* world = e.try_get<WorldTransform2D>();
  if (world == nullptr) {
    return std::nullopt;
  }
  if (const LayoutRect* rect = e.try_get<LayoutRect>()) {
    return transformedBounds(world->matrix, glm::vec2{0.0F}, rect->size);
  }
  if (const BoxVisual* box = e.try_get<BoxVisual>()) {
    const glm::vec2 lo = localCenter(*box) - (box->size * 0.5F);
    return transformedBounds(world->matrix, lo, lo + box->size);
  }
  return std::nullopt;
}

// The part of screenBounds() that the containers around the entity show (a scroll list may
// hold far more than it shows); nullopt when that is nothing.
std::optional<ClipRect> shownBounds(flecs::entity e) {
  std::optional<ClipRect> bounds = screenBounds(e);
  if (const std::optional<ClipRect> clip = visibleClip(e); bounds && clip) {
    bounds = intersect(*bounds, *clip);
  }
  return bounds && !bounds->empty() ? bounds : std::nullopt;
}

flecs::entity tooltipOwner(flecs::entity hovered) {
  for (flecs::entity e = hovered; alive(e); e = e.parent()) {
    if (e.has<Tooltip>()) {
      return e;
    }
  }
  return {};
}

}  // namespace

namespace detail {

void updateTooltips(const flecs::world& world, const IRenderer& renderer) {
  PLUM_ZONE_SCOPED;
  TooltipState& state = world.ensure<TooltipState>();
  flecs::entity hovered;
  world.query_builder().with<Hovered>().build().each([&](flecs::entity e) { hovered = e; });  // a tag: no data
  const flecs::entity owner = tooltipOwner(hovered);
  const double time = widgetSeconds(world);
  if (owner != state.owner) {
    if (alive(state.popup)) {
      state.popup.destruct();
    }
    state = {.owner = owner, .since = time};
  }
  if (!alive(owner)) {
    return;
  }
  if (owner.has<Pressed>() || hovered.has<Pressed>()) {
    state.suppressed = true;  // a press hides it until the pointer leaves and comes back
  }
  if (state.suppressed) {
    if (alive(state.popup)) {
      state.popup.destruct();
      state.popup = flecs::entity{};
    }
    return;
  }
  // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): what it refers to moves
  const Tooltip tip = owner.get<Tooltip>();
  if (!alive(state.popup)) {
    if (tip.text.empty()) {
      return;
    }
    if (time - state.since < tip.delay) {
      requestFrame(world, tip.delay - static_cast<float>(time - state.since));  // show it on time
      return;
    }
    const float size = tip.textSize > 0.0F ? tip.textSize : themeOf(world).smallTextSize;
    state.popup = makePopup(owner, std::nullopt).set<TooltipPopup>({owner}).remove<KeepsFocus>();
    state.popup.ensure<LayoutContainer>().padding = {8, 4, 8, 5};
    state.popup.ensure<LayoutItem>().maxSize.x = kMaxWidth;
    styleCorners(state.popup, ThemeRadius::Control);
    const flecs::entity label = world.entity().child_of(state.popup)
        .add<WidgetPart>()
        .set<TextVisual>({.text = tip.text, .size = size, .wrap = true});
    styleText(label, std::nullopt, ThemeColor::Text);
  }
  // Follow the text (it may change while shown) and the owner.
  state.popup.children([&](flecs::entity label) {
    if (label.has<TextVisual>()) {
      setLabel(label, tip.text);
    }
  });
  updateLayout(state.popup, glm::vec2{0.0F}, renderer);
  if (const std::optional<ClipRect> bounds = tip.followPointer ? std::nullopt : shownBounds(owner)) {
    placePopup(state.popup, {bounds->min.x, bounds->max.y + kGap}, {bounds->min.x, bounds->min.y - kGap}, renderer);
  } else {
    const glm::vec2 at = world.get<PointerPosition>().position;
    placePopup(state.popup, {at.x, at.y + kBelowPointer}, {at.x, at.y - kGap}, renderer);
  }
}

}  // namespace detail

bool tooltipShown(const flecs::world& world) {
  const TooltipState* state = world.try_get<TooltipState>();
  return state != nullptr && alive(state->popup);
}

void hideTooltip(const flecs::world& world) {
  if (TooltipState* state = world.try_get_mut<TooltipState>(); state != nullptr && alive(state->owner)) {
    state->suppressed = true;  // the popup goes in the next update
  }
}

}  // namespace plum
