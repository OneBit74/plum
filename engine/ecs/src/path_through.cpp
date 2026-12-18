#include <cmath>
#include <functional>
#include <vector>

#include "engine/core/profiling.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/scene.hpp"

namespace engine {
namespace {

bool alive(flecs::entity entity) { return entity.id() != 0 && entity.is_alive(); }

// The entity's world transform, else its nearest ancestor's (identity at the top).
glm::mat3 worldOf(flecs::entity entity) {
  for (flecs::entity e = entity; e.id() != 0; e = e.parent()) {
    if (const WorldTransform2D* world = e.try_get<WorldTransform2D>()) {
      return world->matrix;
    }
  }
  return glm::mat3{1.0F};
}

}  // namespace

void updatePathsThrough(flecs::world& world) {
  ENGINE_ZONE_SCOPED;
  std::vector<flecs::entity> owners;
  world.each([&](flecs::entity entity, const PathThrough&) { owners.push_back(entity); });
  std::vector<glm::vec2> points;
  for (const flecs::entity owner : owners) {
    if (!alive(owner) || !owner.has<PathThrough>()) {
      continue;  // a build deleted it
    }
    const PathThrough& through = owner.get<PathThrough>();
    const glm::mat3 own = worldOf(owner);
    if (std::abs(glm::determinant(own)) < 1e-12F) {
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

}  // namespace engine
