// SPDX-License-Identifier: MPL-2.0
// Builds without AccessKit, except the web's: no screen reader ever connects.
#include <cstdint>
#include <vector>

#include "plum/accessibility/accessibility_component.hpp"

namespace plum {
namespace {

class NoAccessibility final : public IAccessibility {
 public:
  INJECT(NoAccessibility()) = default;
  [[nodiscard]] bool active() const override { return false; }
  [[nodiscard]] std::uint64_t activations() const override { return 0; }
  void update(const AccessTreeUpdate&) override {}
  [[nodiscard]] std::vector<AccessActionRequest> takeActions() override { return {}; }
};

}  // namespace

fruit::Component<fruit::Required<IWindow, WindowConfig>, IAccessibility> getAccessibilityComponent() {
  return fruit::createComponent().bind<IAccessibility, NoAccessibility>();
}

}  // namespace plum
