// SPDX-License-Identifier: MPL-2.0
// Linux: AccessKit's adapter speaks AT-SPI over D-Bus, from a thread of its own that calls
// all handlers. It becomes active when the desktop says that an assistive technology runs
// (org.a11y.Status) and inactive again. Without a session bus it stays inactive.
#include <memory>
#include <string>
#include <utility>

#include <accesskit.h>
#include <glm/glm.hpp>

#include "accesskit_window.hpp"
#include "plum/accessibility/accessibility_component.hpp"

namespace plum {
namespace {

class UnixAccessibility final : public detail::AccessKitWindow {
 public:
  INJECT(UnixAccessibility(IWindow* window, WindowConfig* config)) : UnixAccessibility(window, config->title) {}
  UnixAccessibility(IWindow* window, std::string title)
      : AccessKitWindow(window, std::move(title)),
        adapter_(accesskit_unix_adapter_new(&activate, handlerData(), &act, handlerData(), &deactivate, handlerData())) {}
  ~UnixAccessibility() override { accesskit_unix_adapter_free(adapter_); }
  UnixAccessibility(const UnixAccessibility&) = delete;
  UnixAccessibility& operator=(const UnixAccessibility&) = delete;
  UnixAccessibility(UnixAccessibility&&) = delete;
  UnixAccessibility& operator=(UnixAccessibility&&) = delete;

  [[nodiscard]] std::unique_ptr<IAccessibility> forWindow(IWindow& other, const std::string& title) override {
    return std::make_unique<UnixAccessibility>(&other, title);
  }

 private:
  static accesskit_rect rect(glm::vec2 low, glm::vec2 high) { return {low.x, low.y, high.x, high.y}; }

  // Both are kept by the adapter while it is inactive.
  void tellWindowState() override {
    // Physical pixels, in the X server's coordinates. The title bar is as wide as the frame;
    // how thick the frame is below the content is not known.
    const FramebufferSize size = host().framebufferSize();
    const glm::vec2 low = host().screenPosition();
    const ScreenRect content{.position = low, .size = {size.width, size.height}};
    const ScreenRect title = host().titleBar();
    if (content != content_ || title != title_) {
      content_ = content;
      title_ = title;
      const glm::vec2 high = content.position + content.size;
      accesskit_unix_adapter_set_root_window_bounds(
          adapter_, rect(glm::min(low, title.position), glm::max(high, title.position + title.size)), rect(low, high));
    }
    if (const bool focused = host().isFocused(); focused != focused_) {
      focused_ = focused;
      accesskit_unix_adapter_update_window_focus_state(adapter_, focused);
    }
  }
  void push(accesskit_tree_update_factory make, void* data) override {
    accesskit_unix_adapter_update_if_active(adapter_, make, data);
  }

  accesskit_unix_adapter* adapter_;
  // As told.
  ScreenRect content_;
  ScreenRect title_;
  bool focused_{false};
};

}  // namespace

fruit::Component<fruit::Required<IWindow, WindowConfig>, IAccessibility> getAccessibilityComponent() {
  return fruit::createComponent().bind<IAccessibility, UnixAccessibility>();
}

}  // namespace plum
