#include "engine/ecs/interaction.hpp"

#include <cmath>
#include <cstdint>
#include <optional>
#include <tuple>

#include "engine/core/profiling.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/layout.hpp"

namespace engine {
namespace {

struct Candidate {
  flecs::entity entity;
  std::uint8_t layer{};
  float z{};
  std::uint32_t sequence{};  // depth-first scene order

  [[nodiscard]] bool drawnAfter(const Candidate& other) const {
    return std::tie(layer, z, sequence) > std::tie(other.layer, other.z, other.sequence);
  }
};

// Local-space rectangle an Interactive entity can be hit in: its box, else its image.
struct HitArea {
  glm::vec2 center;
  glm::vec2 size;
};

std::optional<HitArea> hitArea(flecs::entity entity) {
  if (const LayoutRect* rect = entity.try_get<LayoutRect>()) {
    return HitArea{rect->size * 0.5F, rect->size};  // layouted: the whole rectangle
  }
  if (const BoxVisual* box = entity.try_get<BoxVisual>()) {
    return HitArea{localCenter(*box), box->size};
  }
  if (const ImageVisual* image = entity.try_get<ImageVisual>()) {
    return HitArea{localCenter(*image), image->size};
  }
  return std::nullopt;
}

bool contains(const HitArea& area, const glm::mat3& world, glm::vec2 point) {
  // Degenerate transforms (scale 0) have no area to hit.
  if (std::abs(glm::determinant(world)) < 1e-12F) {
    return false;
  }
  const glm::vec2 local{glm::inverse(world) * glm::vec3{point, 1.0F}};
  const glm::vec2 offset = glm::abs(local - area.center);
  const glm::vec2 half = glm::abs(area.size) * 0.5F;
  return offset.x <= half.x && offset.y <= half.y;
}

// Mirrors submitDrawables(): same traversal, so sequence numbers match draw order.
void pickSubtree(flecs::entity entity, const glm::mat3& parent, glm::vec2 point,
                 std::uint32_t& sequence, Candidate& best, bool& found) {
  if (entity.has<Hidden>()) {
    return;
  }
  const WorldTransform2D* own = entity.try_get<WorldTransform2D>();
  const glm::mat3& world = own != nullptr ? own->matrix : parent;
  const std::uint32_t mySequence = sequence++;

  const std::optional<HitArea> area =
      entity.has<Interactive>() ? hitArea(entity) : std::nullopt;
  if (area && contains(*area, world, point)) {
    const DrawOrder order = entity.has<DrawOrder>() ? entity.get<DrawOrder>() : DrawOrder{};
    const Candidate candidate{entity, order.layer, order.z, mySequence};
    if (!found || candidate.drawnAfter(best)) {
      best = candidate;
      found = true;
    }
  }
  entity.children(
      [&](flecs::entity child) { pickSubtree(child, world, point, sequence, best, found); });
}

bool alive(flecs::entity entity) { return entity.id() != 0 && entity.is_alive(); }

}  // namespace

void registerInteractionComponents(flecs::world& world) {
  world.component<Interactive>();
  world.component<Hovered>();
  world.component<Pressed>();
  world.component<Click>();
}

flecs::entity pick(flecs::entity root, glm::vec2 point) {
  ENGINE_ZONE_SCOPED;
  std::uint32_t sequence = 0;
  Candidate best;
  bool found = false;
  pickSubtree(root, glm::mat3{1.0F}, point, sequence, best, found);
  return found ? best.entity : flecs::entity{};
}

void PointerInteraction::update(flecs::entity root, const PointerState& pointer) {
  ENGINE_ZONE_SCOPED;
  const flecs::entity target = pointer.inside ? pick(root, pointer.position) : flecs::entity{};

  if (target != hovered_) {
    if (alive(hovered_)) {
      hovered_.remove<Hovered>();
    }
    if (alive(target)) {
      target.add<Hovered>();
    }
    hovered_ = target;
  }

  const bool pressedNow = pointer.primaryDown && !wasDown_;
  const bool releasedNow = !pointer.primaryDown && wasDown_;
  pressedThisFrame_ = pressedNow && pointer.inside;
  pressTarget_ = pressedThisFrame_ ? target : flecs::entity{};
  if (pressedNow && alive(target)) {
    pressed_ = target;
    pressed_.add<Pressed>();
  }
  if (releasedNow) {
    if (alive(pressed_)) {
      pressed_.remove<Pressed>();
      // A click needs press and release on the same entity; dragging off cancels it.
      if (pressed_ == target) {
        pressed_.emit<Click>({pointer.position});
      }
    }
    pressed_ = flecs::entity{};
  }
  wasDown_ = pointer.primaryDown;
}

}  // namespace engine
