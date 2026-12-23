// SPDX-License-Identifier: MPL-2.0
// macOS: AccessKit's subclassing adapter on the GLFW window's NSWindow. AppKit calls the
// handlers on the main thread while events are processed (inside pollEvents/waitEvents).
#include <memory>
#include <string>
#include <utility>

#include <accesskit.h>

#include "accesskit_window.hpp"
#include "plum/accessibility/accessibility_component.hpp"

namespace plum {
namespace {

class CocoaAccessibility final : public detail::AccessKitWindow {
 public:
  INJECT(CocoaAccessibility(IWindow* window, WindowConfig* config)) : CocoaAccessibility(window, config->title) {}
  CocoaAccessibility(IWindow* window, std::string title) : AccessKitWindow(window, std::move(title)) {
    void* nsWindow = window->nativeHandle().window;
    if (nsWindow == nullptr) {
      return;
    }
    // Lets windows report the focused element of their content view (GLFW's class; it
    // changes the class, so once for all windows).
    static const bool forwarding = [] {
      accesskit_macos_add_focus_forwarder_to_window_class("GLFWWindow");
      return true;
    }();
    (void)forwarding;
    adapter_ = accesskit_macos_subclassing_adapter_for_window(nsWindow, &activate, handlerData(), &act, handlerData());
  }
  ~CocoaAccessibility() override {
    if (adapter_ != nullptr) {
      accesskit_macos_subclassing_adapter_free(adapter_);
    }
  }
  CocoaAccessibility(const CocoaAccessibility&) = delete;
  CocoaAccessibility& operator=(const CocoaAccessibility&) = delete;
  CocoaAccessibility(CocoaAccessibility&&) = delete;
  CocoaAccessibility& operator=(CocoaAccessibility&&) = delete;

  [[nodiscard]] std::unique_ptr<IAccessibility> forWindow(IWindow& other, const std::string& title) override {
    return std::make_unique<CocoaAccessibility>(&other, title);
  }

 private:
  static void raise(accesskit_macos_queued_events* events) {
    if (events != nullptr) {
      accesskit_macos_queued_events_raise(events);
    }
  }
  void tellWindowState() override {
    if (const bool focused = host().isFocused(); focused != focused_) {
      focused_ = focused;
      raise(accesskit_macos_subclassing_adapter_update_view_focus_state(adapter_, focused));
    }
  }
  void push(accesskit_tree_update_factory make, void* data) override {
    raise(accesskit_macos_subclassing_adapter_update_if_active(adapter_, make, data));
  }

  accesskit_macos_subclassing_adapter* adapter_{nullptr};
  bool focused_{false};
};

}  // namespace

fruit::Component<fruit::Required<IWindow, WindowConfig>, IAccessibility> getAccessibilityComponent() {
  return fruit::createComponent().bind<IAccessibility, CocoaAccessibility>();
}

}  // namespace plum
