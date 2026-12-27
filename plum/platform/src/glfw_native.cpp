// SPDX-License-Identifier: MPL-2.0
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
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
#include <X11/Xatom.h>
// Not from glfw3native.h, which would ask for Wayland's headers. Weak: null where GLFW was
// built without Wayland or without nix/glfw-wayland-owner.patch and -suspended.patch.
struct wl_display;
struct wl_surface;
extern "C" {
[[gnu::weak]] wl_display* glfwGetWaylandDisplay();
[[gnu::weak]] wl_surface* glfwGetWaylandWindow(GLFWwindow* window);
[[gnu::weak]] void glfwSetWaylandOwner(GLFWwindow* window, wl_surface* owner);
[[gnu::weak]] GLFWmonitor* glfwGetWaylandWindowMonitor(GLFWwindow* window);
[[gnu::weak]] int glfwGetWaylandWindowSuspended(GLFWwindow* window);
[[gnu::weak]] void glfwRequestWaylandFrame(GLFWwindow* window);
[[gnu::weak]] int glfwGetWaylandFramePending(GLFWwindow* window);
}
#endif
#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#endif

namespace plum::detail {

bool glfwOnWayland() {
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
  return glfwGetPlatform() == GLFW_PLATFORM_WAYLAND;
#else
  return false;
#endif
}

void glfwShow(GLFWwindow* window) {
  glfwShowWindow(window);
  // A Wayland compositor ends the program when it draws before the first configuration came.
  // Some send it when they have nothing else to do, later than GLFW waits for it.
  constexpr double kPatienceSeconds = 5.0;
  const double end = glfwGetTime() + kPatienceSeconds;
  while (glfwOnWayland() && glfwGetWindowAttrib(window, GLFW_VISIBLE) == GLFW_FALSE && glfwGetTime() < end) {
    glfwWaitEventsTimeout(0.01);
  }
}

GLFWmonitor* glfwWaylandMonitor(GLFWwindow* window) {
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
  if (glfwOnWayland() && glfwGetWaylandWindowMonitor != nullptr) {
    return glfwGetWaylandWindowMonitor(window);
  }
#else
  (void)window;
#endif
  return nullptr;
}

bool glfwWaylandSuspended(GLFWwindow* window) {
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
  return glfwOnWayland() && glfwGetWaylandWindowSuspended != nullptr &&
         glfwGetWaylandWindowSuspended(window) == GLFW_TRUE;
#else
  (void)window;
  return false;
#endif
}

void glfwAskForNextFrame(GLFWwindow* window) {
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
  if (glfwOnWayland() && glfwRequestWaylandFrame != nullptr) {
    glfwRequestWaylandFrame(window);
  }
#else
  (void)window;
#endif
}

bool glfwNextFramePending(GLFWwindow* window) {
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
  return glfwOnWayland() && glfwGetWaylandFramePending != nullptr && glfwGetWaylandFramePending(window) == GLFW_TRUE;
#else
  (void)window;
  return false;
#endif
}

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
  if (glfwOnWayland() && glfwGetWaylandWindow != nullptr && glfwGetWaylandDisplay != nullptr) {
    handle.window = glfwGetWaylandWindow(window);
    handle.display = glfwGetWaylandDisplay();
    handle.kind = NativeWindowKind::Wayland;
    return handle;
  }
  handle.window = reinterpret_cast<void*>(static_cast<std::uintptr_t>(glfwGetX11Window(window)));
  handle.display = glfwGetX11Display();
#elif defined(__APPLE__)
  handle.window = static_cast<void*>(glfwGetCocoaWindow(window));
#else
#error "Unsupported platform: add its native window handle here"
#endif
  return handle;
}

bool glfwOccluded(GLFWwindow* window) {
#if defined(__APPLE__)
  constexpr unsigned long kNSWindowOcclusionStateVisible = 1UL << 1U;
  using State = unsigned long (*)(id, SEL);
  const unsigned long state =
      reinterpret_cast<State>(objc_msgSend)(glfwGetCocoaWindow(window), sel_registerName("occlusionState"));
  return (state & kNSWindowOcclusionStateVisible) == 0;
#else
  return glfwWaylandSuspended(window);
#endif
}

void glfwSetOwner(GLFWwindow* window, const NativeWindowHandle& owner) {
#if defined(__APPLE__)
  if (owner.window == nullptr) {
    // [[child parentWindow] removeChildWindow:child]
    using Parent = id (*)(id, SEL);
    using RemoveChild = void (*)(id, SEL, id);
    const id child = glfwGetCocoaWindow(window);
    const id parent = reinterpret_cast<Parent>(objc_msgSend)(child, sel_registerName("parentWindow"));
    reinterpret_cast<RemoveChild>(objc_msgSend)(parent, sel_registerName("removeChildWindow:"), child);
    return;
  }
  // [owner addChildWindow:child ordered:NSWindowAbove]
  constexpr long kNSWindowAbove = 1;
  using AddChild = void (*)(id, SEL, id, long);
  reinterpret_cast<AddChild>(objc_msgSend)(static_cast<id>(owner.window), sel_registerName("addChildWindow:ordered:"),
                                           glfwGetCocoaWindow(window), kNSWindowAbove);
#elif defined(__linux__) && !defined(__EMSCRIPTEN__)
  if (glfwOnWayland()) {
    if (glfwSetWaylandOwner != nullptr) {
      glfwSetWaylandOwner(window, static_cast<wl_surface*>(owner.window));
    }
    return;
  }
  if (owner.window == nullptr) {
    XDeleteProperty(glfwGetX11Display(), glfwGetX11Window(window), XA_WM_TRANSIENT_FOR);
    return;
  }
  XSetTransientForHint(glfwGetX11Display(), glfwGetX11Window(window),
                       static_cast<::Window>(reinterpret_cast<std::uintptr_t>(owner.window)));
#elif defined(_WIN32)
  // The "parent" of a top-level window is its owner.
  SetWindowLongPtrW(glfwGetWin32Window(window), GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(owner.window));
#else
  (void)window;
  (void)owner;
#endif
}

#if !defined(_WIN32)  // else in win32_window.cpp
// NOLINTNEXTLINE(performance-unnecessary-value-param): kept on Windows
void connectWindow(GLFWwindow* /*window*/, std::function<void()> /*released*/) {}
void disconnectWindow(GLFWwindow* /*window*/) {}

bool glfwHeldByUser(GLFWwindow* window) {
#if defined(__APPLE__)
  (void)window;
  using PressedButtons = unsigned long (*)(id, SEL);
  const unsigned long pressed = reinterpret_cast<PressedButtons>(objc_msgSend)(
      reinterpret_cast<id>(objc_getClass("NSEvent")), sel_registerName("pressedMouseButtons"));
  return pressed != 0;
#elif defined(__linux__) && !defined(__EMSCRIPTEN__)
  if (glfwOnWayland()) {
    return false;
  }
  // The window manager moves and resizes; what it does shows in the buttons only.
  ::Window root = 0;
  ::Window child = 0;
  int rootX = 0;
  int rootY = 0;
  int x = 0;
  int y = 0;
  unsigned int state = 0;
  XQueryPointer(glfwGetX11Display(), glfwGetX11Window(window), &root, &child, &rootX, &rootY, &x, &y, &state);
  return (state & (Button1Mask | Button2Mask | Button3Mask)) != 0;
#else
  (void)window;
  return false;
#endif
}

std::optional<float> glfwWindowScale(GLFWwindow* window) {
  (void)window;
  return std::nullopt;
}
#endif

bool glfwHasNativeFullscreen() {
#if defined(__APPLE__)
  return true;
#else
  return false;
#endif
}

bool glfwInNativeFullscreen(GLFWwindow* window) {
#if defined(__APPLE__)
  constexpr unsigned long kNSWindowStyleMaskFullScreen = 1UL << 14U;
  using StyleMask = unsigned long (*)(id, SEL);
  const unsigned long mask =
      reinterpret_cast<StyleMask>(objc_msgSend)(glfwGetCocoaWindow(window), sel_registerName("styleMask"));
  return (mask & kNSWindowStyleMaskFullScreen) != 0;
#else
  (void)window;
  return false;
#endif
}

void glfwToggleNativeFullscreen(GLFWwindow* window) {
#if defined(__APPLE__)
  using Toggle = void (*)(id, SEL, id);
  reinterpret_cast<Toggle>(objc_msgSend)(glfwGetCocoaWindow(window), sel_registerName("toggleFullScreen:"), nullptr);
#else
  (void)window;
#endif
}

#if !defined(_WIN32)  // else in win32_window.cpp
#if defined(__APPLE__)
namespace {
struct TrackingTimer {
  CFRunLoopTimerRef timer{nullptr};
  std::function<void()> tick;
};
}  // namespace
#endif

void* glfwAddTrackingTimer(double interval, std::function<void()> tick) {
#if defined(__APPLE__)
  auto* timer = new TrackingTimer{.tick = std::move(tick)};
  CFRunLoopTimerContext context{.version = 0, .info = timer, .retain = nullptr, .release = nullptr,
                                .copyDescription = nullptr};
  timer->timer = CFRunLoopTimerCreate(
      kCFAllocatorDefault, CFAbsoluteTimeGetCurrent() + interval, interval, 0, 0,
      [](CFRunLoopTimerRef, void* info) { static_cast<TrackingTimer*>(info)->tick(); }, &context);
  // Only in the tracking mode: in the default mode our own loop runs.
  CFRunLoopAddTimer(CFRunLoopGetMain(), timer->timer, CFSTR("NSEventTrackingRunLoopMode"));
  return timer;
#else
  (void)interval;
  (void)tick;
  return nullptr;
#endif
}

void glfwRemoveTrackingTimer(void* handle) {
#if defined(__APPLE__)
  auto* timer = static_cast<TrackingTimer*>(handle);
  if (timer == nullptr) {
    return;
  }
  CFRunLoopTimerInvalidate(timer->timer);
  CFRelease(timer->timer);
  delete timer;
#else
  (void)handle;
#endif
}
#endif

}  // namespace plum::detail
