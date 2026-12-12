#pragma once

#include <string>

namespace engine {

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

/// Opaque handles the renderer needs to attach to a window.
struct NativeWindowHandle {
  void* window{};   // X11 Window / HWND / NSWindow*
  void* display{};  // X11 Display*, null on other platforms
};

class IWindow {
 public:
  virtual ~IWindow() = default;

  virtual void pollEvents() = 0;
  [[nodiscard]] virtual bool shouldClose() const = 0;
  [[nodiscard]] virtual FramebufferSize framebufferSize() const = 0;
  [[nodiscard]] virtual NativeWindowHandle nativeHandle() const = 0;
};

}  // namespace engine
