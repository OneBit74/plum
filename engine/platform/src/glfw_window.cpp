#include <cstdint>
#include <cstdio>
#include <stdexcept>

#if defined(_WIN32)
#define GLFW_EXPOSE_NATIVE_WIN32
#elif defined(__linux__)
#define GLFW_EXPOSE_NATIVE_X11
#endif
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

#include "engine/platform/window_component.hpp"

namespace engine {
namespace {

void onGlfwError(int code, const char* description) {
  std::fprintf(stderr, "GLFW error %d: %s\n", code, description);
}

class GlfwWindow final : public IWindow {
 public:
  INJECT(GlfwWindow(WindowConfig* config)) {
    glfwSetErrorCallback(onGlfwError);
#if defined(__linux__)
    // bgfx attaches to X11 windows directly. Under Wayland this runs through XWayland.
    // TODO: native Wayland needs a wl_egl_window handed to bgfx.
    glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_X11);
#endif
    if (glfwInit() != GLFW_TRUE) {
      throw std::runtime_error("glfwInit failed");
    }
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);  // bgfx owns the graphics context
    window_ = glfwCreateWindow(config->width, config->height, config->title.c_str(), nullptr,
                               nullptr);
    if (window_ == nullptr) {
      glfwTerminate();
      throw std::runtime_error("glfwCreateWindow failed");
    }
  }

  GlfwWindow(const GlfwWindow&) = delete;
  GlfwWindow& operator=(const GlfwWindow&) = delete;

  ~GlfwWindow() override {
    glfwDestroyWindow(window_);
    glfwTerminate();
  }

  void pollEvents() override { glfwPollEvents(); }

  [[nodiscard]] bool shouldClose() const override { return glfwWindowShouldClose(window_) != 0; }

  [[nodiscard]] FramebufferSize framebufferSize() const override {
    FramebufferSize size;
    glfwGetFramebufferSize(window_, &size.width, &size.height);
    return size;
  }

  [[nodiscard]] NativeWindowHandle nativeHandle() const override {
    NativeWindowHandle handle;
#if defined(_WIN32)
    handle.window = glfwGetWin32Window(window_);
#elif defined(__linux__)
    handle.window = reinterpret_cast<void*>(static_cast<std::uintptr_t>(glfwGetX11Window(window_)));
    handle.display = glfwGetX11Display();
#else
#error "TODO: macOS needs Objective-C++ for NSWindow, Emscripten needs a canvas selector"
#endif
    return handle;
  }

 private:
  GLFWwindow* window_{nullptr};
};

}  // namespace

fruit::Component<fruit::Required<WindowConfig>, IWindow> getWindowComponent() {
  return fruit::createComponent().bind<IWindow, GlfwWindow>();
}

}  // namespace engine
