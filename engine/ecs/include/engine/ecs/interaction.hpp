#pragma once

#include <limits>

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

/// Pressing this entity and moving the pointer drags `target` (this entity when unset):
/// the target's Transform2D::position follows the pointer, converted into the target
/// parent's space (so it tracks exactly under rotated or scaled parents). Adding it adds
/// Interactive. Movement below `threshold` logical pixels is still a click; past it the
/// drag starts and the release does not click. The point grabbed on the target stays under
/// the pointer, even when the parent or the target moves, rotates or scales mid-drag (axis
/// locks and limits aside).
/// The target must not be a laid-out child of a LayoutContainer (layout would overwrite its
/// position every frame); a layout root or a non-LayoutItem child is fine.
struct Draggable {
  flecs::entity target{};   // what moves; invalid = this entity
  bool horizontal{true};    // allowed axes
  bool vertical{true};
  glm::vec2 min{-std::numeric_limits<float>::infinity()};  // position limits (parent space)
  glm::vec2 max{std::numeric_limits<float>::infinity()};
  float threshold{3.0F};    // logical pixels the pointer moves before a drag starts
};
/// Tag maintained by PointerInteraction on the Draggable entity (the handle) while dragging.
struct Dragging {};

/// Events emitted on the Draggable entity (the handle). Positions are the target's
/// Transform2D::position; `pointer` is in logical window pixels.
struct DragStart {
  flecs::entity target;
  glm::vec2 position{0.0F};  // where the target was when the drag began
  glm::vec2 pointer{0.0F};
};
struct DragMove {
  flecs::entity target;
  glm::vec2 position{0.0F};  // the new position (already written)
  glm::vec2 pointer{0.0F};
};
struct DragEnd {
  flecs::entity target;
  glm::vec2 position{0.0F};  // final position
};

/// Registers the interaction tags, Draggable and the Click and drag events.
void registerInteractionComponents(flecs::world& world);

/// The topmost Interactive, visible entity below `root` whose hit area contains `point`
/// (framebuffer pixels), or an invalid entity. "Topmost" follows draw order: layer, then
/// z, then scene order. Uses WorldTransform2D from the last updateWorldTransforms().
[[nodiscard]] flecs::entity pick(flecs::entity root, glm::vec2 point);

/// Turns per-frame pointer samples into Hovered/Pressed tags and Click events. Keeps the
/// entities it touched between frames; deleted entities are handled.
class PointerInteraction {
 public:
  /// Call once per frame after updateWorldTransforms(), before drawing. Button changes are
  /// replayed in order at their own positions (PointerState::buttonEvents), so a click
  /// shorter than a frame still clicks, and presses and releases act where they happened.
  void update(flecs::entity root, const PointerState& pointer);

  [[nodiscard]] flecs::entity hovered() const { return hovered_; }
  /// Whether the primary button went down in the last update(), and on what (an invalid
  /// entity when it went down over nothing interactive).
  [[nodiscard]] bool pressedThisFrame() const { return pressedThisFrame_; }
  [[nodiscard]] flecs::entity pressTarget() const { return pressTarget_; }
  /// The Draggable entity being dragged (past its threshold), or an invalid entity.
  [[nodiscard]] flecs::entity dragging() const { return dragActive_ ? dragHandle_ : flecs::entity{}; }

 private:
  void press(flecs::entity root, glm::vec2 at);
  void release(flecs::entity root, glm::vec2 at);
  void updateDrag(glm::vec2 pointer);
  void endDrag();

  // Drag candidate from the press until release; active once past the threshold.
  flecs::entity dragHandle_;
  flecs::entity dragTarget_;
  bool dragActive_{false};
  glm::vec2 dragPressPointer_{0.0F};
  glm::vec2 dragStartPosition_{0.0F};
  // The grabbed point in the target's own (local) space: kept under the pointer, so
  // drags stay exact while the parent or the target itself moves, rotates or scales.
  glm::vec2 dragGrabLocal_{0.0F};

  flecs::entity hovered_;
  flecs::entity pressTarget_;
  bool pressedThisFrame_{false};
  flecs::entity pressed_;
  bool wasDown_{false};
};

}  // namespace engine
