#pragma once

#include <span>
#include <string>

#include <optional>

#include <glm/glm.hpp>

#include "engine/platform/input.hpp"

namespace engine {

/// Window size in logical pixels (see IWindow::contentScale()).
struct WindowConfig {
  std::string title{"Engine"};
  int width{1280};
  int height{720};
};

struct FramebufferSize {
  int width{};
  int height{};

  friend bool operator==(const FramebufferSize&, const FramebufferSize&) = default;
};

/// Pointer (mouse) state, sampled once per frame by pollEvents().
struct PointerState {
  glm::vec2 position{0.0F};  // logical pixels, origin top-left, y down (the UI's space)
  bool primaryDown{false};   // left mouse button
  bool inside{false};        // cursor is over the window
  /// Mouse wheel / touchpad scrolling during the last pollEvents(), in wheel steps
  /// (touchpads give fractions). y > 0: scrolled up (away from the user); x > 0: right.
  /// Shift+wheel arrives as x.
  glm::vec2 wheel{0.0F};
  /// Where the primary button went down, if it went down during the last pollEvents().
  /// `position` is sampled once per frame, so a fast press-and-move has already left the
  /// pressed spot by then; picking a press uses this instead (see pressPoint()).
  std::optional<glm::vec2> pressPosition{};

  /// The spot a press this frame should act on: pressPosition, else position.
  [[nodiscard]] glm::vec2 pressPoint() const { return pressPosition.value_or(position); }
};

/// Opaque handles the renderer needs to attach to a window.
struct NativeWindowHandle {
  void* window{};   // X11 Window / HWND / NSWindow*
  void* display{};  // X11 Display*, null on other platforms
};

class IWindow {
 public:
  virtual ~IWindow() = default;

  /// Processes window-system events. Replaces the input events of the previous call.
  virtual void pollEvents() = 0;
  /// Key and text events received by the last pollEvents(), in order.
  [[nodiscard]] virtual std::span<const InputEvent> inputEvents() const = 0;
  [[nodiscard]] virtual bool shouldClose() const = 0;
  /// The drawable size in physical pixels.
  [[nodiscard]] virtual FramebufferSize framebufferSize() const = 0;
  /// Physical pixels per logical pixel: 1 on ordinary screens, e.g. 2 on HiDPI ones
  /// (desktop: the monitor's content scale; browser: devicePixelRatio). The environment
  /// variable ENGINE_CONTENT_SCALE overrides it (to try HiDPI layouts on any screen).
  [[nodiscard]] virtual float contentScale() const = 0;
  [[nodiscard]] virtual PointerState pointer() const = 0;
  [[nodiscard]] virtual NativeWindowHandle nativeHandle() const = 0;
};

}  // namespace engine
