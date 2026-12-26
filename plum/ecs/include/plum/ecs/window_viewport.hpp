// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>

#include <flecs.h>
#include <glm/glm.hpp>

// Which window an entity is shown in, and that window's size and place: the main one, or one
// of the NativeWindows (native_window.hpp).

namespace plum {

/// The size of the window an entity tree is shown in, in logical pixels: set by UiSystem
/// on each window's root every frame (the main window's root and every NativeWindow).
struct WindowViewport {
  glm::vec2 size{0.0F};
  /// Where the window is on screen: screen coordinates (IWindow::screenPosition()'s) of its
  /// top-left, and screen units per logical pixel. Unknown windows map 1:1 from (0, 0). Where
  /// windows have no place (IWindowSystem::placesWindows()) a made-up one, far from those of the
  /// other windows: a point of one window lies in no other.
  glm::vec2 screenOrigin{0.0F};
  glm::vec2 screenScale{1.0F};
  /// Which window is in front of which, as far as can be told: the higher number was opened or got
  /// the focus later. The main window keeps 0: the others belong to it and stay in front.
  std::uint32_t raised{0};
};

/// The root of the window `entity` is shown in (its top ancestor).
[[nodiscard]] flecs::entity windowRootOf(flecs::entity entity);
/// The size of that window (WindowViewport); (0, 0) when unknown.
[[nodiscard]] glm::vec2 viewportOf(flecs::entity entity);
/// A point in the UI space of `entity`'s window as screen coordinates, and a screen point in
/// the UI space of the window whose root is `windowRoot` (dragging between windows).
[[nodiscard]] glm::vec2 toScreen(flecs::entity entity, glm::vec2 point);
[[nodiscard]] glm::vec2 fromScreen(flecs::entity windowRoot, glm::vec2 screen);

}  // namespace plum
