// SPDX-License-Identifier: MPL-2.0
// Windows and Linux: no menu bar outside the program's windows.
#include "system_menu.hpp"

namespace plum::detail {
namespace {

class NoSystemMenu final : public ISystemMenu {
 public:
  [[nodiscard]] bool available() const override { return false; }
  void setMenus(const std::vector<MenuItem>& /*menus*/) override {}
  [[nodiscard]] std::vector<std::vector<int>> takeChoices() override { return {}; }
};

}  // namespace

// NOLINTNEXTLINE(performance-unnecessary-value-param): other systems keep it
std::unique_ptr<ISystemMenu> makeSystemMenu(std::function<void()> /*chosen*/) { return std::make_unique<NoSystemMenu>(); }

}  // namespace plum::detail
