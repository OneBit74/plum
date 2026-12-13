#pragma once

#include <flecs.h>
#include <glm/glm.hpp>

#include "engine/platform/window.hpp"

namespace engine {

/// Tag: the entity's BoxVisual rectangle (or ImageVisual, if it has no box) reacts to the
/// pointer (pick, hover, click).
struct Interactive {};
/// Tag maintained by PointerInteraction: the pointer is over this entity (topmost only).
struct Hovered {};
/// Tag maintained by PointerInteraction: the primary button went down on this entity and
/// has not been released yet.
struct Pressed {};

/// Event emitted on an entity when the primary button is pressed and released on it.
/// Subscribe with entity.observe<Click>([](Click& click) { ... }).
struct Click {
  glm::vec2 position{0.0F};  // framebuffer pixels
};

/// Registers the interaction tags and the Click event.
void registerInteractionComponents(flecs::world& world);

/// The topmost Interactive, visible entity below `root` whose hit area contains `point`
/// (framebuffer pixels), or an invalid entity. "Topmost" follows draw order: layer, then
/// z, then scene order. Uses WorldTransform2D from the last updateWorldTransforms().
[[nodiscard]] flecs::entity pick(flecs::entity root, glm::vec2 point);

/// Turns per-frame pointer samples into Hovered/Pressed tags and Click events. Keeps the
/// entities it touched between frames; deleted entities are handled.
class PointerInteraction {
 public:
  /// Call once per frame after updateWorldTransforms(), before drawing.
  void update(flecs::entity root, const PointerState& pointer);

  [[nodiscard]] flecs::entity hovered() const { return hovered_; }
  /// Whether the primary button went down in the last update(), and on what (an invalid
  /// entity when it went down over nothing interactive).
  [[nodiscard]] bool pressedThisFrame() const { return pressedThisFrame_; }
  [[nodiscard]] flecs::entity pressTarget() const { return pressTarget_; }

 private:
  flecs::entity hovered_;
  flecs::entity pressTarget_;
  bool pressedThisFrame_{false};
  flecs::entity pressed_;
  bool wasDown_{false};
};

}  // namespace engine
