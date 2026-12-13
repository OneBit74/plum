#include <cstdio>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <GLFW/glfw3.h>

#include "engine/platform/window_component.hpp"
#include "glfw_keys.hpp"
#include "glfw_native.hpp"

namespace engine {
namespace {

void onGlfwError(int code, const char* description) {
  std::fprintf(stderr, "GLFW error %d: %s\n", code, description);
}

class GlfwWindow final : public IWindow, public IClipboard {
 public:
  INJECT(GlfwWindow(WindowConfig* config)) {
    glfwSetErrorCallback(onGlfwError);
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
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
    // Input arrives through callbacks during glfwPollEvents(); keep it until the next poll.
    glfwSetWindowUserPointer(window_, this);
    glfwSetKeyCallback(window_, [](GLFWwindow* window, int key, int, int action, int mods) {
      auto* self = static_cast<GlfwWindow*>(glfwGetWindowUserPointer(window));
      const KeyAction keyAction = action == GLFW_PRESS    ? KeyAction::Press
                                  : action == GLFW_REPEAT ? KeyAction::Repeat
                                                          : KeyAction::Release;
      self->events_.emplace_back(
          KeyEvent{detail::keyFromGlfw(key), keyAction, detail::modifiersFromGlfw(mods)});
    });
    glfwSetScrollCallback(window_, [](GLFWwindow* window, double x, double y) {
      auto* self = static_cast<GlfwWindow*>(glfwGetWindowUserPointer(window));
      self->wheel_ += glm::vec2{static_cast<float>(x), static_cast<float>(y)};
    });
    glfwSetCharCallback(window_, [](GLFWwindow* window, unsigned int codepoint) {
      auto* self = static_cast<GlfwWindow*>(glfwGetWindowUserPointer(window));
      self->events_.emplace_back(TextEvent{static_cast<char32_t>(codepoint)});
    });
  }

  GlfwWindow(const GlfwWindow&) = delete;
  GlfwWindow& operator=(const GlfwWindow&) = delete;

  ~GlfwWindow() override {
    glfwDestroyWindow(window_);
    glfwTerminate();
  }

  void pollEvents() override {
    events_.clear();
    wheel_ = glm::vec2{0.0F};
    glfwPollEvents();
  }

  [[nodiscard]] std::span<const InputEvent> inputEvents() const override { return events_; }

  [[nodiscard]] std::string clipboardText() const override {
    const char* text = glfwGetClipboardString(window_);
    return text != nullptr ? text : "";
  }

  void setClipboardText(std::string_view text) override {
    const std::string terminated{text};
    glfwSetClipboardString(window_, terminated.c_str());
  }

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
#if defined(__EMSCRIPTEN__)
    state.inside = true;  // the JavaScript GLFW port does not track hovering
#else
    state.inside = glfwGetWindowAttrib(window_, GLFW_HOVERED) == GLFW_TRUE;
#endif
    state.wheel = wheel_;
    return state;
  }

  [[nodiscard]] NativeWindowHandle nativeHandle() const override {
    return detail::glfwNativeHandle(window_);
  }

 private:
  GLFWwindow* window_{nullptr};
  std::vector<InputEvent> events_;
  glm::vec2 wheel_{0.0F};
};

}  // namespace

fruit::Component<fruit::Required<WindowConfig>, IWindow, IClipboard> getWindowComponent() {
  // Both interfaces bind to the same GlfwWindow instance.
  return fruit::createComponent().bind<IWindow, GlfwWindow>().bind<IClipboard, GlfwWindow>();
}

}  // namespace engine
