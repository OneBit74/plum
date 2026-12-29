// SPDX-License-Identifier: MPL-2.0
// Internal: questions about an entity and what is above it in the tree, and window points
// taken into an entity's own coordinates (what every hit test and pointer measurement works
// in). Also used by plum/dev.
#pragma once

#include <cmath>
#include <optional>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/render/affine2d.hpp"

namespace plum::detail {

/// Whether `entity` is one, and was not deleted. (is_alive() alone may not be asked of the entity 0.)
[[nodiscard]] inline bool alive(flecs::entity entity) { return entity.id() != 0 && entity.is_alive(); }

/// Whether `entity` is `root` or below it.
[[nodiscard]] inline bool isWithin(flecs::entity entity, flecs::entity root) {
  for (flecs::entity e = entity; alive(e); e = e.parent()) {
    if (e == root) {
      return true;
    }
  }
  return false;
}

/// The nearest of `entity` and its ancestors that `predicate` holds for; an invalid entity
/// without one.
template <class F>
[[nodiscard]] inline flecs::entity findAncestor(flecs::entity entity, const F& predicate) {
  for (flecs::entity e = entity; alive(e); e = e.parent()) {
    if (predicate(e)) {
      return e;
    }
  }
  return {};
}
/// The nearest with a component or tag.
template <class C>
[[nodiscard]] inline flecs::entity ancestorWith(flecs::entity entity) {
  return findAncestor(entity, [](flecs::entity e) { return e.has<C>(); });
}

/// Whether the entity or an ancestor is Hidden.
[[nodiscard]] inline bool hiddenInTree(flecs::entity entity) {
  return ancestorWith<Hidden>(entity).is_valid();
}

/// The children of `entity` in their order, event handlers included (they are children too).
[[nodiscard]] inline std::vector<flecs::entity> childrenOf(flecs::entity entity) {
  std::vector<flecs::entity> children;
  entity.children([&children](flecs::entity child) { children.push_back(child); });
  return children;
}

/// The entity's world transform, else its nearest ancestor's that has one (identity at the top).
[[nodiscard]] inline glm::mat3 nearestWorld(flecs::entity entity) {
  for (flecs::entity e = entity; alive(e); e = e.parent()) {
    if (const WorldTransform2D* world = e.try_get<WorldTransform2D>()) {
      return world->matrix;
    }
  }
  return glm::mat3{1.0F};
}

/// The world transform `entity`'s own Transform2D is relative to.
[[nodiscard]] inline glm::mat3 parentWorld(flecs::entity entity) { return nearestWorld(entity.parent()); }

/// Whether points can be taken into the coordinates of `world`: not at scale 0.
[[nodiscard]] inline bool invertible(const glm::mat3& world) { return std::abs(glm::determinant(world)) >= 1e-12F; }

/// `point` (window pixels) in the coordinates of `world`; nullopt at scale 0, which has none.
[[nodiscard]] inline std::optional<glm::vec2> toLocal(const glm::mat3& world, glm::vec2 point) {
  return invertible(world) ? std::optional{transformPoint(glm::inverse(world), point)} : std::nullopt;
}

using plum::toLocal;  // for an entity: public, scene.hpp

/// `point` (window pixels) in `entity`'s own coordinates when it is on the entity's laid-out
/// rectangle as it is seen (edges included, corners not rounded); else nullopt.
[[nodiscard]] inline std::optional<glm::vec2> localInRect(flecs::entity entity, glm::vec2 point) {
  const std::optional<glm::vec2> size = seenSize(entity);
  const std::optional<glm::vec2> local = size ? toLocal(entity, point) : std::nullopt;
  const bool inside = local && local->x >= 0.0F && local->y >= 0.0F && local->x <= size->x && local->y <= size->y;
  return inside ? local : std::nullopt;
}

/// The upright rectangle around the entity's laid-out one, in window pixels, as it is seen;
/// nullopt before it is laid out. For placing things beside it, not for hit tests.
[[nodiscard]] inline std::optional<ClipRect> laidOutBounds(flecs::entity entity) {
  const WorldTransform2D* world = entity.try_get<WorldTransform2D>();
  const std::optional<glm::vec2> size = world != nullptr ? seenSize(entity) : std::nullopt;
  return size ? std::optional{transformedBounds(world->matrix, glm::vec2{0.0F}, *size)} : std::nullopt;
}

/// The same, or that of the BoxVisual of an entity without a layout.
[[nodiscard]] inline std::optional<ClipRect> windowBounds(flecs::entity entity) {
  if (const std::optional<ClipRect> laidOut = laidOutBounds(entity)) {
    return laidOut;
  }
  const WorldTransform2D* world = entity.try_get<WorldTransform2D>();
  const BoxVisual* box = entity.try_get<BoxVisual>();
  if (world == nullptr || box == nullptr) {
    return std::nullopt;
  }
  const glm::vec2 topLeft = -box->pivot * box->size;
  return transformedBounds(world->matrix, topLeft, topLeft + box->size);
}

}  // namespace plum::detail
