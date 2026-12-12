#include "glfw_native.hpp"

#include <cstdint>

#if defined(_WIN32)
#define GLFW_EXPOSE_NATIVE_WIN32
#elif defined(__linux__)
#define GLFW_EXPOSE_NATIVE_X11
#endif
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

namespace engine::detail {

NativeWindowHandle glfwNativeHandle(GLFWwindow* window) {
  NativeWindowHandle handle;
#if defined(_WIN32)
  handle.window = glfwGetWin32Window(window);
#elif defined(__linux__)
  handle.window = reinterpret_cast<void*>(static_cast<std::uintptr_t>(glfwGetX11Window(window)));
  handle.display = glfwGetX11Display();
#else
#error "TODO: macOS needs Objective-C++ for NSWindow, Emscripten needs a canvas selector"
#endif
  return handle;
}

}  // namespace engine::detail
