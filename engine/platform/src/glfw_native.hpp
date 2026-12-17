#pragma once

#include "engine/platform/window.hpp"

struct GLFWwindow;

namespace engine::detail {

/// Lives in its own translation unit: glfw3native.h pulls in Xlib.h, whose macros
/// (None, Bool, Status, ...) break Fruit's headers.
NativeWindowHandle glfwNativeHandle(GLFWwindow* window);

/// Makes `window` belong to `owner` (it stays above it, follows it to the background and
/// minimizes with it): a child window on macOS, WM_TRANSIENT_FOR on X11; nothing elsewhere.
void glfwSetOwner(GLFWwindow* window, const NativeWindowHandle& owner);

/// Whether nothing of the window is on screen as far as the window system knows (macOS
/// occlusion state: hidden, fully covered, on another Space, or just opened and not
/// composited yet). bgfx's Metal backend draws such frames into a texture that is never
/// presented. False where the platform does not tell.
bool glfwOccluded(GLFWwindow* window);

}  // namespace engine::detail
