#include "engine/ecs/interaction.hpp"

#include <cmath>
#include <cstdint>
#include <optional>
#include <tuple>

#include "engine/core/profiling.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/render/affine2d.hpp"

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
                 const std::optional<ClipRect>& clip, std::uint32_t& sequence, Candidate& best,
                 bool& found) {
  if (entity.has<Hidden>()) {
    return;
  }
  // Inside a scroll container only its visible part can be hit.
  const bool clippedAway = clip && !(point.x >= clip->min.x && point.x < clip->max.x &&
                                     point.y >= clip->min.y && point.y < clip->max.y);
  const WorldTransform2D* own = entity.try_get<WorldTransform2D>();
  const glm::mat3& world = own != nullptr ? own->matrix : parent;
  const std::uint32_t mySequence = sequence++;

  const std::optional<HitArea> area =
      entity.has<Interactive>() ? hitArea(entity) : std::nullopt;
  if (area && !clippedAway && contains(*area, world, point)) {
    const DrawOrder order = entity.has<DrawOrder>() ? entity.get<DrawOrder>() : DrawOrder{};
    const Candidate candidate{entity, order.layer, order.z, mySequence};
    if (!found || candidate.drawnAfter(best)) {
      best = candidate;
      found = true;
    }
  }
  std::optional<ClipRect> childClip = clip;
  const LayoutRect* rect = entity.try_get<LayoutRect>();
  if (entity.has<ScrollContainer>() && rect != nullptr) {
    const ClipRect bounds = transformedBounds(world, glm::vec2{0.0F}, rect->size);
    childClip = clip ? intersect(*clip, bounds) : bounds;
  }
  entity.children([&](flecs::entity child) {
    pickSubtree(child, world, point, childClip, sequence, best, found);
  });
}

bool alive(flecs::entity entity) { return entity.id() != 0 && entity.is_alive(); }

glm::mat3 localMatrix(const Transform2D& t) { return affine2D(t.position, t.rotation, t.scale); }

// World transform of the nearest ancestor that has one (identity at the top).
glm::mat3 parentWorld(flecs::entity entity) {
  for (flecs::entity p = entity.parent(); p.id() != 0; p = p.parent()) {
    if (const WorldTransform2D* world = p.try_get<WorldTransform2D>()) {
      return world->matrix;
    }
  }
  return glm::mat3{1.0F};
}

}  // namespace

void registerInteractionComponents(flecs::world& world) {
  world.component<Interactive>();
  world.component<Hovered>();
  world.component<Pressed>();
  world.component<Click>();
  world.component<Draggable>().add(flecs::With, world.component<Interactive>());
  world.component<Dragging>();
  world.component<DragStart>();
  world.component<DragMove>();
  world.component<DragEnd>();
}

flecs::entity pick(flecs::entity root, glm::vec2 point) {
  ENGINE_ZONE_SCOPED;
  std::uint32_t sequence = 0;
  Candidate best;
  bool found = false;
  pickSubtree(root, glm::mat3{1.0F}, point, std::nullopt, sequence, best, found);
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

  pressedThisFrame_ = false;
  pressTarget_ = flecs::entity{};
  for (const PointerButtonEvent& event : buttonTransitions(pointer, wasDown_)) {
    if (event.down) {
      if (pointer.inside) {  // presses outside the window do not reach the scene
        press(root, event.position);
      }
    } else {
      release(root, event.position);
    }
  }
  if (alive(dragHandle_) && pointer.primaryDown) {
    updateDrag(pointer.position);
  }
  wasDown_ = pointer.primaryDown;
}

// A press acts on what was under the pointer when the button went down.
void PointerInteraction::press(flecs::entity root, glm::vec2 at) {
  if (alive(pressed_)) {
    pressed_.remove<Pressed>();  // a press without a release (lost event): start over
  }
  endDrag();
  pressed_ = flecs::entity{};
  const flecs::entity pressedOn = pick(root, at);
  pressedThisFrame_ = true;
  pressTarget_ = pressedOn;
  if (!alive(pressedOn)) {
    return;
  }
  pressed_ = pressedOn;
  pressed_.add<Pressed>();
  if (const Draggable* draggable = pressedOn.try_get<Draggable>()) {
    const flecs::entity moved = alive(draggable->target) ? draggable->target : pressedOn;
    if (moved.has<Transform2D>()) {
      dragHandle_ = pressedOn;
      dragTarget_ = moved;
      dragActive_ = false;
      dragPressPointer_ = at;
      dragStartPosition_ = moved.get<Transform2D>().position;
      const glm::mat3 targetWorld = parentWorld(moved) * localMatrix(moved.get<Transform2D>());
      if (std::abs(glm::determinant(targetWorld)) < 1e-12F) {
        dragHandle_ = flecs::entity{};  // degenerate (scale 0): nothing to grab
        dragTarget_ = flecs::entity{};
      } else {
        dragGrabLocal_ = glm::vec2{glm::inverse(targetWorld) * glm::vec3{dragPressPointer_, 1.0F}};
      }
    }
  }
}

// A click needs press and release on the same entity; releasing elsewhere or dragging
// the entity cancels it. A drag in progress moves to the release point first.
void PointerInteraction::release(flecs::entity root, glm::vec2 at) {
  if (alive(dragHandle_)) {
    updateDrag(at);
  }
  const bool dragged = dragActive_;
  endDrag();
  if (alive(pressed_)) {
    pressed_.remove<Pressed>();
    if (!dragged && pick(root, at) == pressed_) {
      pressed_.emit<Click>({at});
    }
  }
  pressed_ = flecs::entity{};
}

void PointerInteraction::updateDrag(glm::vec2 pointer) {
  const Draggable* draggable = dragHandle_.try_get<Draggable>();
  if (draggable == nullptr || !alive(dragTarget_) || !dragTarget_.has<Transform2D>()) {
    endDrag();  // component removed or target gone: the drag ends where it is
    return;
  }
  const glm::vec2 moved = pointer - dragPressPointer_;
  if (!dragActive_) {
    if (glm::length(moved) < draggable->threshold) {
      return;
    }
    dragActive_ = true;
    dragHandle_.add<Dragging>();
    dragHandle_.emit<DragStart>({dragTarget_, dragStartPosition_, dragPressPointer_});
  }
  // Place the target so the grabbed point is under the pointer, using this frame's parent
  // transform and the target's current rotation and scale:
  //   parent * (position + R*S * grab) = pointer
  const glm::mat3 parent = parentWorld(dragTarget_);
  if (std::abs(glm::determinant(parent)) < 1e-12F) {
    return;  // degenerate parent this frame: hold still
  }
  const Transform2D& current = dragTarget_.get<Transform2D>();
  const glm::vec2 pointerInParent{glm::inverse(parent) * glm::vec3{pointer, 1.0F}};
  const glm::vec2 grabOffset{affine2D(glm::vec2{0.0F}, current.rotation, current.scale) *
                             glm::vec3{dragGrabLocal_, 1.0F}};
  glm::vec2 position = pointerInParent - grabOffset;
  if (!draggable->horizontal) {
    position.x = dragStartPosition_.x;
  }
  if (!draggable->vertical) {
    position.y = dragStartPosition_.y;
  }
  position = glm::clamp(position, draggable->min, draggable->max);
  Transform2D& transform = dragTarget_.ensure<Transform2D>();
  if (transform.position == position) {
    return;
  }
  transform.position = position;
  dragTarget_.modified<Transform2D>();
  // Show the move in this frame: world transforms were computed before this update.
  updateWorldTransforms(dragTarget_, parent);
  dragHandle_.emit<DragMove>({dragTarget_, position, pointer});
}

void PointerInteraction::endDrag() {
  if (dragActive_ && alive(dragHandle_)) {
    dragHandle_.remove<Dragging>();
    const glm::vec2 position =
        alive(dragTarget_) && dragTarget_.has<Transform2D>() ? dragTarget_.get<Transform2D>().position
                                                              : dragStartPosition_;
    dragHandle_.emit<DragEnd>({dragTarget_, position});
  }
  dragHandle_ = flecs::entity{};
  dragTarget_ = flecs::entity{};
  dragActive_ = false;
}

}  // namespace engine
