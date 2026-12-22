// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <optional>
#include <string>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/ecs/layout.hpp"

namespace plum {

/// An OS window of its own (a dialog, a tool panel) showing this entity's subtree. The
/// entity is the root of that window's scene: it has no parent, its children are laid out,
/// drawn, hit and focused there exactly as under the main window's root. Deleting the
/// entity closes the window. UiSystem makes the window once it has a window system
/// (UiSystem::setWindowSystem); see makeNativeWindow(). Where no OS windows can be made (a
/// browser page, no window system) it becomes a window inside the main one instead
/// (InCanvasWindow), so the same code runs everywhere.
///
/// The fields are read when the window is made; later changes of `title` and `size` are
/// applied to the window, a size the user dragged is written back.
struct NativeWindow {
  std::string title{"Window"};
  glm::vec2 size{360.0F, 240.0F};       // content size, logical pixels
  /// Top-left in screen coordinates; unset: next to the main window. Follows the window
  /// when the user moves it; set it to move the window.
  std::optional<glm::vec2> position{};
  bool resizable{true};
  bool decorated{true};  // the window system's title bar and border
  bool floating{false};  // stays above all other windows
  bool ownedByMain{true};  // belongs to the main window: stays above it, minimizes with it (macOS)
  /// Maximized / in full screen (see IWindow::setMaximized, setFullscreen). Follow the
  /// window when the user changes them; set them to change the window. `position` and
  /// `size` follow what the window shows meanwhile. Not for in-canvas windows (a browser).
  bool maximized{false};
  bool fullscreen{false};
};

/// The size of the window an entity tree is shown in, in logical pixels: set by UiSystem
/// on each window's root every frame (the main window's root and every NativeWindow).
struct WindowViewport {
  glm::vec2 size{0.0F};
  /// Where the window is on screen: screen coordinates (IWindow::screenPosition()'s) of its
  /// top-left, and screen units per logical pixel. Unknown windows map 1:1 from (0, 0).
  glm::vec2 screenOrigin{0.0F};
  glm::vec2 screenScale{1.0F};
};

/// On a NativeWindow shown inside the main window instead (a browser page, or no window
/// system): it became a window there (makeWindow's look, a title row with a close button,
/// dragged by its background). `title`: the title row's label; `close`: its close button;
/// `position`: the NativeWindow::position last applied or written back (screen coordinates).
struct InCanvasWindow {
  flecs::entity title{};
  flecs::entity close{};
  std::optional<glm::vec2> position{};
};

struct NativeWindowStyle {
  glm::vec4 padding{12.0F, 12.0F, 12.0F, 12.0F};  // left, top, right, bottom
  float gap{8.0F};
  LayoutAlign align{LayoutAlign::Stretch};
};

/// A native window: a root entity with NativeWindow, the theme's Window color filling the
/// window, and a column layout of its children. Returns it; add children like to any
/// window. Observe CloseRequested (reason WindowButton) on it to close it (destruct()) when
/// the user asks: nothing closes by itself.
flecs::entity makeNativeWindow(flecs::world world, const NativeWindow& window, const NativeWindowStyle& style = {});

/// The root of the window `entity` is shown in (its top ancestor).
[[nodiscard]] flecs::entity windowRootOf(flecs::entity entity);
/// The size of that window (WindowViewport); (0, 0) when unknown.
[[nodiscard]] glm::vec2 viewportOf(flecs::entity entity);
/// A point in the UI space of `entity`'s window as screen coordinates, and a screen point in
/// the UI space of the window whose root is `windowRoot` (dragging between windows).
[[nodiscard]] glm::vec2 toScreen(flecs::entity entity, glm::vec2 point);
[[nodiscard]] glm::vec2 fromScreen(flecs::entity windowRoot, glm::vec2 screen);

void registerNativeWindowComponents(flecs::world& world);

}  // namespace plum
