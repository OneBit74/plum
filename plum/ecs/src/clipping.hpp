// SPDX-License-Identifier: MPL-2.0
#pragma once

// Clipping by scroll containers (and text fields), shared by the scene pass and picking.
#include <optional>

#include <glm/glm.hpp>

#include <flecs.h>

#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/render/box.hpp"
#include "plum/render/clip_rect.hpp"
#include "plum/render/renderer.hpp"
#include "layout_transition.hpp"

namespace plum::detail {

// The area an entity clips to: the rectangle lo..hi in its own coordinates, rounded by
// `radii`. `bounds` is its window bounding box; `shape` is set when the bounding box is not
// exact (rotated, sheared or rounded).
struct ContainerClip {
  ClipRect bounds;
  std::optional<ClipShape> shape;

  [[nodiscard]] bool contains(glm::vec2 point) const {
    const bool inBounds =
        point.x >= bounds.min.x && point.x < bounds.max.x && point.y >= bounds.min.y && point.y < bounds.max.y;
    return inBounds && (!shape || insideClipShape(*shape, point));
  }
};

[[nodiscard]] inline ContainerClip containerClip(const glm::mat3& world, glm::vec2 lo, glm::vec2 hi,
                                                 CornerRadii radii = CornerRadii{0.0F}) {
  ContainerClip clip{.bounds = transformedBounds(world, lo, hi), .shape = std::nullopt};
  const glm::vec2 size = hi - lo;
  const CornerRadii fitted = fitCornerRadii(size, radii);
  const bool turned = world[0][1] != 0.0F || world[1][0] != 0.0F;
  if ((turned || fitted != CornerRadii{0.0F}) && size.x > 0.0F && size.y > 0.0F) {
    const glm::vec2 center = (lo + hi) * 0.5F;
    glm::mat3 toCenter{1.0F};
    toCenter[2] = glm::vec3{-center, 1.0F};
    clip.shape = ClipShape{.toLocal = toCenter * glm::inverse(world), .halfSize = size * 0.5F, .radii = fitted};
  }
  return clip;
}

// The clip the scene pass carries down the tree: the window rectangle all clipping
// ancestors leave (for culling, and as each draw's `clip`) and the registered chain of
// those that need more than their rectangle (rotated or rounded ones), every level exact.
struct SceneClip {
  std::optional<ClipRect> rect;
  ClipId id{kNoClipId};
  // Inside a scroll container with a PinnedArea: the clip of what slides under it. (On the stack
  // of the container's own step.)
  const SceneClip* beside{nullptr};

  [[nodiscard]] bool empty() const { return rect && rect->empty(); }
};

// `outer` narrowed to `inner`: a shaped clip is registered with the renderer as a new link
// of the chain; a plain rectangle only narrows the rect.
[[nodiscard]] inline SceneClip clipInside(const SceneClip& outer, const ContainerClip& inner, IRenderer& renderer) {
  SceneClip clip{.rect = outer.rect ? intersect(*outer.rect, inner.bounds) : inner.bounds, .id = outer.id};
  if (inner.shape) {
    clip.id = renderer.addClip({.rect = *clip.rect, .shape = inner.shape, .parent = outer.id});
  }
  return clip;
}

// Whether what is pinned in the scroll container around it covers the entity. A dragged one is
// over it.
[[nodiscard]] inline bool slidesUnder(flecs::entity entity) { return entity.has<SlidesUnder>() && !entity.has<BeingDragged>(); }

// Where the rectangle of childClipSize() begins for something in the entity; `sliding`: it, or
// something around it in there, slidesUnder().
[[nodiscard]] inline glm::vec2 childClipStart(flecs::entity entity, bool sliding) {
  const PinnedArea* pinned = sliding ? entity.try_get<PinnedArea>() : nullptr;
  return {pinned != nullptr ? pinned->width : 0.0F, 0.0F};
}

// plum::cornerRadiiOf() for the scene pass, which has the entity's box and image (or nullptr) at hand.
[[nodiscard]] CornerRadii cornerRadiiOf(flecs::entity entity, const BoxVisual* box, const ImageVisual* image);

// The size of the rectangle (from the entity's origin) its subtree is clipped to: a scroll
// container's or a ClipsChildren entity's LayoutRect, else ClipsChildren::size; the LayoutRect of
// a pane whose content needs more (ClipsOverflow); nullopt for entities that do not clip.
[[nodiscard]] inline std::optional<glm::vec2> childClipSize(flecs::entity entity) {
  const LayoutRect* rect = entity.try_get<LayoutRect>();
  if (entity.has<ScrollContainer>()) {
    return rect != nullptr ? std::optional<glm::vec2>{rect->size} : std::nullopt;
  }
  if (const ClipsChildren* clips = entity.try_get<ClipsChildren>()) {
    return rect != nullptr ? rect->size : clips->size;
  }
  constexpr float kRounding = 0.5F;
  if (rect != nullptr && glm::any(glm::greaterThan(rect->contentMin, rect->size + kRounding)) && entity.has<ClipsOverflow>()) {
    return rect->size;
  }
  return std::nullopt;
}

// The same as it is seen, with what is on its way to another size (`moving`, may be null).
[[nodiscard]] inline std::optional<glm::vec2> childClipSize(flecs::entity entity, const LayoutTransitions* moving) {
  std::optional<glm::vec2> size = childClipSize(entity);
  if (const LayoutTransitions::Offset* offset = size ? resizing(moving, entity) : nullptr) {
    size = offset->seen(*size);
  }
  return size;
}

// An entity on its way to a larger size already has the content of that size. This cuts it off at the
// edges that are still coming, and only there: what sticks out elsewhere (a badge, a shadow) stays.
// Its own text may stand at the right edge and be uncovered from the left: both sides then.
// nullopt when neither the width nor the height grows. `size`: its LayoutRect's.
[[nodiscard]] inline std::optional<ContainerClip> growingClip(const LayoutTransitions::Offset& offset, const glm::mat3& world,
                                                              glm::vec2 size) {
  if (offset.sizeNow.x >= 0.0F && offset.sizeNow.y >= 0.0F) {
    return std::nullopt;
  }
  constexpr float kFar = 1.0e4F;  // past any window, and exact enough for a turned clip's distances
  const glm::vec2 seen = offset.seen(size);
  return containerClip(world, {offset.text && offset.sizeNow.x < 0.0F ? 0.0F : -kFar, -kFar},
                       {offset.sizeNow.x < 0.0F ? seen.x : size.x + kFar, offset.sizeNow.y < 0.0F ? seen.y : size.y + kFar});
}

// Whether `point` (window pixels) is where the entity's content does not show yet.
[[nodiscard]] inline bool notYetShown(const LayoutTransitions* moving, flecs::entity entity, const glm::mat3& world, glm::vec2 point) {
  const LayoutTransitions::Offset* offset = resizing(moving, entity);
  const LayoutRect* rect = offset != nullptr ? entity.try_get<LayoutRect>() : nullptr;
  if (rect == nullptr) {
    return false;
  }
  const std::optional<ContainerClip> clip = growingClip(*offset, world, rect->size);
  return clip && !clip->contains(point);
}

}  // namespace plum::detail
