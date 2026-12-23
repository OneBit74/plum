// SPDX-License-Identifier: MIT-0
// In a file of its own: the system headers this needs define macros (X11's None, Bool...).
#include <cstdint>

#include <bgfx/bgfx.h>

#if defined(_WIN32)
#define GLFW_EXPOSE_NATIVE_WIN32
#elif defined(__APPLE__)
#define GLFW_EXPOSE_NATIVE_COCOA
#else
#define GLFW_EXPOSE_NATIVE_X11
#endif
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

namespace game {

void setNativeWindow(GLFWwindow* window, bgfx::SwapChain& swapChain) {
#if defined(_WIN32)
  swapChain.nwh = glfwGetWin32Window(window);
#elif defined(__APPLE__)
  swapChain.nwh = static_cast<void*>(glfwGetCocoaWindow(window));
#else
  swapChain.nwh = reinterpret_cast<void*>(static_cast<std::uintptr_t>(glfwGetX11Window(window)));
  swapChain.ndt = glfwGetX11Display();
#endif
}

}  // namespace game
