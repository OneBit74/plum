#include "glfw_native.hpp"

#include <cstdint>

#if defined(_WIN32)
#define GLFW_EXPOSE_NATIVE_WIN32
#elif defined(__linux__) && !defined(__EMSCRIPTEN__)
#define GLFW_EXPOSE_NATIVE_X11
#endif
#include <GLFW/glfw3.h>
#if !defined(__EMSCRIPTEN__)
#include <GLFW/glfw3native.h>
#endif

namespace engine::detail {

NativeWindowHandle glfwNativeHandle(GLFWwindow* window) {
  NativeWindowHandle handle;
#if defined(__EMSCRIPTEN__)
  // bgfx's WebGL backend takes the canvas as a CSS selector (the default Emscripten page
  // has one canvas with id "canvas").
  (void)window;
  handle.window = const_cast<char*>("#canvas");
#elif defined(_WIN32)
  handle.window = glfwGetWin32Window(window);
#elif defined(__linux__)
  handle.window = reinterpret_cast<void*>(static_cast<std::uintptr_t>(glfwGetX11Window(window)));
  handle.display = glfwGetX11Display();
#else
#error "TODO: macOS needs Objective-C++ for NSWindow"
#endif
  return handle;
}

}  // namespace engine::detail
