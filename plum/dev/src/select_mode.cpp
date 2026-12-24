// SPDX-License-Identifier: MPL-2.0
// The Inspector's select mode: what a click selects, and the hover outline (select_mode.hpp).
#include "select_mode.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "plum/dev/dev_mode.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/render/affine2d.hpp"
#include "entity_tree.hpp"

namespace plum::dev {
namespace {

constexpr float kSamePlace = 4.0F;  // pixels: a click this close to the last one steps up
constexpr glm::vec4 kOutline{0.30F, 0.62F, 1.0F, 1.0F};
constexpr glm::vec4 kTint{0.30F, 0.62F, 1.0F, 0.16F};
constexpr glm::vec4 kTagBox{0.10F, 0.11F, 0.14F, 0.94F};
constexpr glm::vec4 kTagText{0.92F, 0.94F, 0.98F, 1.0F};
constexpr float kTagGap = 4.0F;

std::string sizeText(glm::vec2 size) {
  char text[64];
  std::snprintf(text, sizeof text, "%.0f \xC3\x97 %.0f", static_cast<double>(size.x), static_cast<double>(size.y));
  return text;
}

}  // namespace

flecs::entity ClickPicker::click(flecs::entity windowRoot, glm::vec2 point, flecs::entity selected,
                                 const IRenderer* renderer) {
  const flecs::entity hit = pickVisual(windowRoot, point, renderer);
  const bool again = last_ && lastWindow_ == windowRoot.id() && glm::distance(*last_, point) <= kSamePlace;
  last_ = point;
  lastWindow_ = windowRoot.id();
  if (again && hit.is_valid() && selected.is_alive()) {
    for (flecs::entity e = hit; e.id() != 0; e = e.parent()) {
      if (e == selected) {
        const flecs::entity parent = selected.parent();
        return parent.id() != 0 ? parent : selected;  // the window's root: stays
      }
    }
  }
  return hit;
}

HoverOverlay::HoverOverlay(const flecs::world& world, float textSize) : textSize_(textSize) {
  // Each part on the dev layer (a DrawOrder applies to its own entity; only stacking
  // contexts pass theirs on), in front of everything the application draws.
  const auto on = [](float z) { return DrawOrder{.layer = kDevLayer, .z = z}; };
  root_ = world.entity().set<Transform2D>({});
  frame_ = spawn(root_, Transform2D{});
  fill_ = spawn(frame_, Transform2D{}, BoxVisual{.color = kTint}, on(0.0F));
  border_ = spawn(frame_, Transform2D{}, BorderVisual{.color = kOutline}, on(1.0F));
  tag_ = spawn(root_, Transform2D{}, BoxVisual{.color = kTagBox, .cornerRadii = CornerRadii{4.0F}},
               LayoutContainer{.direction = LayoutDirection::Row, .padding = {6, 3, 6, 3}},
               LayoutItem{SizeRule::fit(), SizeRule::fit()}, on(12.0F));  // in front of the selection's handles
  text_ = spawn(tag_, TextVisual{.size = textSize_, .color = kTagText, .features = "tnum"}, on(13.0F));
}

void HoverOverlay::show(flecs::entity target, const ClipRect& within, const IRenderer& renderer,
                        const glm::mat3& view) {
  const WorldTransform2D* world = target.is_alive() ? target.try_get<WorldTransform2D>() : nullptr;
  const std::optional<VisualArea> area = world != nullptr ? visualArea(target, &renderer) : std::nullopt;
  if (!area) {
    target_ = {};
    return;
  }
  target_ = target;
  // The frame takes the target's world transform (translation, rotation, scale: what
  // Transform2D chains make; a skew from non-uniform scales under turns is left out).
  const glm::mat3 m = view * world->matrix;
  const Affine2DParts parts = decomposeAffine2D(m);
  const float scaleX = parts.scale.x;
  const float scaleY = parts.scale.y;
  const float det = scaleX * scaleY;
  frame_.set<Transform2D>({.position = parts.translation, .rotation = parts.rotation, .scale = parts.scale});
  fill_.set<Transform2D>({.position = area->center});
  BoxVisual& box = fill_.ensure<BoxVisual>();
  box.size = area->size;
  box.cornerRadii = area->radii;
  fill_.modified<BoxVisual>();
  // A line of about 1.5 pixels on screen, however the target is scaled.
  const float onScreen = std::max(std::sqrt(std::abs(det)), 1.0e-3F);
  border_.set<Transform2D>({.position = area->center - (area->size * 0.5F)});
  border_.set<BorderVisual>({.size = area->size, .width = 1.5F / onScreen, .color = kOutline, .cornerRadii = area->radii});

  // The label above the target's upright bounds (below when there is no room), inside the
  // window: placement, not input, so the upright box is what counts.
  const glm::vec2 scale{std::abs(scaleX), std::abs(scaleY)};
  std::string text = entityLabel(target) + "   " + sizeText(area->size);
  if (std::abs(scale.x - 1.0F) > 1.0e-3F || std::abs(scale.y - 1.0F) > 1.0e-3F) {
    char factor[48];
    std::snprintf(factor, sizeof factor, "  (shown %.0f%%)", static_cast<double>(std::sqrt(std::abs(det)) * 100.0F));
    text += factor;
  }
  if (text_.get<TextVisual>().text != text) {
    text_.ensure<TextVisual>().text = text;
    text_.modified<TextVisual>();
  }
  updateLayout(tag_, within.max - within.min, renderer);
  const glm::vec2 tagSize = tag_.get<LayoutRect>().size;
  const ClipRect bounds = transformedBounds(m, area->center - (area->size * 0.5F), area->center + (area->size * 0.5F));
  glm::vec2 at{bounds.min.x, bounds.min.y - kTagGap - tagSize.y};
  if (at.y < within.min.y) {
    at.y = bounds.max.y + kTagGap;
  }
  at = glm::clamp(at, within.min, glm::max(within.max - tagSize, within.min));
  tag_.set<Transform2D>({.position = glm::round(at)});
  updateWorldTransforms(root_);
}

void HoverOverlay::draw(IRenderer& renderer) const {
  if (target_.is_alive()) {
    submitDrawables(root_, renderer);
  }
}

void HoverOverlay::draw(IRenderer& renderer, const ClipRect& clip, const EffectiveDrawOrder& order) const {
  if (target_.is_alive()) {
    drawSubtree(root_, renderer, {.clip = clip, .order = order});
  }
}

std::string HoverOverlay::label() const { return target_.is_alive() ? text_.get<TextVisual>().text : std::string{}; }

}  // namespace plum::dev
