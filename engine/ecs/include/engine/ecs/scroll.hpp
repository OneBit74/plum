#pragma once

#include <optional>

#include <flecs.h>
#include <glm/glm.hpp>

#include "engine/render/clip_rect.hpp"

#include "engine/platform/window.hpp"

namespace engine {

/// Makes a LayoutContainer scroll: its children are laid out at their full size and
/// shifted by `offset`, and everything inside is clipped to the container's rectangle.
/// Give the container a fixed or grow size along the scrolling axes (a fit size would
/// simply grow to the content). Scrolled by the mouse wheel over it and when focus moves
/// to something inside that is out of view (see ScrollInteraction).
struct ScrollContainer {
  bool vertical{true};
  bool horizontal{false};
  float wheelStep{48.0F};  // pixels per wheel step
  bool showScrollbars{true};
  glm::vec4 scrollbarColor{1.0F, 1.0F, 1.0F, 0.35F};

  // Maintained by updateLayout() / ScrollInteraction.
  glm::vec2 offset{0.0F};    // how far the content is scrolled (>= 0)
  glm::vec2 content{0.0F};   // size of the laid-out content, padding included
  glm::vec2 viewport{0.0F};  // size of the container

  [[nodiscard]] glm::vec2 maxOffset() const { return glm::max(content - viewport, glm::vec2{0.0F}); }
};

void registerScrollComponents(flecs::world& world);

/// Wheel scrolling and scroll-into-view. Call once per frame before updateLayout(), so the
/// new offsets show in the same frame (hit tests use the previous frame's transforms).
class ScrollInteraction {
 public:
  /// The wheel scrolls the innermost container under the pointer that can still move in
  /// that direction (scroll chaining). When `focused` changed since the last call, the
  /// containers around it scroll just enough to show it.
  void update(flecs::entity root, const PointerState& pointer, flecs::entity focused);

 private:
  flecs::entity lastFocused_;
};

/// The clip that applies to `entity`'s visuals: the intersection of the rectangles of all
/// scroll containers above it (the same clip submitDrawables uses), or nullopt if none.
/// For overlays drawn outside the scene pass, such as focus rings. Uses the last
/// updateWorldTransforms() and updateLayout().
[[nodiscard]] std::optional<ClipRect> visibleClip(flecs::entity entity);

/// The thumb of a container's scrollbar along `axis` (0 = x, 1 = y) in the container's
/// local space: (left, top, width, height). Zero size when the content fits.
[[nodiscard]] glm::vec4 scrollbarThumb(const ScrollContainer& scroll, int axis);

}  // namespace engine
