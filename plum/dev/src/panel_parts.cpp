#include "panel_parts.hpp"

#include <cmath>

#include "plum/ecs/components.hpp"

namespace plum::dev {
namespace {

constexpr float kCell = 8.0F;  // the backdrop's squares

}  // namespace

void setText(flecs::entity label, const std::string& text) {
  if (label.get<TextVisual>().text != text) {
    label.ensure<TextVisual>().text = text;
    label.modified<TextVisual>();
  }
}

void setShown(flecs::entity e, bool shown) {
  if (shown == e.has<Hidden>()) {
    if (shown) {
      e.remove<Hidden>();
    } else {
      e.add<Hidden>();
    }
  }
}

bool isShown(flecs::entity e) {
  if (!e.is_valid() || !e.is_alive()) {
    return false;
  }
  for (flecs::entity at = e; at.is_valid() && at.id() != 0; at = at.parent()) {
    if (at.has<Hidden>()) {
      return false;
    }
  }
  return true;
}

void drawCheckers(IRenderer& renderer, const Theme& theme, const ClipRect& area, const ClipRect& clip,
                  const EffectiveDrawOrder& order) {
  const ClipRect shown{glm::max(area.min, clip.min), glm::min(area.max, clip.max)};
  if (shown.empty()) {
    return;
  }
  const glm::vec4 light = theme[ThemeColor::Surface];
  const glm::vec4 dark = glm::vec4{glm::mix(glm::vec3{light}, glm::vec3{theme[ThemeColor::Text]}, 0.12F), 1.0F};
  renderer.drawBox({.center = (shown.min + shown.max) * 0.5F, .size = shown.max - shown.min,
                    .color = glm::vec4{glm::vec3{light}, 1.0F}, .layer = order.layer, .z = order.z,
                    .stack = order.stack, .clip = clip});
  const auto columns = static_cast<int>(std::ceil((shown.max.x - shown.min.x) / kCell));
  const auto rows = static_cast<int>(std::ceil((shown.max.y - shown.min.y) / kCell));
  for (int row = 0; row < rows; ++row) {
    for (int column = row % 2; column < columns; column += 2) {
      const glm::vec2 lo = shown.min + (glm::vec2{static_cast<float>(column), static_cast<float>(row)} * kCell);
      const glm::vec2 hi = glm::min(lo + kCell, shown.max);
      renderer.drawBox({.center = (lo + hi) * 0.5F, .size = hi - lo, .color = dark, .layer = order.layer,
                        .z = order.z, .stack = order.stack, .clip = clip});
    }
  }
}

}  // namespace plum::dev
