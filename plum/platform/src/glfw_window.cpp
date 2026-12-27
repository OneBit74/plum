// SPDX-License-Identifier: MPL-2.0
#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <optional>
#include <span>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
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

#include "plum/core/file.hpp"
#include "plum/core/message.hpp"
#include "plum/platform/key_layout.hpp"
#include "plum/platform/window_component.hpp"
#include "gamepads.hpp"
#include "glfw_keys.hpp"
#include "glfw_native.hpp"
#include "file_dialogs.hpp"
#include "system_menu.hpp"
#include "open_url.hpp"
#include "page_address.hpp"
#include "text_input.hpp"
#include "window_system_choice.hpp"
#if defined(__EMSCRIPTEN__)
#include "web_files.hpp"
#endif

namespace plum {
namespace {

#if defined(__EMSCRIPTEN__)
// Browsers do not let pages read the clipboard synchronously, so pasting comes from the
// page's "paste" event: its text is fed in as typed characters (see GlfwWindow). Copying
// writes through the asynchronous Clipboard API (needs a secure context; localhost is one).
extern "C" EMSCRIPTEN_KEEPALIVE void plum_paste_codepoint(void* window, unsigned int codepoint);

EM_JS(void, plum_install_paste_listener, (void* window), {
  document.addEventListener('paste', (event) => {
    const text = (event.clipboardData && event.clipboardData.getData('text/plain')) || String();
    // "\r\n" and "\r" become "\n" (written without backslashes: EM_JS bodies are C++ tokens).
    const lf = String.fromCharCode(10);
    const cr = String.fromCharCode(13);
    for (const ch of text.split(cr + lf).join(lf).split(cr).join(lf)) {
      _plum_paste_codepoint(window, ch.codePointAt(0));
    }
    event.preventDefault();
  });
});

// What the key event being handled says about the layout, which GLFW does not pass on: noted
// by a listener that runs before GLFW's (installed before glfwInit()).
EM_JS(void, plum_watch_keys, (), {
  if (Module['plumKey']) return;
  const signs = {Comma : 44, Period : 46, Slash : 47, Semicolon : 59, Quote : 39, Minus : 45, Equal : 61, BracketLeft : 91, BracketRight : 93, Backslash : 92, Backquote : 96};  // GLFW_KEY_*
  const seen = Module['plumKey'] = {place : 0, typed : 0, plain : false};
  const note = (event) => {
    const code = event.code || String();
    const letter = code.startsWith('Key') || code.startsWith('Digit');
    seen.place = letter ? code.charCodeAt(code.length - 1) : (signs[code] || 0);
    const key = event.key || String();
    const first = key.codePointAt(0) || 0;
    seen.typed = key.length == (first > 0xFFFF ? 2 : 1) ? first : 0;
    seen.plain = !event.shiftKey && !event.altKey;
  };
  window.addEventListener('keydown', note, true);
  window.addEventListener('keyup', note, true);
});
EM_JS(int, plum_key_place, (), { return Module['plumKey'].place; });
EM_JS(int, plum_key_typed, (), { return Module['plumKey'].typed; });
EM_JS(bool, plum_key_plain, (), { return Module['plumKey'].plain; });

// What the pointer event being handled says beyond what GLFW passes on, noted likewise: whether
// it is a finger's, and how far the wheel turned, in steps (GLFW rounds every turn up to a whole
// step, and gives sideways ones in pixels). A mouse's notch is one step: 120 in wheelDelta and
// at most some 120 pixels (more where the user set the system so). Touchpads (always 3 in
// wheelDelta for a pixel) and wheels that turn smoothly scroll by the pixels they give
// (ScrollContainer::wheelStep is 48).
// clang-format off: it takes the script for C++ and breaks it (=> becomes = >)
EM_JS(void, plum_watch_pointer, (), {
  if (Module['plumPointer']) return;
  const seen = Module['plumPointer'] = {touch : false, cancelled : false, x : 0, y : 0, first : null, second : null, moved : false};
  const watch = (names, note) => names.forEach((name) => window.addEventListener(name, note, {capture : true, passive : true}));
  watch(['touchstart', 'touchmove', 'touchend', 'touchcancel'], (event) => {
    seen.touch = true;
    seen.cancelled = event.type == 'touchcancel';
    // GLFW passes one finger on: the first on the canvas, until it leaves. The next one is ours.
    const canvas = Module['canvas'];
    if (event.target !== canvas) return;
    const down = Array.from(event.targetTouches);
    if (!down.some((touch) => touch.identifier === seen.first)) {
      seen.first = event.type == 'touchstart' ? down[0].identifier : null;
    }
    const other = seen.first === null ? null : down.find((touch) => touch.identifier !== seen.first);
    if (other) {
      const box = canvas.getBoundingClientRect();
      seen.second = [other.clientX - box.left, other.clientY - box.top];
      seen.moved = true;
    } else if (seen.second) {
      seen.second = null;
      seen.moved = true;
    }
  });
  watch(['mousedown', 'mousemove', 'mouseup'], () => {
    seen.touch = seen.cancelled = false;
    seen.second = null;
  });
  watch(['wheel'], (event) => {
    const steps = (delta, turned) => {
      if (event.deltaMode == 1) return delta / 3;  // lines
      if (event.deltaMode == 2) return delta * 10;  // pages
      const notches = Math.abs(turned || 0) / 120;
      const notch = notches > 0 && notches % 1 == 0 && Math.abs(delta) != notches * 40 && Math.abs(delta) <= notches * 150;
      return notch ? -turned / 120 : delta / 48;
    };
    seen.x = steps(event.deltaX, event.wheelDeltaX);
    seen.y = steps(event.deltaY, event.wheelDeltaY);
  });
  Module['canvas'].style.touchAction = 'none';  // the browser neither scrolls nor zooms the page by a finger
});
// clang-format on
EM_JS(bool, plum_pointer_touch, (), { return Module['plumPointer'].touch; });
EM_JS(bool, plum_pointer_cancelled, (), { return Module['plumPointer'].cancelled; });
EM_JS(bool, plum_second_finger, (float* x, float* y), {
  const at = Module['plumPointer'].second;
  if (!at) return false;
  HEAPF32[x >> 2] = at[0];
  HEAPF32[y >> 2] = at[1];
  return true;
});
EM_JS(bool, plum_second_finger_moved, (), {
  const seen = Module['plumPointer'];
  const moved = seen.moved;
  seen.moved = false;
  return moved;
});
EM_JS(double, plum_wheel_x, (), { return Module['plumPointer'].x; });
EM_JS(double, plum_wheel_y, (), { return Module['plumPointer'].y; });

EM_JS(bool, plum_page_hidden, (), { return document.hidden; });
EM_JS(bool, plum_page_focused, (), { return document.hasFocus(); });

EM_JS(void, plum_window_inner_size, (int* width, int* height), {
  HEAP32[width >> 2] = window.innerWidth;
  // Some browsers make the page smaller for the on-screen keyboard (text_input_web.cpp).
  HEAP32[height >> 2] = Module['plumTextInput'].heldHeight(window.innerWidth, window.innerHeight);
});

EM_JS(void, plum_set_cursor, (const char* cursor), {
  Module['canvas'].style.cursor = UTF8ToString(cursor);
});

EM_JS(void, plum_write_clipboard, (const char* text), {
  if (navigator.clipboard && navigator.clipboard.writeText) {
    navigator.clipboard.writeText(UTF8ToString(text)).catch(() => {});
  }
});
#endif

void onGlfwError(int code, const char* description) {
  detail::say(MessageLevel::Warning, "glfw", "error %d: %s", code, description);
}

class GlfwWindow;

#if !defined(__EMSCRIPTEN__)
constexpr std::size_t kPointerShapes = static_cast<std::size_t>(PointerShape::ResizeDownLeft) + 1;

int glfwCursorShape(PointerShape shape) {
  switch (shape) {
    case PointerShape::Arrow:
      return GLFW_ARROW_CURSOR;
    case PointerShape::Hand:
      return GLFW_POINTING_HAND_CURSOR;
    case PointerShape::Text:
      return GLFW_IBEAM_CURSOR;
    case PointerShape::Crosshair:
      return GLFW_CROSSHAIR_CURSOR;
    case PointerShape::Move:
      return GLFW_RESIZE_ALL_CURSOR;
    case PointerShape::NotAllowed:
      return GLFW_NOT_ALLOWED_CURSOR;
    case PointerShape::ResizeHorizontal:
      return GLFW_RESIZE_EW_CURSOR;
    case PointerShape::ResizeDownRight:
      return GLFW_RESIZE_NWSE_CURSOR;
    case PointerShape::ResizeVertical:
      return GLFW_RESIZE_NS_CURSOR;
    case PointerShape::ResizeDownLeft:
      return GLFW_RESIZE_NESW_CURSOR;
  }
  return GLFW_ARROW_CURSOR;
}
#else
const char* cssCursor(PointerShape shape) {
  switch (shape) {
    case PointerShape::Arrow:
      return "default";
    case PointerShape::Hand:
      return "pointer";
    case PointerShape::Text:
      return "text";
    case PointerShape::Crosshair:
      return "crosshair";
    case PointerShape::Move:
      return "move";
    case PointerShape::NotAllowed:
      return "not-allowed";
    case PointerShape::ResizeHorizontal:
      return "ew-resize";
    case PointerShape::ResizeDownRight:
      return "nwse-resize";
    case PointerShape::ResizeVertical:
      return "ns-resize";
    case PointerShape::ResizeDownLeft:
      return "nesw-resize";
  }
  return "default";
}
#endif

// GLFW itself: initialized once for all windows, polled once per frame for all of them.
class GlfwWindowSystem final : public IWindowSystem {
 public:
  INJECT(GlfwWindowSystem()) {
    glfwSetErrorCallback(onGlfwError);
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
    // On a Wayland desktop X11 runs through XWayland.
    const detail::WindowSystemChoice choice = detail::windowSystemChoice(std::getenv("PLUM_WINDOW_SYSTEM"));
    glfwInitHint(GLFW_PLATFORM, choice == detail::WindowSystemChoice::Wayland ? GLFW_PLATFORM_WAYLAND : GLFW_PLATFORM_X11);
#endif
    detail::prepareTextInput();
#if defined(__EMSCRIPTEN__)
    plum_watch_keys();
    plum_watch_pointer();
#endif
    if (glfwInit() != GLFW_TRUE) {
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
      throw std::runtime_error(detail::windowSystemFailure(choice, glfwPlatformSupported(GLFW_PLATFORM_WAYLAND) == GLFW_TRUE,
                                                           std::getenv("WAYLAND_DISPLAY")));
#else
      throw std::runtime_error("glfwInit failed");
#endif
    }
#if !defined(__EMSCRIPTEN__)
    listening_ = this;
    glfwSetMonitorCallback([](GLFWmonitor*, int) {
      if (listening_ != nullptr) {
        listening_->monitorsChanged();
      }
    });
#endif
  }
  GlfwWindowSystem(const GlfwWindowSystem&) = delete;
  GlfwWindowSystem& operator=(const GlfwWindowSystem&) = delete;
  ~GlfwWindowSystem() override {
    listening_ = nullptr;
    detail::glfwRemoveTrackingTimer(trackingTimer_);
    glfwTerminate();
  }

  [[nodiscard]] bool supportsWindows() const override {
#if defined(__EMSCRIPTEN__)
    return false;  // one canvas
#else
    return true;
#endif
  }
  [[nodiscard]] bool placesWindows() const override { return supportsWindows() && !detail::glfwOnWayland(); }
  [[nodiscard]] std::unique_ptr<IWindow> createWindow(const WindowConfig& config) override;
  void pollEvents() override;
  void waitEvents(double timeoutSeconds) override {
#if !defined(__EMSCRIPTEN__)
    // Callbacks fill the windows' pending buffers; the next pollEvents() hands them over.
    // Gamepads bring no events: while there is one, short naps with a look at it between.
    const double until = glfwGetTime() + timeoutSeconds;
    for (;;) {
      const double left = std::max(until - glfwGetTime(), 0.0);
      const bool watching = !seenGamepads_.empty() && anyFocused();
      const double nap = watching ? std::min(left, kGamepadSeconds) : left;
      const double before = glfwGetTime();
      glfwWaitEventsTimeout(nap);
      const double slept = glfwGetTime() - before;
      if (nap >= left || slept < nap * 0.9 || gamepadsMoved()) {
        return;  // time is up, an event came, or a gamepad did something
      }
    }
#else
    (void)timeoutSeconds;  // the browser drives frames (and stops them for hidden pages)
#endif
  }
  [[nodiscard]] bool hadInput() const override;
  [[nodiscard]] bool anyVisible() const override;
  [[nodiscard]] bool anyFocused() const override;
  [[nodiscard]] bool readyForFrame() const override;
  [[nodiscard]] glm::vec2 cursorScreenPosition() const override;
  [[nodiscard]] std::vector<Monitor> monitors() const override;
  void setModalLoopFrame(std::function<void()> frame) override {
    detail::glfwRemoveTrackingTimer(trackingTimer_);
    trackingTimer_ = nullptr;
    if (frame) {
      trackingTimer_ = detail::glfwAddTrackingTimer(1.0 / 60.0, [this, frame = std::move(frame)] {
        handOverAll();
        frame();
      });
    }
  }

  [[nodiscard]] std::uint64_t monitorChanges() const override { return monitorChanges_; }

  void presenting() { pendingAtPresent_ = pendingFrames(); }

  void add(GlfwWindow* window) { windows_.push_back(window); }
  void remove(GlfwWindow* window);
  void setMain(GlfwWindow* window) { main_ = window; }
  void wakeMain() const;  // a frame soon, for what arrived without being a window's input
  void setFileDialogs(detail::FileDialogs* dialogs) { dialogs_ = dialogs; }  // null: they go
#if !defined(__EMSCRIPTEN__)
  // Made at the first use, for all windows; null (the arrow) where the system has no such
  // shape. glfwTerminate() destroys them.
  [[nodiscard]] GLFWcursor* cursor(PointerShape shape) {
    std::optional<GLFWcursor*>& made = cursors_.at(static_cast<std::size_t>(shape));
    if (!made) {
      glfwSetErrorCallback(nullptr);  // a missing shape is nothing to report
      made = glfwCreateStandardCursor(glfwCursorShape(shape));
      glfwSetErrorCallback(onGlfwError);
    }
    return *made;
  }
#endif
  std::string applicationId;  // of the windows made from now on, see WindowConfig

 private:
  [[maybe_unused]] static constexpr double kGamepadSeconds = 1.0 / 60.0;  // between two looks at a gamepad (desktop)

  void handOverAll();
  void monitorsChanged();
  [[nodiscard]] bool gamepadsMoved() const;  // since the last handOverAll()
  [[nodiscard]] std::ptrdiff_t pendingFrames() const;  // windows whose picture the screen has not taken yet

  // GLFW's monitor callback has no user pointer. One system at a time, as GLFW itself.
  static inline GlfwWindowSystem* listening_{nullptr};

  std::vector<GlfwWindow*> windows_;  // live windows, the main window first
  GlfwWindow* main_{nullptr};
#if !defined(__EMSCRIPTEN__)
  std::array<std::optional<GLFWcursor*>, kPointerShapes> cursors_{};
#endif
  detail::FileDialogs* dialogs_{nullptr};
  void* trackingTimer_{nullptr};      // see setModalLoopFrame()
  std::uint64_t monitorChanges_{0};
  std::ptrdiff_t pendingAtPresent_{0};  // pendingFrames() at the last present
  std::vector<Gamepad> seenGamepads_;  // at the last handOverAll(), dead zones applied
};

class GlfwWindow final : public IWindow, public IClipboard {
 public:
  // The main window (Fruit).
  INJECT(GlfwWindow(WindowConfig* config, GlfwWindowSystem* system)) : GlfwWindow(*config, *system) {
    system->setMain(this);
  }

  GlfwWindow(const WindowConfig& config, GlfwWindowSystem& system)
      : system_(&system), owner_(config.owner), keepOnScreen_(config.keepOnScreen) {
    glfwDefaultWindowHints();  // hints stay set between windows
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);  // bgfx owns the graphics context
    // Window sizes are logical: on HiDPI monitors (and in browsers with
    // devicePixelRatio > 1) the window and framebuffer grow by the content scale.
    glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);
    // Shown after placing, so it does not appear first where the system put it.
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_RESIZABLE, config.resizable ? GLFW_TRUE : GLFW_FALSE);
    glfwWindowHint(GLFW_DECORATED, config.decorated ? GLFW_TRUE : GLFW_FALSE);
    glfwWindowHint(GLFW_FLOATING, config.floating ? GLFW_TRUE : GLFW_FALSE);
    glfwWindowHint(GLFW_MAXIMIZED, config.maximized ? GLFW_TRUE : GLFW_FALSE);
#if !defined(__EMSCRIPTEN__)
    if (!config.applicationId.empty()) {
      system.applicationId = config.applicationId;
    }
    glfwWindowHintString(GLFW_X11_CLASS_NAME, system.applicationId.c_str());  // empty: the title
    glfwWindowHintString(GLFW_X11_INSTANCE_NAME, system.applicationId.c_str());
    glfwWindowHintString(GLFW_WAYLAND_APP_ID, system.applicationId.c_str());
#endif
    window_ = glfwCreateWindow(config.width, config.height, config.title.c_str(), nullptr, nullptr);
    if (window_ == nullptr) {
      throw std::runtime_error("glfwCreateWindow failed");
    }
    // Before it is placed: that may take it to a monitor with another scale.
    detail::connectWindow(window_, [this] { pendingActivity_ = true; });
    if (config.position) {
      place(*config.position, keepOnScreen_ ? system.monitors() : std::vector<Monitor>{});
    }
    if (config.owner != nullptr) {
      detail::glfwSetOwner(window_, config.owner->nativeHandle());
    }
    if (config.visible) {
      detail::glfwShow(window_);
    }
    system_->add(this);
    if (config.fullscreen) {
      setFullscreen(true);  // macOS: needs the window shown
    }
    // Input arrives through callbacks during glfwPollEvents(); keep it until the next poll.
    glfwSetWindowUserPointer(window_, this);
    glfwSetKeyCallback(window_, [](GLFWwindow* window, int key, int scancode, int action, int mods) {
      auto* self = static_cast<GlfwWindow*>(glfwGetWindowUserPointer(window));
      const KeyAction keyAction = action == GLFW_PRESS    ? KeyAction::Press
                                  : action == GLFW_REPEAT ? KeyAction::Repeat
                                                          : KeyAction::Release;
      Key place = detail::keyFromGlfw(key);
#if defined(__EMSCRIPTEN__)
      (void)scancode;
      // GLFW's port goes by the old keyCode, which is neither the place nor always the character.
      const Key legacy = place;
      if (const Key at = detail::keyFromGlfw(plum_key_place()); at != Key::Unknown) {
        place = at;
      }
      const Key typed = detail::keyFromBrowser(place, legacy, static_cast<char32_t>(plum_key_typed()), plum_key_plain());
#else
      const Key typed = detail::keyTyped(place, key, scancode);
#endif
      self->pendingEvents_.emplace_back(KeyEvent{typed, keyAction, detail::modifiersFromGlfw(mods), place});
    });
    glfwSetScrollCallback(window_, [](GLFWwindow* window, double x, double y) {
      auto* self = static_cast<GlfwWindow*>(glfwGetWindowUserPointer(window));
#if defined(__EMSCRIPTEN__)
      x = -plum_wheel_x();  // a browser counts to the right and down
      y = -plum_wheel_y();
#endif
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
#if defined(__EMSCRIPTEN__)
        self->pendingButtons_.back().cancelled = action == GLFW_RELEASE && plum_pointer_cancelled();
#endif
      } else if (button == GLFW_MOUSE_BUTTON_RIGHT && action == GLFW_PRESS) {
        glm::dvec2 cursor{0.0};
        glfwGetCursorPos(window, &cursor.x, &cursor.y);
        self->pendingSecondary_.emplace_back(cursor);
      } else if (button == GLFW_MOUSE_BUTTON_MIDDLE) {
        glm::dvec2 cursor{0.0};
        glfwGetCursorPos(window, &cursor.x, &cursor.y);
        self->pendingMiddle_.push_back({action == GLFW_PRESS, glm::vec2{cursor}, detail::modifiersFromGlfw(mods)});
      } else {
        activity(window);
      }
    });
    // Anything else that may change what the UI shows (on-demand frames draw for it).
    glfwSetCursorPosCallback(window_, [](GLFWwindow* window, double x, double y) {
      activity(window);
      static_cast<GlfwWindow*>(glfwGetWindowUserPointer(window))->cursor_ = {static_cast<float>(x), static_cast<float>(y)};
    });
    glfwSetCursorEnterCallback(window_, [](GLFWwindow* window, int) { activity(window); });
    glfwSetFramebufferSizeCallback(window_, [](GLFWwindow* window, int, int) { lost(window); });
    glfwSetWindowIconifyCallback(window_, [](GLFWwindow* window, int) { lost(window); });
    glfwSetWindowFocusCallback(window_, [](GLFWwindow* window, int) { activity(window); });
#if !defined(__EMSCRIPTEN__)  // not in Emscripten's GLFW port (the canvas is redrawn each frame there)
    glfwSetWindowRefreshCallback(window_, [](GLFWwindow* window) { lost(window); });
    // Moved: the frame that follows saves the place and sees whether the window is in reach.
    glfwSetWindowPosCallback(window_, [](GLFWwindow* window, int, int) { activity(window); });
    glfwSetWindowContentScaleCallback(window_, [](GLFWwindow* window, float, float) {
      activity(window);
      static_cast<GlfwWindow*>(glfwGetWindowUserPointer(window))->applyMinimumSize();
    });
#endif
#if defined(__EMSCRIPTEN__)
    detail::listenForDroppedFiles(this, [this](FileDrop drop) { pendingDrops_.push_back(std::move(drop)); });
#else
    glfwSetDropCallback(window_, [](GLFWwindow* window, int count, const char** paths) {
      auto* self = static_cast<GlfwWindow*>(glfwGetWindowUserPointer(window));
      // GLFW moves the cursor to the place of the drop first; the real one may be elsewhere by now.
      FileDrop drop{.paths = {}, .position = self->cursor_};
      for (int i = 0; i < count; ++i) {
        drop.paths.push_back(pathFromText(paths[i]));
      }
      if (!drop.paths.empty()) {
        self->pendingDrops_.push_back(std::move(drop));
      }
      glfwPostEmptyEvent();  // macOS delivers it without an event that ends glfwWaitEvents
    });
#endif
    glfwSetCharCallback(window_, [](GLFWwindow* window, unsigned int codepoint) {
      auto* self = static_cast<GlfwWindow*>(glfwGetWindowUserPointer(window));
      self->pendingEvents_.emplace_back(TextEvent{static_cast<char32_t>(codepoint)});
    });
    detail::connectTextInput(window_, &pendingEvents_);
#if defined(__EMSCRIPTEN__)
    plum_install_paste_listener(this);
#endif
  }

  // Text pasted in the browser arrives like typed text.
  void addTypedCodepoint(char32_t codepoint) { pendingEvents_.emplace_back(TextEvent{codepoint}); }

  GlfwWindow(const GlfwWindow&) = delete;
  GlfwWindow& operator=(const GlfwWindow&) = delete;

  ~GlfwWindow() override {
    system_->remove(this);
#if defined(__EMSCRIPTEN__)
    detail::stopListeningForDroppedFiles(this);
#endif
    detail::disconnectTextInput(window_);
    detail::disconnectWindow(window_);
    glfwDestroyWindow(window_);
  }

  // Polls every window (GLFW delivers all windows' events in one call).
  void pollEvents() override { system_->pollEvents(); }

  // Callbacks collect into the pending buffers; polling hands them over as this frame's
  // input. On the desktop the callbacks run inside glfwPollEvents(); in a browser they run
  // between frames and glfwPollEvents() does nothing, so clearing before polling (as this
  // once did) dropped all keyboard and wheel input there.
  void handOver(std::span<const Gamepad> gamepads) {
#if !defined(__EMSCRIPTEN__)
    // Frames drawn while the window was not on screen (just opened, covered, on another
    // Space or workspace) never reached it: once it shows again its content counts as lost, so the
    // renderer presents it whole.
    const bool occluded = detail::glfwOccluded(window_);
    if (occluded_ && !occluded) {
      contentLost_ = true;
      pendingActivity_ = true;
    }
    occluded_ = occluded;
    if (std::exchange(closeAsked_, false)) {
      glfwSetWindowShouldClose(window_, GLFW_TRUE);
    }
#endif
    events_ = std::exchange(pendingEvents_, {});
#if defined(__EMSCRIPTEN__)
    gamepads_.update(gamepads, plum_page_focused());
    pendingActivity_ = plum_second_finger_moved() || pendingActivity_;
#else
    gamepads_.update(gamepads, isFocused());
#endif
    for (const GamepadEvent& event : gamepads_.takeEvents()) {
      events_.emplace_back(event);
    }
    wheel_ = std::exchange(pendingWheel_, glm::vec2{0.0F});
    press_ = std::exchange(pendingPress_, std::nullopt);
    buttons_ = std::exchange(pendingButtons_, {});
    secondary_ = std::exchange(pendingSecondary_, {});
    middle_ = std::exchange(pendingMiddle_, {});
    drops_ = std::exchange(pendingDrops_, {});
    hadInput_ = woken_.exchange(false) || std::exchange(pendingActivity_, false) || gamepads_.changed() || !events_.empty() || wheel_ != glm::vec2{0.0F} ||
                !buttons_.empty() || !secondary_.empty() || !middle_.empty() || !drops_.empty();
  }

  [[nodiscard]] bool hadInput() const override { return hadInput_; }
  bool takeContentLost() override { return std::exchange(contentLost_, false); }

  [[nodiscard]] std::span<const InputEvent> inputEvents() const override { return events_; }
  [[nodiscard]] std::span<const Gamepad> gamepads() const override { return gamepads_.gamepads(); }

  [[nodiscard]] bool isVisible() const override {
#if defined(__EMSCRIPTEN__)
    return !plum_page_hidden();  // another tab, a minimized browser window
#else
    const FramebufferSize size = framebufferSize();
    return glfwGetWindowAttrib(window_, GLFW_ICONIFIED) == GLFW_FALSE &&
           glfwGetWindowAttrib(window_, GLFW_VISIBLE) == GLFW_TRUE && size.width > 0 && size.height > 0 &&
           !detail::glfwWaylandSuspended(window_);
#endif
  }

  void beforePresent() override {
    detail::glfwAskForNextFrame(window_);
    system_->presenting();
  }
  [[nodiscard]] bool readyForFrame() const override { return system_->readyForFrame(); }
  [[nodiscard]] bool framePending() const { return detail::glfwNextFramePending(window_); }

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

  void waitEvents(double timeoutSeconds) override { system_->waitEvents(timeoutSeconds); }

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
    plum_write_clipboard(terminated.c_str());
#endif
  }

  [[nodiscard]] bool shouldClose() const override { return glfwWindowShouldClose(window_) != 0; }

  [[nodiscard]] FramebufferSize framebufferSize() const override {
    FramebufferSize size;
    glfwGetFramebufferSize(window_, &size.width, &size.height);
    return size;
  }

  [[nodiscard]] float contentScale() const override {
    if (const char* forced = std::getenv("PLUM_CONTENT_SCALE")) {
      const float scale = std::strtof(forced, nullptr);
      if (scale > 0.0F) {
        return scale;
      }
    }
    if (const std::optional<float> scale = detail::glfwWindowScale(window_)) {
      return *scale;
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
    const glm::vec2 scale = logicalPerWindowUnit();

    PointerState state;
    state.position = glm::vec2{static_cast<float>(x), static_cast<float>(y)} * scale;
    state.primaryDown = glfwGetMouseButton(window_, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
    state.middleDown = glfwGetMouseButton(window_, GLFW_MOUSE_BUTTON_MIDDLE) == GLFW_PRESS;
#if defined(__EMSCRIPTEN__)
    state.inside = true;  // the JavaScript GLFW port does not track hovering
    state.touch = plum_pointer_touch();
    if (glm::vec2 second{0.0F}; state.touch && plum_second_finger(&second.x, &second.y)) {
      state.secondFinger = second * scale;
    }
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
      state.buttonEvents.push_back({event.down, event.position * scale, event.modifiers, event.cancelled});
    }
    for (const glm::vec2 press : secondary_) {
      state.secondaryPresses.push_back(press * scale);
    }
    for (const PointerButtonEvent& event : middle_) {
      state.middleEvents.push_back({event.down, event.position * scale, event.modifiers});
    }
    for (const FileDrop& drop : drops_) {
      state.fileDrops.push_back({.paths = drop.paths, .position = drop.position * scale});
    }
    return state;
  }

  [[nodiscard]] NativeWindowHandle nativeHandle() const override {
    return detail::glfwNativeHandle(window_);
  }

  [[nodiscard]] glm::vec2 screenPosition() const override {
    if (detail::glfwOnWayland()) {
      return glm::vec2{0.0F};  // GLFW reports an error for every question
    }
    int x = 0;
    int y = 0;
    glfwGetWindowPos(window_, &x, &y);
    return {static_cast<float>(x), static_cast<float>(y)};
  }
  void setScreenPosition(glm::vec2 position) override {
    if (detail::glfwOnWayland()) {
      return;
    }
    const glm::ivec2 at{glm::round(position)};
    const float scale = contentScale();
    glfwSetWindowPos(window_, at.x, at.y);
    if (contentScale() != scale) {
      glfwSetWindowPos(window_, at.x, at.y);  // the frame has another size there (Windows)
    }
  }
  void setSize(glm::vec2 size) override {
    const glm::vec2 window = size / logicalPerWindowUnit();
    glfwSetWindowSize(window_, std::max(1, static_cast<int>(std::lround(window.x))),
                      std::max(1, static_cast<int>(std::lround(window.y))));
  }
  void setMinimumSize(glm::vec2 size) override {
    minimum_ = size;
    applyMinimumSize();
  }
  void setTitle(std::string_view title) override { glfwSetWindowTitle(window_, std::string{title}.c_str()); }
  void setVisible(bool visible) override { visible ? detail::glfwShow(window_) : glfwHideWindow(window_); }
  void focus() override { glfwFocusWindow(window_); }
  void setTextInput(const std::optional<TextInputArea>& area) override {
    if (!area) {
      detail::setTextInput(window_, std::nullopt);
      return;
    }
    const glm::vec2 scale = logicalPerWindowUnit();
    detail::setTextInput(window_, TextInputArea{.position = area->position / scale, .size = area->size / scale});
  }
#if defined(__EMSCRIPTEN__)  // a canvas pixel is a logical one
  void setPasswordInput(const std::optional<TextInputArea>& area) override { detail::setPasswordInput(area); }
  void setTextInputPicker(std::weak_ptr<const TextInputPicker> picker) override {
    detail::setTextInputPicker(std::move(picker));
  }
#endif
  void cancelComposition() override { detail::cancelComposition(window_); }
  void setPointerShape(PointerShape shape) override {
    if (shape == shape_) {
      return;
    }
    shape_ = shape;
#if defined(__EMSCRIPTEN__)
    plum_set_cursor(cssCursor(shape));  // GLFW's port has no cursors
#else
    glfwSetCursor(window_, system_->cursor(shape));
#endif
  }
  [[nodiscard]] bool isMaximized() const override {
    // macOS reports a window in full screen as zoomed: that is not being maximized.
    const bool zoomed = glfwGetWindowAttrib(window_, GLFW_MAXIMIZED) == GLFW_TRUE && !actuallyFullscreen();
    return pending(maximize_, zoomed);
  }
  void setMaximized(bool maximized) override {
    if (maximized == isMaximized()) {
      return;
    }
    request(maximize_, maximized);
    maximized ? glfwMaximizeWindow(window_) : glfwRestoreWindow(window_);
  }
  [[nodiscard]] bool isFullscreen() const override { return pending(fullscreen_, actuallyFullscreen()); }
  void setFullscreen(bool fullscreen) override {
    if (fullscreen == isFullscreen()) {
      return;
    }
    request(fullscreen_, fullscreen);
    if (detail::glfwHasNativeFullscreen()) {
      detail::glfwToggleNativeFullscreen(window_);
      return;
    }
#if !defined(__EMSCRIPTEN__)
    if (fullscreen) {
      // The whole monitor showing most of the window; back to this place and size after.
      int width = 0;
      int height = 0;
      glfwGetWindowSize(window_, &width, &height);
      windowed_ = {.position = screenPosition(), .size = { static_cast<float>(width),
                                                           static_cast<float>(height) }};
      GLFWmonitor* monitor = detail::glfwWaylandMonitor(window_);
      if (monitor == nullptr) {
        monitor = monitorShowing(windowed_);
      }
      const GLFWvidmode* mode = monitor != nullptr ? glfwGetVideoMode(monitor) : nullptr;
      if (mode != nullptr) {
        glfwSetWindowMonitor(window_, monitor, 0, 0, mode->width, mode->height, mode->refreshRate);
      }
    } else {
      glfwSetWindowMonitor(window_, nullptr, static_cast<int>(windowed_.position.x),
                           static_cast<int>(windowed_.position.y), std::max(1, static_cast<int>(windowed_.size.x)),
                           std::max(1, static_cast<int>(windowed_.size.y)), 0);
    }
#endif
  }
  bool takeCloseRequest() override {
    if (glfwWindowShouldClose(window_) == 0) {
      return false;
    }
    glfwSetWindowShouldClose(window_, GLFW_FALSE);
    return true;
  }
  void requestClose() override {
    closeAsked_ = true;
    wake();
  }
  [[nodiscard]] ScreenRect titleBar() const override {
#if defined(__EMSCRIPTEN__)
    return {};
#else
    if (detail::glfwOnWayland()) {
      return {};
    }
    const auto [content, before, after] = outline();
    if (before.y > 0.0F) {
      return {.position = content.position - before, .size = {content.size.x + before.x + after.x, before.y}};
    }
    // No title bar: as much of the content's top as one would have.
    const float height = std::min(content.size.y, kUndecoratedStrip / logicalPerWindowUnit().y);
    return {.position = content.position, .size = {content.size.x, height}};
#endif
  }
  [[nodiscard]] bool isHeldByUser() const override { return detail::glfwHeldByUser(window_); }
  void moveOntoScreen(std::span<const Monitor> monitors) override {
    if (keepOnScreen_ && !monitors.empty()) {
      place(screenPosition(), monitors);
    }
  }
  [[nodiscard]] glm::vec2 toWindow(glm::vec2 screen) const override {
    return (screen - screenPosition()) * logicalPerWindowUnit();
  }
  [[nodiscard]] glm::vec2 toScreen(glm::vec2 local) const override {
    return screenPosition() + local / logicalPerWindowUnit();
  }

  // What the window system tells every window: another one is about to go, the displays changed.
  void beforeDestroyed(const GlfwWindow& other) {
    if (owner_ == &other) {
      detail::glfwSetOwner(window_, {});
      owner_ = nullptr;
    }
  }
  void addActivity() { pendingActivity_ = true; }

  // Window-system queries the window system asks every window.
  [[nodiscard]] glm::vec2 cursorInScreen() const {
    double x = 0.0;
    double y = 0.0;
    glfwGetCursorPos(window_, &x, &y);
    return screenPosition() + glm::vec2{static_cast<float>(x), static_cast<float>(y)};
  }
#if defined(__EMSCRIPTEN__)
  void beforePoll() { followCanvasSize(); }
#endif

 private:
  // A state change the system may animate (macOS full screen, zoom): until it shows, or for
  // at most kPendingSeconds, the window reports the requested state.
  struct Pending {
    bool wanted{false};
    double since{-1.0};  // glfwGetTime() of the request; < 0: none pending
  };
  static constexpr double kPendingSeconds = 2.0;
  static void request(Pending& pending, bool wanted) {
    pending.wanted = wanted;
    pending.since = glfwGetTime();
  }
  static bool pending(Pending& pending, bool actual) {
    if (pending.since < 0.0) {
      return actual;
    }
    if (actual == pending.wanted || glfwGetTime() - pending.since > kPendingSeconds) {
      pending.since = -1.0;
      return actual;
    }
    return pending.wanted;
  }
  [[nodiscard]] bool actuallyFullscreen() const {
    if (detail::glfwHasNativeFullscreen()) {
      return detail::glfwInNativeFullscreen(window_);
    }
#if defined(__EMSCRIPTEN__)
    return false;
#else
    return glfwGetWindowMonitor(window_) != nullptr;
#endif
  }
#if !defined(__EMSCRIPTEN__)
  // The monitor whose area overlaps `rect` most (else the primary).
  static GLFWmonitor* monitorShowing(const ScreenRect& rect) {
    int count = 0;
    GLFWmonitor** monitors = glfwGetMonitors(&count);
    GLFWmonitor* best = glfwGetPrimaryMonitor();
    float bestArea = 0.0F;
    for (int i = 0; i < count; ++i) {
      int x = 0;
      int y = 0;
      glfwGetMonitorPos(monitors[i], &x, &y);
      const GLFWvidmode* mode = glfwGetVideoMode(monitors[i]);
      if (mode == nullptr) {
        continue;
      }
      const glm::vec2 low = glm::max(rect.position, glm::vec2{static_cast<float>(x), static_cast<float>(y)});
      const glm::vec2 high = glm::min(rect.position + rect.size,
                                      glm::vec2{static_cast<float>(x + mode->width), static_cast<float>(y + mode->height)});
      const glm::vec2 overlap = glm::max(high - low, glm::vec2{0.0F});
      if (overlap.x * overlap.y > bestArea) {
        bestArea = overlap.x * overlap.y;
        best = monitors[i];
      }
    }
    return best;
  }
#endif

  // The content's rectangle and the sizes of the frame around it (left and top, right and
  // bottom), in screen coordinates.
  struct Outline {
    ScreenRect content;
    glm::vec2 before{0.0F};
    glm::vec2 after{0.0F};
  };
  [[nodiscard]] Outline outline() const {
    glm::ivec2 size{0};
    glm::ivec2 before{0};
    glm::ivec2 after{0};
    glfwGetWindowSize(window_, &size.x, &size.y);
    glfwGetWindowFrameSize(window_, &before.x, &before.y, &after.x, &after.y);
    return {.content = {.position = screenPosition(), .size = size}, .before = before, .after = after};
  }

  // Puts the content's top-left at `position`, moved and shrunk so the window with its
  // frame stays inside a monitor's work area (none given: as it is).
  void place(glm::vec2 position, std::span<const Monitor> monitors) {
    if (detail::glfwOnWayland()) {
      return;  // the compositor's to do
    }
    // First there, then measured: on a monitor with another scale the window and its frame
    // have another size in pixels (Windows). Fitting it in may take it to yet another one.
    glm::vec2 at = glm::round(position);
    setScreenPosition(at);
    if (monitors.empty()) {
      return;
    }
    constexpr int kMaxRounds = 3;
    for (int round = 0; round < kMaxRounds; ++round) {
      const auto [content, before, after] = outline();
      const glm::vec2 frame = before + after;
      const ScreenRect kept = keepOnScreen({.position = position - before, .size = content.size + frame}, monitors);
      const glm::vec2 size = glm::floor(kept.size - frame);
      const bool shrinks = size != content.size && size.x >= 1.0F && size.y >= 1.0F;
      const glm::vec2 fitted = glm::round(kept.position + before);
      if (!shrinks && fitted == at) {
        break;
      }
      if (shrinks) {
        glfwSetWindowSize(window_, static_cast<int>(size.x), static_cast<int>(size.y));
      }
      at = fitted;
      setScreenPosition(at);
    }
  }

  // GLFW keeps it in window units, whose logical size changes with the scale on Windows.
  void applyMinimumSize() {
    if (!minimum_) {
      return;
    }
    const glm::vec2 window = *minimum_ / logicalPerWindowUnit();
    glfwSetWindowSizeLimits(window_, std::max(1, static_cast<int>(std::ceil(window.x))),
                            std::max(1, static_cast<int>(std::ceil(window.y))), GLFW_DONT_CARE, GLFW_DONT_CARE);
  }

  // Window coordinates per framebuffer pixel differ by platform (macOS and browsers:
  // logical; X11/Windows: physical), so go through physical pixels: (framebuffer / window
  // size) / content scale.
  [[nodiscard]] glm::vec2 logicalPerWindowUnit() const {
    int windowWidth = 0;
    int windowHeight = 0;
    glfwGetWindowSize(window_, &windowWidth, &windowHeight);
    const FramebufferSize framebuffer = framebufferSize();
    return glm::vec2{
               windowWidth > 0 ? static_cast<float>(framebuffer.width) / static_cast<float>(windowWidth) : 1.0F,
               windowHeight > 0 ? static_cast<float>(framebuffer.height) / static_cast<float>(windowHeight) : 1.0F} /
           contentScale();
  }

  [[maybe_unused]] static constexpr float kUndecoratedStrip = 32.0F;  // logical pixels, see titleBar()

  static void activity(GLFWwindow* window) {
    static_cast<GlfwWindow*>(glfwGetWindowUserPointer(window))->pendingActivity_ = true;
  }
  // Activity after which the window may no longer show what was presented.
  static void lost(GLFWwindow* window) {
    activity(window);
    static_cast<GlfwWindow*>(glfwGetWindowUserPointer(window))->contentLost_ = true;
  }

  GlfwWindowSystem* system_;
  GLFWwindow* window_{nullptr};
  const IWindow* owner_;  // null once that is gone
  bool keepOnScreen_;
  std::optional<glm::vec2> minimum_;  // logical pixels, see setMinimumSize()
  mutable Pending maximize_;
  mutable Pending fullscreen_;
  ScreenRect windowed_;  // place and size before monitor full screen (not macOS)
#if defined(__EMSCRIPTEN__)
  // The canvas fills the browser window. In HiDPI mode GLFW sets the canvas's CSS size
  // itself, so follow the window's inner size (CSS pixels = logical pixels) instead.
  void followCanvasSize() {
    int size[2] = {0, 0};
    plum_window_inner_size(&size[0], &size[1]);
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
  GamepadTracker gamepads_;
  glm::vec2 wheel_{0.0F};
  std::optional<glm::vec2> pendingPress_;  // window coordinates
  std::optional<glm::vec2> press_;
  std::vector<PointerButtonEvent> pendingButtons_;  // window coordinates
  std::vector<PointerButtonEvent> pendingMiddle_;    // middle-button changes, window coordinates
  std::vector<glm::vec2> pendingSecondary_;          // right-button presses, window coordinates
  std::vector<FileDrop> pendingDrops_;               // window coordinates
  glm::vec2 cursor_{0.0F};       // as last reported, window coordinates
  bool pendingActivity_{false};  // motion, resize, focus, refresh since the last poll
  bool hadInput_{false};
  std::atomic<bool> woken_{false};  // wake() since the last poll (set from any thread)
  bool closeAsked_{false};  // requestClose() since the last poll
  bool contentLost_{true};  // refresh, resize, restore since takeContentLost(); nothing shown yet
  PointerShape shape_{PointerShape::Arrow};
  [[maybe_unused]] bool occluded_{true};  // not on screen at the last poll, see glfwOccluded()
  std::vector<glm::vec2> secondary_;
  std::vector<PointerButtonEvent> middle_;
  std::vector<PointerButtonEvent> buttons_;
  std::vector<FileDrop> drops_;
};

std::unique_ptr<IWindow> GlfwWindowSystem::createWindow(const WindowConfig& config) {
  if (!supportsWindows()) {
    return nullptr;
  }
  return std::make_unique<GlfwWindow>(config, *this);
}

void GlfwWindowSystem::remove(GlfwWindow* window) {
  if (dialogs_ != nullptr) {
    dialogs_->windowGoes(*window);
    if (window == main_) {
      dialogs_->end();  // results would wake a window that is gone
    }
  }
  if (window == main_) {
    main_ = nullptr;
  }
  std::erase(windows_, window);
  for (GlfwWindow* other : windows_) {
    other->beforeDestroyed(*window);
  }
}

void GlfwWindowSystem::wakeMain() const {
  if (main_ != nullptr) {
    main_->wake();
  }
}

void GlfwWindowSystem::monitorsChanged() {
  ++monitorChanges_;
  for (GlfwWindow* window : windows_) {
    window->addActivity();  // a frame that puts the windows back on a screen
  }
}

void GlfwWindowSystem::pollEvents() {
#if defined(__EMSCRIPTEN__)
  for (GlfwWindow* window : windows_) {
    window->beforePoll();
  }
#endif
  glfwPollEvents();
  handOverAll();
}

void GlfwWindowSystem::handOverAll() {
  // A copy: nothing here creates or destroys windows, but stay safe if a callback does.
  const std::vector<GlfwWindow*> windows = windows_;
  const std::vector<Gamepad> gamepads = detail::readGamepads();
  seenGamepads_.clear();
  std::ranges::transform(gamepads, std::back_inserter(seenGamepads_), withDeadZones);
  for (GlfwWindow* window : windows) {
    window->handOver(gamepads);
  }
}

bool GlfwWindowSystem::gamepadsMoved() const {
  return !std::ranges::equal(detail::readGamepads(), seenGamepads_, {}, withDeadZones);
}

bool GlfwWindowSystem::hadInput() const {
  return std::ranges::any_of(windows_, [](const GlfwWindow* w) { return w->hadInput(); });
}
bool GlfwWindowSystem::anyVisible() const {
  return std::ranges::any_of(windows_, [](const GlfwWindow* w) { return w->isVisible(); });
}
bool GlfwWindowSystem::anyFocused() const {
  return std::ranges::any_of(windows_, [](const GlfwWindow* w) { return w->isFocused(); });
}
std::ptrdiff_t GlfwWindowSystem::pendingFrames() const {
  return std::ranges::count_if(windows_, [](const GlfwWindow* w) { return w->framePending(); });
}
// One answer is enough: windows nobody sees get none, and must not hold up the others.
bool GlfwWindowSystem::readyForFrame() const {
  const std::ptrdiff_t pending = pendingFrames();
  return pending == 0 || pending < pendingAtPresent_;
}
std::vector<Monitor> GlfwWindowSystem::monitors() const {
  std::vector<Monitor> found;
#if !defined(__EMSCRIPTEN__)
  int count = 0;
  GLFWmonitor** monitors = glfwGetMonitors(&count);
  const GLFWmonitor* primary = glfwGetPrimaryMonitor();
  for (int i = 0; i < count; ++i) {
    GLFWmonitor* m = monitors[i];
    Monitor monitor;
    const char* name = glfwGetMonitorName(m);
    monitor.name = name != nullptr ? name : "";
    int x = 0;
    int y = 0;
    glfwGetMonitorPos(m, &x, &y);
    monitor.position = {static_cast<float>(x), static_cast<float>(y)};
    if (const GLFWvidmode* mode = glfwGetVideoMode(m); mode != nullptr) {
      // In screen coordinates like the rest (macOS reports modes in points).
      monitor.size = {static_cast<float>(mode->width), static_cast<float>(mode->height)};
    }
    float scaleX = 1.0F;
    float scaleY = 1.0F;
    glfwGetMonitorContentScale(m, &scaleX, &scaleY);
    monitor.contentScale = scaleX;
    int workX = 0;
    int workY = 0;
    int workWidth = 0;
    int workHeight = 0;
    glfwGetMonitorWorkarea(m, &workX, &workY, &workWidth, &workHeight);
    monitor.workPosition = {static_cast<float>(workX), static_cast<float>(workY)};
    monitor.workSize = {static_cast<float>(workWidth), static_cast<float>(workHeight)};
    monitor.primary = m == primary;
    found.push_back(std::move(monitor));
  }
#endif
  return found;
}

glm::vec2 GlfwWindowSystem::cursorScreenPosition() const {
  return windows_.empty() ? glm::vec2{0.0F} : windows_.front()->cursorInScreen();
}

// The system's file dialogs, which close before their owner window does.
class GlfwFileDialogs final : public detail::FileDialogs {
 public:
  INJECT(GlfwFileDialogs(GlfwWindowSystem* system)) : FileDialogs(detail::makeSystemDialogs()), system_(system) {
    system_->setFileDialogs(this);
  }
  GlfwFileDialogs(const GlfwFileDialogs&) = delete;
  GlfwFileDialogs& operator=(const GlfwFileDialogs&) = delete;
  ~GlfwFileDialogs() override { system_->setFileDialogs(nullptr); }

 private:
  GlfwWindowSystem* system_;
};

class GlfwSystemMenu final : public ISystemMenu {
 public:
  INJECT(GlfwSystemMenu(GlfwWindowSystem* system)) : menu_(detail::makeSystemMenu([system] { system->wakeMain(); })) {}

  [[nodiscard]] bool available() const override { return menu_->available(); }
  void setMenus(const std::vector<MenuItem>& menus) override { menu_->setMenus(menus); }
  [[nodiscard]] std::vector<std::vector<int>> takeChoices() override { return menu_->takeChoices(); }
  void setWindowShortcuts(std::span<const Shortcut> shortcuts) override { menu_->setWindowShortcuts(shortcuts); }

 private:
  std::unique_ptr<ISystemMenu> menu_;
};

class SystemUrlOpener final : public IUrlOpener {
 public:
  INJECT(SystemUrlOpener()) = default;
  bool open(std::string_view url) override {
    if (!isOpenableUrl(url)) {
      const std::string start{url.substr(0, 200)};
      detail::say(MessageLevel::Warning, "platform", "not opened, only http, https and mailto addresses are: %s",
                  start.c_str());
      return false;
    }
    return detail::openWithSystem(std::string{url});
  }
};

class GlfwPageAddress final : public IPageAddress {
 public:
  INJECT(GlfwPageAddress(GlfwWindowSystem* system)) : address_(detail::makePageAddress([system] { system->wakeMain(); })) {}

  [[nodiscard]] std::string fragment() const override { return address_->fragment(); }
  void go(std::string_view fragment) override { address_->go(fragment); }
  void replace(std::string_view fragment) override { address_->replace(fragment); }
  void onChange(std::function<void(const std::string&)> changed) override { address_->onChange(std::move(changed)); }

 private:
  std::unique_ptr<IPageAddress> address_;
};

}  // namespace

#if defined(__EMSCRIPTEN__)
extern "C" EMSCRIPTEN_KEEPALIVE void plum_paste_codepoint(void* window, unsigned int codepoint) {
  static_cast<GlfwWindow*>(window)->addTypedCodepoint(static_cast<char32_t>(codepoint));
}
#endif

fruit::Component<fruit::Required<WindowConfig>, IWindow, IClipboard, IWindowSystem, IFileDialogs, ISystemMenu,
                 IUrlOpener, IPageAddress>
getWindowComponent() {
  // IWindow and IClipboard bind to the same GlfwWindow instance (the main window).
  return fruit::createComponent()
      .bind<IWindow, GlfwWindow>()
      .bind<IClipboard, GlfwWindow>()
      .bind<IWindowSystem, GlfwWindowSystem>()
      .bind<IFileDialogs, GlfwFileDialogs>()
      .bind<ISystemMenu, GlfwSystemMenu>()
      .bind<IUrlOpener, SystemUrlOpener>()
      .bind<IPageAddress, GlfwPageAddress>();
}

}  // namespace plum
