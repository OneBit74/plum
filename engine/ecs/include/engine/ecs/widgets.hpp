#pragma once

#include <limits>
#include <optional>
#include <string>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "engine/render/renderer.hpp"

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
  std::optional<glm::vec4> trackColor{};  // unset: the theme's Field color
  std::optional<glm::vec4> knobColor{};   // unset: the theme's Accent color
};
/// Tag of a slider's knob (created by updateWidgets).
struct SliderKnob {};
/// Emitted on a Slider when the user changed its value.
struct ValueChanged {
  float value{};
};

/// A dropdown selection. The entity is the closed control: give it a LayoutItem; it gets a
/// row layout with the selected option (or `placeholder`) and an arrow, a background,
/// state colors and focus (unless it has them). Clicking it (or Enter/Space while
/// focused) opens a popup list below it: a window (StackingContext) in front of all others,
/// attached to the scene's top entity so no panel or scroll list clips it, scrolling when
/// there are more than `maxVisible` options. Choosing an option emits SelectionChanged and
/// closes it; so do Escape and clicking or tabbing anywhere else (the dropdown keeps
/// focus while open; presses on the popup do not take it, see KeepsFocus). Up/Down move
/// the highlight while open and change the selection directly while closed.
struct Dropdown {
  std::vector<std::string> options{};
  int selected{-1};  // index into options; -1: none (shows the placeholder)
  std::string placeholder{"Select"};
  float size{15.0F};  // text size, pixels per em
  int maxVisible{6};
  // Colors; unset ones come from the theme (Raised, Surface, Text, Accent).
  std::optional<glm::vec4> color{};  // the closed control
  std::optional<glm::vec4> popupColor{};
  std::optional<glm::vec4> textColor{};
  std::optional<glm::vec4> highlightColor{};

  // Maintained by the widget.
  bool open{false};
  int highlighted{-1};
  flecs::entity popup{};
  flecs::entity label{};
};
/// Emitted on a Dropdown when the user chose another option.
struct SelectionChanged {
  int index{-1};
};
/// On a dropdown's popup window (`owner` is the dropdown) and on its option rows.
struct DropdownPopup {
  flecs::entity owner;
};
struct DropdownOption {
  int index{};
};

void registerWidgetComponents(flecs::world& world);
/// `renderer` measures and lays out text (dropdown popups).
void updateWidgets(flecs::world& world, const IRenderer& renderer);

}  // namespace engine
