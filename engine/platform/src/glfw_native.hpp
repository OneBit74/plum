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

}  // namespace engine::detail
