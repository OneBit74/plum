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
#include "plum/render/affine2d.hpp"

namespace plum::detail {

/// Whether `entity` is `root` or below it.
[[nodiscard]] inline bool isWithin(flecs::entity entity, flecs::entity root) {
  for (flecs::entity e = entity; e.id() != 0 && e.is_alive(); e = e.parent()) {
    if (e == root) {
      return true;
    }
  }
  return false;
}

/// Whether the entity or an ancestor is Hidden.
[[nodiscard]] inline bool hiddenInTree(flecs::entity entity) {
  for (flecs::entity e = entity; e.id() != 0 && e.is_alive(); e = e.parent()) {
    if (e.has<Hidden>()) {
      return true;
    }
  }
  return false;
}

/// The children of `entity` in their order, event handlers included (they are children too).
[[nodiscard]] inline std::vector<flecs::entity> childrenOf(flecs::entity entity) {
  std::vector<flecs::entity> children;
  entity.children([&children](flecs::entity child) { children.push_back(child); });
  return children;
}

/// The entity's world transform, else its nearest ancestor's that has one (identity at the top).
[[nodiscard]] inline glm::mat3 nearestWorld(flecs::entity entity) {
  for (flecs::entity e = entity; e.id() != 0 && e.is_alive(); e = e.parent()) {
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

/// `point` (window pixels) in `entity`'s own coordinates; nullopt at scale 0 and before the
/// entity has a world transform.
[[nodiscard]] inline std::optional<glm::vec2> toLocal(flecs::entity entity, glm::vec2 point) {
  const WorldTransform2D* world = entity.try_get<WorldTransform2D>();
  return world != nullptr ? toLocal(world->matrix, point) : std::nullopt;
}

/// `point` (window pixels) in `entity`'s own coordinates when it is on the entity's laid-out
/// rectangle (edges included, corners not rounded); else nullopt.
[[nodiscard]] inline std::optional<glm::vec2> localInRect(flecs::entity entity, glm::vec2 point) {
  const LayoutRect* rect = entity.try_get<LayoutRect>();
  const std::optional<glm::vec2> local = rect != nullptr ? toLocal(entity, point) : std::nullopt;
  const bool inside =
      local && local->x >= 0.0F && local->y >= 0.0F && local->x <= rect->size.x && local->y <= rect->size.y;
  return inside ? local : std::nullopt;
}

}  // namespace plum::detail
