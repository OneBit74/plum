// SPDX-License-Identifier: MPL-2.0
// Windows: AccessKit's plain adapter (UI Automation), fed from the window's messages by a
// hook. Its subclassing adapter would do that itself, but aborts the process when the window
// is visible already, as GLFW's is, and must be taken off in the reverse order of others that
// replace the window's procedure; the hooks of win32_window.hpp may go in any order.
//
// The window's thread connects readers (WM_GETOBJECT); what they ask for arrives on any.
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "win32_window.hpp"

#include <accesskit.h>

#include "accesskit_window.hpp"
#include "plum/accessibility/accessibility_component.hpp"

namespace plum {
namespace {

class Win32Accessibility final : public detail::AccessKitWindow {
 public:
  INJECT(Win32Accessibility(IWindow* window, WindowConfig* config)) : Win32Accessibility(window, config->title) {}
  Win32Accessibility(IWindow* window, std::string title)
      : AccessKitWindow(window, std::move(title)), window_(static_cast<HWND>(window->nativeHandle().window)) {
    if (window_ == nullptr) {
      return;
    }
    adapter_ = accesskit_windows_adapter_new(window_, GetFocus() == window_, &act, handlerData());
    hook_ = detail::addMessageHook(window_, [this](HWND, UINT message, WPARAM wParam, LPARAM& lParam) {
      return onMessage(message, wParam, lParam);
    });
  }
  ~Win32Accessibility() override {
    if (adapter_ != nullptr) {
      detail::removeMessageHook(window_, hook_);
      accesskit_windows_adapter_free(adapter_);
    }
  }
  Win32Accessibility(const Win32Accessibility&) = delete;
  Win32Accessibility& operator=(const Win32Accessibility&) = delete;
  Win32Accessibility(Win32Accessibility&&) = delete;
  Win32Accessibility& operator=(Win32Accessibility&&) = delete;

  [[nodiscard]] std::unique_ptr<IAccessibility> forWindow(IWindow& other, const std::string& title) override {
    return std::make_unique<Win32Accessibility>(&other, title);
  }

 private:
  // Readers may ask the window (WM_GETOBJECT) while they are told: nothing may be in use then.
  static void raise(accesskit_windows_queued_events* events) {
    if (events != nullptr) {
      accesskit_windows_queued_events_raise(events);
    }
  }
  std::optional<LRESULT> onMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
      case WM_GETOBJECT: {
        const accesskit_opt_lresult result =
            accesskit_windows_adapter_handle_wm_getobject(adapter_, wParam, lParam, &activate, handlerData());
        return result.has_value ? std::optional{result.value} : std::nullopt;
      }
      // Menus and the system's loop for moving take the keys without taking the focus.
      case WM_SETFOCUS:
      case WM_EXITMENULOOP:
      case WM_EXITSIZEMOVE:
        raise(accesskit_windows_adapter_update_window_focus_state(adapter_, GetFocus() == window_));
        break;
      case WM_KILLFOCUS:
      case WM_ENTERMENULOOP:
      case WM_ENTERSIZEMOVE:
        raise(accesskit_windows_adapter_update_window_focus_state(adapter_, false));
        break;
      default:
        break;
    }
    return std::nullopt;
  }
  void push(accesskit_tree_update_factory make, void* data) override {
    raise(accesskit_windows_adapter_update_if_active(adapter_, make, data));
  }

  HWND window_;
  accesskit_windows_adapter* adapter_{nullptr};
  detail::MessageHookId hook_{0};
};

}  // namespace

fruit::Component<fruit::Required<IWindow, WindowConfig>, IAccessibility> getAccessibilityComponent() {
  return fruit::createComponent().bind<IAccessibility, Win32Accessibility>();
}

}  // namespace plum
