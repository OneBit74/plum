#include <cstdio>
#include <stdexcept>

#include <GLFW/glfw3.h>

#include "engine/platform/window_component.hpp"
#include "glfw_native.hpp"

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

  [[nodiscard]] PointerState pointer() const override {
    // Cursor positions are in window coordinates; on HiDPI screens the framebuffer has
    // more pixels than the window has units, so scale into framebuffer pixels.
    double x = 0.0;
    double y = 0.0;
    glfwGetCursorPos(window_, &x, &y);
    int windowWidth = 0;
    int windowHeight = 0;
    glfwGetWindowSize(window_, &windowWidth, &windowHeight);
    const FramebufferSize framebuffer = framebufferSize();
    const glm::vec2 scale{
        windowWidth > 0 ? static_cast<float>(framebuffer.width) / static_cast<float>(windowWidth) : 1.0F,
        windowHeight > 0 ? static_cast<float>(framebuffer.height) / static_cast<float>(windowHeight) : 1.0F};

    PointerState state;
    state.position = glm::vec2{static_cast<float>(x), static_cast<float>(y)} * scale;
    state.primaryDown = glfwGetMouseButton(window_, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
    state.inside = glfwGetWindowAttrib(window_, GLFW_HOVERED) == GLFW_TRUE;
    return state;
  }

  [[nodiscard]] NativeWindowHandle nativeHandle() const override {
    return detail::glfwNativeHandle(window_);
  }

 private:
  GLFWwindow* window_{nullptr};
};

}  // namespace

fruit::Component<fruit::Required<WindowConfig>, IWindow> getWindowComponent() {
  return fruit::createComponent().bind<IWindow, GlfwWindow>();
}

}  // namespace engine
