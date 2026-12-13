#pragma once

#include <limits>
#include <string>

#include <flecs.h>
#include <glm/glm.hpp>

namespace engine {

/// Sample widgets built from the engine's components (layout, Draggable, DropTarget,
/// InteractiveColors). Call updateWidgets() once per frame after updateLayout() and before
/// updateWorldTransforms(); it sets new widgets up (their parts, components and observers)
/// and places their parts.

/// On a LayoutContainer: its laid-out children can be reordered by drag and drop. Each
/// child gets Draggable{dropKind = kind} and DropTarget{accepts = kind}; dropping one on
/// another puts it before or after that one (by which half of it the pointer is over,
/// along the container's direction) and emits Reordered on the container. Children added
/// later are picked up too. A dragged child keeps its slot and draws above the others.
struct ReorderableChildren {
  std::string kind{"reorder"};
};
/// Emitted on a ReorderableChildren container after `moved` changed place.
struct Reordered {
  flecs::entity moved;
};

/// A grip that resizes `target` (invalid: its parent) by dragging. It sits at the target's
/// bottom-right corner (a child of the target, `size` pixels square; a BoxVisual is added
/// if it has none) and sets the target's LayoutItem to fixed sizes along the enabled axes,
/// never below the target's content minimum (LayoutRect::contentMin) or `min`, nor above
/// `max`. Adds Draggable.
struct ResizeHandle {
  flecs::entity target{};
  bool horizontal{true};
  bool vertical{false};
  glm::vec2 min{0.0F};
  glm::vec2 max{std::numeric_limits<float>::infinity()};
  float size{12.0F};
};

/// A horizontal slider. The entity is the track: give it a LayoutItem (e.g. grow x fixed
/// 6); it gets a BoxVisual in `trackColor` if it has none, and a knob child. Drag the knob
/// or click the track; `value` stays within [min, max] (snapped to `step` when > 0), and
/// each change emits ValueChanged on the slider.
struct Slider {
  float value{0.5F};
  float min{0.0F};
  float max{1.0F};
  float step{0.0F};
  float knobSize{14.0F};
  glm::vec4 trackColor{0.25F, 0.27F, 0.34F, 1.0F};
  glm::vec4 knobColor{0.36F, 0.42F, 0.95F, 1.0F};
};
/// Tag of a slider's knob (created by updateWidgets).
struct SliderKnob {};
/// Emitted on a Slider when the user changed its value.
struct ValueChanged {
  float value{};
};

void registerWidgetComponents(flecs::world& world);
void updateWidgets(flecs::world& world);

}  // namespace engine
