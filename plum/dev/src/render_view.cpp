#include "render_view.hpp"

#include <algorithm>
#include <cmath>
#include <string>

#include "plum/core/profiling.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/render/affine2d.hpp"

namespace plum::dev {

RenderView::RenderView(flecs::entity parent, float textSize) {
  panel_ = spawn(parent,
                 LayoutContainer{.direction = LayoutDirection::Column, .align = LayoutAlign::Center,
                                 .justify = LayoutJustify::Center},
                 LayoutItem{SizeRule::grow(), SizeRule::fixed(170)}, surface(ThemeColor::Surface, ThemeRadius::Control),
                 Tooltip{.text = "The selected entity drawn on its own, fitted (at most 4 times enlarged); the "
                                 "checkered squares show where it is translucent"});
  note_ = makeLabel(panel_, "Nothing selected", textSize, ThemeColor::TextDim);
}

RenderView::~RenderView() {
  if (panel_.is_alive()) {
    panel_.destruct();
  }
}

void RenderView::refresh(flecs::entity target, const IRenderer* renderer) {
  std::string note;
  if (!target.is_valid()) {
    note = "Nothing selected";
  } else if (target.has<Hidden>()) {
    note = "Hidden";
  } else if (!drawnBounds(target, renderer)) {
    note = "Draws nothing";
  }
  const bool shown = !note_.has<Hidden>();
  if (note.empty() == shown) {
    if (note.empty()) {
      note_.add<Hidden>();
    } else {
      note_.remove<Hidden>();
    }
  }
  if (!note.empty() && note_.get<TextVisual>().text != note) {
    note_.ensure<TextVisual>().text = note;
    note_.modified<TextVisual>();
  }
}

void RenderView::draw(flecs::entity target, IRenderer& renderer) {
  PLUM_ZONE_SCOPED_N("Inspector render view");
  transform_.reset();
  const LayoutRect* rect = panel_.try_get<LayoutRect>();
  const WorldTransform2D* placed = panel_.try_get<WorldTransform2D>();
  if (!target.is_alive() || target.has<Hidden>() || rect == nullptr || placed == nullptr || panel_.has<Hidden>()) {
    return;
  }
  const std::optional<ClipRect> bounds = drawnBounds(target, &renderer);
  if (!bounds) {
    return;
  }
  const ClipRect area = transformedBounds(placed->matrix, glm::vec2{0.0F}, rect->size);
  const glm::vec2 room = area.max - area.min - (2.0F * kMargin);
  if (room.x <= 0.0F || room.y <= 0.0F) {
    return;
  }
  const glm::vec2 size = glm::max(bounds->max - bounds->min, glm::vec2{1.0F});
  const float zoom = std::min({room.x / size.x, room.y / size.y, kMaxZoom});
  // The fitted entity in the middle of the panel, on whole physical pixels (at zoom 1 it
  // looks exactly as in the application).
  const float scale = renderer.contentScale() > 0.0F ? renderer.contentScale() : 1.0F;
  const glm::vec2 center = (area.min + area.max) * 0.5F;
  const glm::vec2 offset = glm::round((center - (zoom * (bounds->min + bounds->max) * 0.5F)) * scale) / scale;
  glm::mat3 view{zoom};
  view[2] = glm::vec3{offset, 1.0F};
  transform_ = view;

  // On the panel's layer and stack, above its background: under every popup of the
  // Inspector (they are stacking contexts of their own).
  EffectiveDrawOrder order = effectiveDrawOrder(panel_);
  order.z += 1.0e4F;
  const ClipRect clip = area;

  // The backdrop: squares of two shades of the panel's color under the fitted entity.
  const flecs::world inspector = panel_.world();
  const Theme& theme = themeOf(inspector);
  const glm::vec4 light = theme[ThemeColor::Surface];
  const glm::vec4 dark = glm::vec4{glm::mix(glm::vec3{light}, glm::vec3{theme[ThemeColor::Text]}, 0.12F), 1.0F};
  ClipRect fitted{offset + (zoom * bounds->min), offset + (zoom * bounds->max)};
  fitted = {glm::max(fitted.min, area.min), glm::min(fitted.max, area.max)};
  if (!fitted.empty()) {
    renderer.drawBox({.center = (fitted.min + fitted.max) * 0.5F, .size = fitted.max - fitted.min,
                      .color = glm::vec4{glm::vec3{light}, 1.0F}, .layer = order.layer, .z = order.z,
                      .stack = order.stack, .clip = clip});
    const auto columns = static_cast<int>(std::ceil((fitted.max.x - fitted.min.x) / kCell));
    const auto rows = static_cast<int>(std::ceil((fitted.max.y - fitted.min.y) / kCell));
    for (int row = 0; row < rows; ++row) {
      for (int column = row % 2; column < columns; column += 2) {
        const glm::vec2 lo = fitted.min + (glm::vec2{static_cast<float>(column), static_cast<float>(row)} * kCell);
        const glm::vec2 hi = glm::min(lo + kCell, fitted.max);
        renderer.drawBox({.center = (lo + hi) * 0.5F, .size = hi - lo, .color = dark, .layer = order.layer,
                          .z = order.z, .stack = order.stack, .clip = clip});
      }
    }
  }
  drawSubtree(target, renderer, {.transform = view, .clip = clip, .order = order});
}

}  // namespace plum::dev
