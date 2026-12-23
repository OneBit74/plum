// SPDX-License-Identifier: MPL-2.0
#include "win32_window.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <utility>
#include <vector>

#include "glfw_native.hpp"

namespace plum::detail {
namespace {

struct Hook {
  MessageHookId id{0};
  MessageHook call;
  bool removed{false};
};

struct HookedWindow {
  WNDPROC original{nullptr};
  std::vector<std::shared_ptr<Hook>> hooks;
};

std::map<HWND, HookedWindow>& hookedWindows() {
  static std::map<HWND, HookedWindow> windows;
  return windows;
}

LRESULT CALLBACK hookedProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  const auto found = hookedWindows().find(window);
  if (found == hookedWindows().end()) {
    return DefWindowProcW(window, message, wParam, lParam);
  }
  // Copies: a hook may add and remove hooks, run a message loop or destroy the window.
  const WNDPROC original = found->second.original;
  const std::vector<std::shared_ptr<Hook>> hooks = found->second.hooks;
  if (message == WM_NCDESTROY) {  // a window's last message
    hookedWindows().erase(found);
  }
  for (auto hook = hooks.rbegin(); hook != hooks.rend(); ++hook) {
    if ((*hook)->removed) {
      continue;
    }
    if (const std::optional<LRESULT> result = (*hook)->call(window, message, wParam, lParam)) {
      return *result;
    }
  }
  return CallWindowProcW(original, window, message, wParam, lParam);
}

// Functions newer than the oldest Windows GLFW runs on (Windows 10 1607); null without them.
struct DpiFunctions {
  decltype(&GetDpiForWindow) dpiForWindow{nullptr};
  decltype(&AdjustWindowRectExForDpi) adjustWindowRect{nullptr};
};

const DpiFunctions& dpiFunctions() {
  static const DpiFunctions functions = [] {
    DpiFunctions found;
    if (const HMODULE user32 = GetModuleHandleW(L"user32.dll"); user32 != nullptr) {
      using Any = void (*)();  // the function type the compiler takes any other for
      found.dpiForWindow = reinterpret_cast<decltype(found.dpiForWindow)>(
          reinterpret_cast<Any>(GetProcAddress(user32, "GetDpiForWindow")));
      found.adjustWindowRect = reinterpret_cast<decltype(found.adjustWindowRect)>(
          reinterpret_cast<Any>(GetProcAddress(user32, "AdjustWindowRectExForDpi")));
    }
    return found;
  }();
  return functions;
}

// The size of the window, frame included, that shows as many logical pixels at `dpi` as it
// does now. The system's own suggestion scales the frame along and rounds: a window would
// change its logical size by a pixel on the way to another monitor and back.
std::optional<SIZE> sizeAtDpi(HWND window, UINT dpi) {
  const DpiFunctions& functions = dpiFunctions();
  if (functions.dpiForWindow == nullptr || functions.adjustWindowRect == nullptr || IsZoomed(window) != 0 ||
      IsIconic(window) != 0) {
    return std::nullopt;
  }
  const UINT now = functions.dpiForWindow(window);
  RECT content{};
  if (now == 0 || GetClientRect(window, &content) == 0) {
    return std::nullopt;
  }
  const auto scaled = [now, dpi](LONG pixels) {
    const double logical = std::round(static_cast<double>(pixels) * USER_DEFAULT_SCREEN_DPI / now);
    return static_cast<LONG>(std::lround(logical * dpi / USER_DEFAULT_SCREEN_DPI));
  };
  RECT outer{0, 0, scaled(content.right), scaled(content.bottom)};
  if (functions.adjustWindowRect(&outer, static_cast<DWORD>(GetWindowLongPtrW(window, GWL_STYLE)), FALSE,
                                 static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE)), dpi) == 0) {
    return std::nullopt;
  }
  return SIZE{outer.right - outer.left, outer.bottom - outer.top};
}

struct TrackingTimer {
  UINT milliseconds{0};
  std::function<void()> tick;
};
// Shared: a tick may remove the timer it runs from.
std::shared_ptr<TrackingTimer>& trackingTimer() {
  static std::shared_ptr<TrackingTimer> timer;
  return timer;
}
constexpr UINT_PTR kTimerId = 0x504C554D;  // "PLUM": GLFW uses none

struct ConnectedWindow {
  MessageHookId hook{0};
  std::function<void()> released;
  bool moving{false};  // in the system's loop that moves or resizes the window
  bool inMenu{false};  // in the system's loop of a menu
};

std::map<HWND, ConnectedWindow>& connectedWindows() {
  static std::map<HWND, ConnectedWindow> windows;
  return windows;
}

// Messages are dispatched by the system's loops until they end, a timer's too.
void setLoop(HWND window, bool ConnectedWindow::* loop, bool running) {
  ConnectedWindow& state = connectedWindows().at(window);
  const bool before = state.moving || state.inMenu;
  state.*loop = running;
  const bool after = state.moving || state.inMenu;  // the system menu's "Move" overlaps both
  if (after && !before && trackingTimer() != nullptr) {
    SetTimer(window, kTimerId, trackingTimer()->milliseconds, nullptr);
  } else if (!after && before) {
    KillTimer(window, kTimerId);
  }
}

std::optional<LRESULT> onMessage(HWND window, UINT message, WPARAM wParam, LPARAM& lParam) {
  const auto found = connectedWindows().find(window);
  if (found == connectedWindows().end()) {
    return std::nullopt;
  }
  switch (message) {
    case WM_ENTERSIZEMOVE:
      setLoop(window, &ConnectedWindow::moving, true);
      break;
    case WM_EXITSIZEMOVE: {
      setLoop(window, &ConnectedWindow::moving, false);
      const std::function<void()> released = found->second.released;
      released();
      break;
    }
    case WM_ENTERMENULOOP:
      setLoop(window, &ConnectedWindow::inMenu, true);
      break;
    case WM_EXITMENULOOP:
      setLoop(window, &ConnectedWindow::inMenu, false);
      break;
    case WM_TIMER:
      if (wParam == kTimerId) {
        if (const std::shared_ptr<TrackingTimer> timer = trackingTimer()) {
          timer->tick();  // a whole frame: may close windows, this one included
        }
        return 0;
      }
      break;
    case WM_GETDPISCALEDSIZE:
      if (const std::optional<SIZE> size = sizeAtDpi(window, static_cast<UINT>(wParam))) {
        *reinterpret_cast<SIZE*>(lParam) = *size;  // NOLINT(performance-no-int-to-ptr): Windows passes pointers so
        return TRUE;
      }
      break;
    case WM_DPICHANGED:
      // GLFW sizes the window for the new scale, and its smallest size, in pixels of the old
      // one, would get in the way. GlfwWindow sets it anew when GLFW reports the scale.
      if (auto* glfw = static_cast<GLFWwindow*>(GetPropW(window, L"GLFW")); glfw != nullptr) {
        glfwSetWindowSizeLimits(glfw, GLFW_DONT_CARE, GLFW_DONT_CARE, GLFW_DONT_CARE, GLFW_DONT_CARE);
      }
      break;
    default:
      break;
  }
  return std::nullopt;
}

}  // namespace

MessageHookId addMessageHook(HWND window, MessageHook hook) {
  static MessageHookId last = 0;
  auto [found, added] = hookedWindows().try_emplace(window);
  if (added) {
    // Stored before the wrapper is in place: messages may come at once.
    found->second.original = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(window, GWLP_WNDPROC));  // NOLINT(performance-no-int-to-ptr): Windows passes pointers so
    SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&hookedProcedure));
  }
  found->second.hooks.push_back(std::make_shared<Hook>(Hook{.id = ++last, .call = std::move(hook)}));
  return last;
}

void removeMessageHook(HWND window, MessageHookId id) {
  const auto found = hookedWindows().find(window);
  if (found == hookedWindows().end()) {
    return;
  }
  std::vector<std::shared_ptr<Hook>>& hooks = found->second.hooks;
  std::erase_if(hooks, [id](const std::shared_ptr<Hook>& hook) {
    hook->removed = hook->removed || hook->id == id;  // a message being handled skips it
    return hook->id == id;
  });
  // Someone else's wrapper around ours calls ours as long as the window lives: it stays then.
  if (hooks.empty() && GetWindowLongPtrW(window, GWLP_WNDPROC) == reinterpret_cast<LONG_PTR>(&hookedProcedure)) {
    SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(found->second.original));
    hookedWindows().erase(found);
  }
}

void connectWindow(GLFWwindow* window, std::function<void()> released) {
  const HWND handle = glfwGetWin32Window(window);
  connectedWindows()[handle].released = std::move(released);
  connectedWindows()[handle].hook = addMessageHook(handle, onMessage);
}

void disconnectWindow(GLFWwindow* window) {
  const HWND handle = glfwGetWin32Window(window);
  if (const auto found = connectedWindows().find(handle); found != connectedWindows().end()) {
    KillTimer(handle, kTimerId);
    removeMessageHook(handle, found->second.hook);
    connectedWindows().erase(found);
  }
}

bool glfwHeldByUser(GLFWwindow* window) {
  const auto found = connectedWindows().find(glfwGetWin32Window(window));
  return found != connectedWindows().end() && found->second.moving;
}

std::optional<float> glfwWindowScale(GLFWwindow* window) {
  if (dpiFunctions().dpiForWindow == nullptr) {
    return std::nullopt;
  }
  const UINT dpi = dpiFunctions().dpiForWindow(glfwGetWin32Window(window));
  return dpi > 0 ? std::optional{static_cast<float>(dpi) / USER_DEFAULT_SCREEN_DPI} : std::nullopt;
}

void* glfwAddTrackingTimer(double interval, std::function<void()> tick) {
  trackingTimer() = std::make_shared<TrackingTimer>(
      TrackingTimer{.milliseconds = static_cast<UINT>(std::lround(interval * 1000.0)), .tick = std::move(tick)});
  return trackingTimer().get();
}

void glfwRemoveTrackingTimer(void* timer) {
  if (timer != nullptr && trackingTimer().get() == timer) {
    trackingTimer() = nullptr;  // running timers of windows stop with their loops
  }
}

}  // namespace plum::detail
