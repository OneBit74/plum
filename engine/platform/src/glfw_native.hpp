#pragma once

#include "engine/platform/window.hpp"

struct GLFWwindow;

namespace engine::detail {

/// Lives in its own translation unit: glfw3native.h pulls in Xlib.h, whose macros
/// (None, Bool, Status, ...) break Fruit's headers.
NativeWindowHandle glfwNativeHandle(GLFWwindow* window);

}  // namespace engine::detail
