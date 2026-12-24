// SPDX-License-Identifier: MPL-2.0
#include "keep_in_view.hpp"

#include "entity_tree_walk.hpp"
#include "plum/core/profiling.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/window_viewport.hpp"
#include "plum/render/affine2d.hpp"

namespace plum::detail {

void keepWindowsInView(const flecs::world& world, glm::vec2 fallback) {
  PLUM_ZONE_SCOPED;
  world.each([&](flecs::entity e, const StackingContext& context, Transform2D& transform) {
    if (!context.keepInView || e.has<BeingDragged>() || stackingContextOf(e) != e) {
      return;
    }
    // A window a container places is where layout puts it (layout would undo the shift).
    if (const flecs::entity parent = e.parent(); parent.id() != 0 && parent.has<LayoutContainer>() && isLayoutItem(e)) {
      return;
    }
    // The window it is shown in (several native windows), else the renderer's.
    glm::vec2 viewport = viewportOf(e);
    if (viewport.x <= 0.0F || viewport.y <= 0.0F) {
      viewport = fallback;
    }
    if (viewport.x <= 0.0F || viewport.y <= 0.0F) {
      return;
    }
    glm::vec2 lo{0.0F};
    glm::vec2 hi{0.0F};
    if (const LayoutRect* rect = e.try_get<LayoutRect>()) {
      hi = rect->size;
    } else if (const BoxVisual* box = e.try_get<BoxVisual>()) {
      lo = localCenter(*box) - (box->size * 0.5F);
      hi = lo + box->size;
    } else {
      return;
    }
    // From the parent's world transform and this frame's local one (it may have moved).
    const glm::mat3 parent = parentWorld(e);
    const ClipRect bounds =
        transformedBounds(parent * affine2D(transform.position, transform.rotation, transform.scale), lo, hi);
    glm::vec2 shift{0.0F};
    for (int axis = 0; axis < 2; ++axis) {
      if (bounds.max[axis] - bounds.min[axis] >= viewport[axis] || bounds.min[axis] < 0.0F) {
        shift[axis] = -bounds.min[axis];  // too big: keep its top-left corner in view
      } else if (bounds.max[axis] > viewport[axis]) {
        shift[axis] = viewport[axis] - bounds.max[axis];
      }
    }
    if (shift == glm::vec2{0.0F}) {
      return;
    }
    // The shift is in window pixels; the position is in the parent's space.
    if (!invertible(parent)) {
      return;
    }
    transform.position += glm::vec2{glm::inverse(parent) * glm::vec3{shift, 0.0F}};
  });
}

}  // namespace plum::detail
