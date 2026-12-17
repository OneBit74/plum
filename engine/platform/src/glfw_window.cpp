#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <GLFW/glfw3.h>

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#include <emscripten/html5.h>
#endif

#include "engine/platform/window_component.hpp"
#include "glfw_keys.hpp"
#include "glfw_native.hpp"

namespace engine {
namespace {

#if defined(__EMSCRIPTEN__)
// Browsers do not let pages read the clipboard synchronously, so pasting comes from the
// page's "paste" event: its text is fed in as typed characters (see GlfwWindow). Copying
// writes through the asynchronous Clipboard API (needs a secure context; localhost is one).
extern "C" EMSCRIPTEN_KEEPALIVE void engine_paste_codepoint(void* window, unsigned int codepoint);

EM_JS(void, engine_install_paste_listener, (void* window), {
  document.addEventListener('paste', (event) => {
    const text = (event.clipboardData && event.clipboardData.getData('text/plain')) || '';
    // "\r\n" and "\r" become "\n" (written without backslashes: EM_JS bodies are C++ tokens).
    const lf = String.fromCharCode(10);
    const cr = String.fromCharCode(13);
    for (const ch of text.split(cr + lf).join(lf).split(cr).join(lf)) {
      _engine_paste_codepoint(window, ch.codePointAt(0));
    }
    event.preventDefault();
  });
});

EM_JS(bool, engine_page_hidden, (), { return document.hidden; });

EM_JS(void, engine_window_inner_size, (int* width, int* height), {
  HEAP32[width >> 2] = window.innerWidth;
  HEAP32[height >> 2] = window.innerHeight;
});

EM_JS(void, engine_write_clipboard, (const char* text), {
  if (navigator.clipboard && navigator.clipboard.writeText) {
    navigator.clipboard.writeText(UTF8ToString(text)).catch(() => {});
  }
});
#endif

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
    // Window sizes are logical: on HiDPI monitors (and in browsers with
    // devicePixelRatio > 1) the window and framebuffer grow by the content scale.
    glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);
    glfwWindowHint(GLFW_VISIBLE, config->visible ? GLFW_TRUE : GLFW_FALSE);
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
      self->pendingEvents_.emplace_back(
          KeyEvent{detail::keyFromGlfw(key), keyAction, detail::modifiersFromGlfw(mods)});
    });
    glfwSetScrollCallback(window_, [](GLFWwindow* window, double x, double y) {
      auto* self = static_cast<GlfwWindow*>(glfwGetWindowUserPointer(window));
      glm::vec2 wheel{static_cast<float>(x), static_cast<float>(y)};
      // Shift+wheel scrolls sideways (macOS and some browsers already deliver x then).
      const bool shift = glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
                         glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS;
      if (shift && wheel.x == 0.0F) {
        wheel = {wheel.y, 0.0F};
      }
      self->pendingWheel_ += wheel;
    });
    // The cursor position at the moment of the press: by the next poll a fast hand has
    // already moved on. Events arrive in order, so the cursor position is current here.
    glfwSetMouseButtonCallback(window_, [](GLFWwindow* window, int button, int action, int mods) {
      auto* self = static_cast<GlfwWindow*>(glfwGetWindowUserPointer(window));
      if (button == GLFW_MOUSE_BUTTON_LEFT) {
        glm::dvec2 cursor{0.0};
        glfwGetCursorPos(window, &cursor.x, &cursor.y);
        if (action == GLFW_PRESS) {
          self->pendingPress_ = glm::vec2{cursor};
        }
        self->pendingButtons_.push_back({action == GLFW_PRESS, glm::vec2{cursor}, detail::modifiersFromGlfw(mods)});
      } else if (button == GLFW_MOUSE_BUTTON_RIGHT && action == GLFW_PRESS) {
        glm::dvec2 cursor{0.0};
        glfwGetCursorPos(window, &cursor.x, &cursor.y);
        self->pendingSecondary_.emplace_back(cursor);
      }
    });
    // Anything else that may change what the UI shows (on-demand frames draw for it).
    glfwSetCursorPosCallback(window_, [](GLFWwindow* window, double, double) { activity(window); });
    glfwSetCursorEnterCallback(window_, [](GLFWwindow* window, int) { activity(window); });
    glfwSetFramebufferSizeCallback(window_, [](GLFWwindow* window, int, int) { lost(window); });
    glfwSetWindowIconifyCallback(window_, [](GLFWwindow* window, int) { lost(window); });
    glfwSetWindowFocusCallback(window_, [](GLFWwindow* window, int) { activity(window); });
#if !defined(__EMSCRIPTEN__)  // not in Emscripten's GLFW port (the canvas is redrawn each frame there)
    glfwSetWindowRefreshCallback(window_, [](GLFWwindow* window) { lost(window); });
    glfwSetWindowContentScaleCallback(window_, [](GLFWwindow* window, float, float) { activity(window); });
#endif
    glfwSetCharCallback(window_, [](GLFWwindow* window, unsigned int codepoint) {
      auto* self = static_cast<GlfwWindow*>(glfwGetWindowUserPointer(window));
      self->pendingEvents_.emplace_back(TextEvent{static_cast<char32_t>(codepoint)});
    });
#if defined(__EMSCRIPTEN__)
    engine_install_paste_listener(this);
#endif
  }

  // Text pasted in the browser arrives like typed text.
  void addTypedCodepoint(char32_t codepoint) { pendingEvents_.emplace_back(TextEvent{codepoint}); }

  GlfwWindow(const GlfwWindow&) = delete;
  GlfwWindow& operator=(const GlfwWindow&) = delete;

  ~GlfwWindow() override {
    glfwDestroyWindow(window_);
    glfwTerminate();
  }

  // Callbacks collect into the pending buffers; polling hands them over as this frame's
  // input. On the desktop the callbacks run inside glfwPollEvents(); in a browser they run
  // between frames and glfwPollEvents() does nothing, so clearing before polling (as this
  // once did) dropped all keyboard and wheel input there.
  void pollEvents() override {
#if defined(__EMSCRIPTEN__)
    followCanvasSize();
#endif
    glfwPollEvents();
    events_ = std::exchange(pendingEvents_, {});
    wheel_ = std::exchange(pendingWheel_, glm::vec2{0.0F});
    press_ = std::exchange(pendingPress_, std::nullopt);
    buttons_ = std::exchange(pendingButtons_, {});
    secondary_ = std::exchange(pendingSecondary_, {});
    hadInput_ = woken_.exchange(false) || std::exchange(pendingActivity_, false) || !events_.empty() || wheel_ != glm::vec2{0.0F} ||
                !buttons_.empty() || !secondary_.empty();
  }

  [[nodiscard]] bool hadInput() const override { return hadInput_; }
  bool takeContentLost() override { return std::exchange(contentLost_, false); }

  [[nodiscard]] std::span<const InputEvent> inputEvents() const override { return events_; }

  [[nodiscard]] bool isVisible() const override {
#if defined(__EMSCRIPTEN__)
    return !engine_page_hidden();  // another tab, a minimized browser window
#else
    const FramebufferSize size = framebufferSize();
    return glfwGetWindowAttrib(window_, GLFW_ICONIFIED) == GLFW_FALSE &&
           glfwGetWindowAttrib(window_, GLFW_VISIBLE) == GLFW_TRUE && size.width > 0 && size.height > 0;
#endif
  }

  [[nodiscard]] bool isFocused() const override {
#if defined(__EMSCRIPTEN__)
    return true;
#else
    return glfwGetWindowAttrib(window_, GLFW_FOCUSED) == GLFW_TRUE;
#endif
  }

  void wake() override {
    woken_.store(true);
#if !defined(__EMSCRIPTEN__)
    glfwPostEmptyEvent();  // allowed from any thread
#endif
  }

  void waitEvents(double timeoutSeconds) override {
#if !defined(__EMSCRIPTEN__)
    // Callbacks fill the pending buffers; the next pollEvents() hands them over.
    glfwWaitEventsTimeout(timeoutSeconds);
#else
    (void)timeoutSeconds;  // the browser drives frames (and stops them for hidden pages)
#endif
  }

  [[nodiscard]] std::string clipboardText() const override {
#if defined(__EMSCRIPTEN__)
    return {};  // pasted text arrives as typed text instead (see the paste listener)
#else
    const char* text = glfwGetClipboardString(window_);
    return text != nullptr ? text : "";
#endif
  }

  void setClipboardText(std::string_view text) override {
    const std::string terminated{text};
    glfwSetClipboardString(window_, terminated.c_str());
#if defined(__EMSCRIPTEN__)
    engine_write_clipboard(terminated.c_str());
#endif
  }

  [[nodiscard]] bool shouldClose() const override { return glfwWindowShouldClose(window_) != 0; }

  [[nodiscard]] FramebufferSize framebufferSize() const override {
    FramebufferSize size;
    glfwGetFramebufferSize(window_, &size.width, &size.height);
    return size;
  }

  [[nodiscard]] float contentScale() const override {
    if (const char* forced = std::getenv("ENGINE_CONTENT_SCALE")) {
      const float scale = std::strtof(forced, nullptr);
      if (scale > 0.0F) {
        return scale;
      }
    }
    float x = 1.0F;
    float y = 1.0F;
    glfwGetWindowContentScale(window_, &x, &y);
    return x > 0.0F ? x : 1.0F;
  }

  [[nodiscard]] PointerState pointer() const override {
    // Cursor positions are in window coordinates. Window coordinates per framebuffer pixel
    // differ by platform (macOS and browsers: logical; X11/Windows: physical), so go
    // through physical pixels: cursor * (framebuffer / window), then / content scale.
    double x = 0.0;
    double y = 0.0;
    glfwGetCursorPos(window_, &x, &y);
    int windowWidth = 0;
    int windowHeight = 0;
    glfwGetWindowSize(window_, &windowWidth, &windowHeight);
    const FramebufferSize framebuffer = framebufferSize();
    const glm::vec2 scale =
        glm::vec2{
            windowWidth > 0 ? static_cast<float>(framebuffer.width) / static_cast<float>(windowWidth) : 1.0F,
            windowHeight > 0 ? static_cast<float>(framebuffer.height) / static_cast<float>(windowHeight) : 1.0F} /
        contentScale();

    PointerState state;
    state.position = glm::vec2{static_cast<float>(x), static_cast<float>(y)} * scale;
    state.primaryDown = glfwGetMouseButton(window_, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
#if defined(__EMSCRIPTEN__)
    state.inside = true;  // the JavaScript GLFW port does not track hovering
#else
    state.inside = glfwGetWindowAttrib(window_, GLFW_HOVERED) == GLFW_TRUE;
#endif
    state.wheel = wheel_;
    const auto down = [this](int a, int b) {
      return glfwGetKey(window_, a) == GLFW_PRESS || glfwGetKey(window_, b) == GLFW_PRESS;
    };
    state.modifiers = {.shift = down(GLFW_KEY_LEFT_SHIFT, GLFW_KEY_RIGHT_SHIFT),
                       .control = down(GLFW_KEY_LEFT_CONTROL, GLFW_KEY_RIGHT_CONTROL),
                       .alt = down(GLFW_KEY_LEFT_ALT, GLFW_KEY_RIGHT_ALT),
                       .super = down(GLFW_KEY_LEFT_SUPER, GLFW_KEY_RIGHT_SUPER)};
    if (press_) {
      state.pressPosition = *press_ * scale;
    }
    for (const PointerButtonEvent& event : buttons_) {
      state.buttonEvents.push_back({event.down, event.position * scale, event.modifiers});
    }
    for (const glm::vec2 press : secondary_) {
      state.secondaryPresses.push_back(press * scale);
    }
    return state;
  }

  [[nodiscard]] NativeWindowHandle nativeHandle() const override {
    return detail::glfwNativeHandle(window_);
  }

 private:
  static void activity(GLFWwindow* window) {
    static_cast<GlfwWindow*>(glfwGetWindowUserPointer(window))->pendingActivity_ = true;
  }
  // Activity after which the window may no longer show what was presented.
  static void lost(GLFWwindow* window) {
    activity(window);
    static_cast<GlfwWindow*>(glfwGetWindowUserPointer(window))->contentLost_ = true;
  }

  GLFWwindow* window_{nullptr};
#if defined(__EMSCRIPTEN__)
  // The canvas fills the browser window. In HiDPI mode GLFW sets the canvas's CSS size
  // itself, so follow the window's inner size (CSS pixels = logical pixels) instead.
  void followCanvasSize() {
    int size[2] = {0, 0};
    engine_window_inner_size(&size[0], &size[1]);
    int current[2] = {0, 0};
    glfwGetWindowSize(window_, &current[0], &current[1]);
    if (size[0] > 0 && size[1] > 0 && (size[0] != current[0] || size[1] != current[1])) {
      glfwSetWindowSize(window_, size[0], size[1]);
    }
  }
#endif

  std::vector<InputEvent> pendingEvents_;  // filled by callbacks
  glm::vec2 pendingWheel_{0.0F};
  std::vector<InputEvent> events_;         // the last poll's
  glm::vec2 wheel_{0.0F};
  std::optional<glm::vec2> pendingPress_;  // window coordinates
  std::optional<glm::vec2> press_;
  std::vector<PointerButtonEvent> pendingButtons_;  // window coordinates
  std::vector<glm::vec2> pendingSecondary_;          // right-button presses, window coordinates
  bool pendingActivity_{false};  // motion, resize, focus, refresh since the last poll
  bool hadInput_{false};
  std::atomic<bool> woken_{false};  // wake() since the last poll (set from any thread)
  bool contentLost_{true};  // refresh, resize, restore since takeContentLost(); nothing shown yet
  std::vector<glm::vec2> secondary_;
  std::vector<PointerButtonEvent> buttons_;
};

}  // namespace

#if defined(__EMSCRIPTEN__)
extern "C" EMSCRIPTEN_KEEPALIVE void engine_paste_codepoint(void* window, unsigned int codepoint) {
  static_cast<GlfwWindow*>(window)->addTypedCodepoint(static_cast<char32_t>(codepoint));
}
#endif

fruit::Component<fruit::Required<WindowConfig>, IWindow, IClipboard> getWindowComponent() {
  // Both interfaces bind to the same GlfwWindow instance.
  return fruit::createComponent().bind<IWindow, GlfwWindow>().bind<IClipboard, GlfwWindow>();
}

}  // namespace engine
