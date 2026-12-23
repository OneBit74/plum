// SPDX-License-Identifier: MPL-2.0
#pragma once

// The system's menu bar (macOS) for UiSystem tests: keeps what it is sent, and the test
// chooses in it. Edit commands are key presses there: give the window those instead.

#include <span>
#include <utility>
#include <vector>

#include "plum/platform/menu.hpp"

namespace plum::testing_support {

class FakeSystemMenu final : public plum::ISystemMenu {
 public:
  [[nodiscard]] bool available() const override { return isAvailable; }
  void setMenus(const std::vector<plum::MenuItem>& shown) override {
    menus = shown;
    ++sent;
  }
  [[nodiscard]] std::vector<std::vector<int>> takeChoices() override { return std::exchange(choices, {}); }
  void setWindowShortcuts(std::span<const plum::Shortcut> shortcuts) override {
    windowShortcuts.assign(shortcuts.begin(), shortcuts.end());
  }

  bool isAvailable{true};
  std::vector<plum::MenuItem> menus;
  int sent{0};
  std::vector<std::vector<int>> choices;
  std::vector<plum::Shortcut> windowShortcuts;
};

}  // namespace plum::testing_support
