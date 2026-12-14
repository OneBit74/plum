#include "glfw_native.hpp"

#include <cstdint>

#if defined(_WIN32)
#define GLFW_EXPOSE_NATIVE_WIN32
#elif defined(__APPLE__)
// Plain C++ is enough: outside Objective-C, glfw3native.h declares glfwGetCocoaWindow()
// as returning `id` (a pointer from <objc/objc.h>), and bgfx takes the NSWindow and
// attaches its own CAMetalLayer.
#define GLFW_EXPOSE_NATIVE_COCOA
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
#elif defined(__APPLE__)
  handle.window = static_cast<void*>(glfwGetCocoaWindow(window));
#else
#error "Unsupported platform: add its native window handle here"
#endif
  return handle;
}

}  // namespace engine::detail
