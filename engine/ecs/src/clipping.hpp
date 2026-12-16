#pragma once

// The clip the scene pass and picking carry down the tree: an axis-aligned window
// rectangle (the intersection of every clipping ancestor's bounds) and, where an ancestor
// is rotated or rounded, that ancestor's exact shape (the innermost such one).
#include <optional>

#include <glm/glm.hpp>

#include "engine/render/affine2d.hpp"
#include "engine/render/box.hpp"
#include "engine/render/clip_rect.hpp"

namespace engine::detail {

struct SceneClip {
  std::optional<ClipRect> rect;
  std::optional<ClipShape> shape;

  [[nodiscard]] bool empty() const { return rect && rect->empty(); }

  // Whether a window point survives the clip.
  [[nodiscard]] bool contains(glm::vec2 point) const {
    if (rect && !(point.x >= rect->min.x && point.x < rect->max.x && point.y >= rect->min.y && point.y < rect->max.y)) {
      return false;
    }
    return !shape || insideClipShape(*shape, point);
  }
};

// `outer` narrowed to the rectangle lo..hi of an entity with world transform `world` and
// corner radii `radii` (its own units). The rectangle becomes the shape when it is rotated,
// sheared or rounded; otherwise the outer shape (if any) stays.
[[nodiscard]] inline SceneClip clipInside(const SceneClip& outer, const glm::mat3& world, glm::vec2 lo, glm::vec2 hi,
                                          CornerRadii radii = CornerRadii{0.0F}) {
  const ClipRect bounds = transformedBounds(world, lo, hi);
  SceneClip clip{.rect = outer.rect ? intersect(*outer.rect, bounds) : bounds, .shape = outer.shape};
  const glm::vec2 size = hi - lo;
  const CornerRadii fitted = fitCornerRadii(size, radii);
  const bool turned = world[0][1] != 0.0F || world[1][0] != 0.0F;
  const bool rounded = fitted != CornerRadii{0.0F};
  if ((turned || rounded) && size.x > 0.0F && size.y > 0.0F) {
    const glm::vec2 center = (lo + hi) * 0.5F;
    glm::mat3 toCenter{1.0F};
    toCenter[2] = glm::vec3{-center, 1.0F};
    clip.shape = ClipShape{.toLocal = toCenter * glm::inverse(world), .halfSize = size * 0.5F, .radii = fitted};
  }
  return clip;
}

}  // namespace engine::detail
