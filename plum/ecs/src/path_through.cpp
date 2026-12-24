// SPDX-License-Identifier: MPL-2.0
#include <cmath>
#include <functional>
#include <vector>

#include "plum/core/profiling.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/scene.hpp"
#include "entity_tree_walk.hpp"

namespace plum {
namespace {

bool alive(flecs::entity entity) { return entity.id() != 0 && entity.is_alive(); }

}  // namespace

void updatePathsThrough(const flecs::world& world) {
  PLUM_ZONE_SCOPED;
  std::vector<flecs::entity> owners;
  world.each([&](flecs::entity entity, const PathThrough&) { owners.push_back(entity); });
  std::vector<glm::vec2> points;
  for (const flecs::entity owner : owners) {
    if (!alive(owner) || !owner.has<PathThrough>()) {
      continue;  // a build deleted it
    }
    const PathThrough& through = owner.get<PathThrough>();
    const glm::mat3 own = detail::nearestWorld(owner);
    if (!detail::invertible(own)) {
      continue;  // scale 0: no coordinates to take the points into
    }
    const glm::mat3 toLocal = glm::inverse(own);
    points.clear();
    bool complete = true;
    for (const flecs::entity point : through.points) {
      const WorldTransform2D* placed = alive(point) ? point.try_get<WorldTransform2D>() : nullptr;
      if (placed == nullptr) {
        complete = false;
        break;
      }
      points.emplace_back(toLocal * placed->matrix[2]);
    }
    if (!complete) {
      if (!through.last.empty() || owner.has<PathVisual>()) {
        owner.ensure<PathThrough>().last.clear();
        owner.remove<PathVisual>();
      }
      continue;
    }
    if (points == through.last && owner.has<PathVisual>()) {
      continue;
    }
    // Copies: setting PathVisual the first time moves the entity to another table, and
    // the build may change the world.
    const std::function<PathVisual(std::span<const glm::vec2>)> build = through.build;
    owner.ensure<PathThrough>().last = points;
    if (build) {
      owner.set<PathVisual>(build(points));
    }
  }
}

}  // namespace plum
