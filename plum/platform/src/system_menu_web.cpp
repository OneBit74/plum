// SPDX-License-Identifier: MPL-2.0
// Browsers: a page has no menu bar of the system's, but its menus' shortcuts are to be the
// page's alone: Ctrl+S is not to save the page as well.
#include "system_menu.hpp"

#include <array>
#include <cstddef>
#include <vector>

#include <emscripten/emscripten.h>

// clang-format off: it takes the script for C++ and breaks it (=== becomes == =)
// Combinations: a DOM keyCode * 16 + shift, control, alt, meta as bits. The listener only keeps
// the browser from acting on them: GLFW's gets the key as well.
EM_JS(void, plum_menu_shortcuts, (const int* combinations, int count), {
  if (!Module['plumMenuShortcuts']) {
    window.addEventListener('keydown', (event) => {
      const held = (event.shiftKey ? 1 : 0) + (event.ctrlKey ? 2 : 0) + (event.altKey ? 4 : 0) + (event.metaKey ? 8 : 0);
      if (Module['plumMenuShortcuts'].has(event.keyCode * 16 + held)) {
        event.preventDefault();
      }
    }, true);
  }
  Module['plumMenuShortcuts'] = new Set(HEAP32.subarray(combinations >> 2, (combinations >> 2) + count));
});
// clang-format on

namespace plum::detail {
namespace {

// The DOM keyCodes of a key (browsers differ for some; 0: none).
std::array<int, 2> domKeyCodes(Key key) {
  const auto from = [key](Key first, int code) {
    return std::array<int, 2>{code + (static_cast<int>(key) - static_cast<int>(first)), 0};
  };
  if (key >= Key::A && key <= Key::Z) {
    return from(Key::A, 65);
  }
  if (key >= Key::Num0 && key <= Key::Num9) {
    return from(Key::Num0, 48);
  }
  if (key >= Key::F1 && key <= Key::F12) {
    return from(Key::F1, 112);
  }
  switch (key) {
    case Key::Space:
      return {32, 0};
    case Key::Enter:
      return {13, 0};
    case Key::Backspace:
      return {8, 0};
    case Key::Delete:
      return {46, 0};
    case Key::Insert:
      return {45, 0};
    case Key::Left:
      return {37, 0};
    case Key::Up:
      return {38, 0};
    case Key::Right:
      return {39, 0};
    case Key::Down:
      return {40, 0};
    case Key::Home:
      return {36, 0};
    case Key::End:
      return {35, 0};
    case Key::PageUp:
      return {33, 0};
    case Key::PageDown:
      return {34, 0};
    case Key::Comma:
      return {188, 0};
    case Key::Period:
      return {190, 0};
    case Key::Slash:
      return {191, 0};
    case Key::Semicolon:
      return {186, 59};
    case Key::Apostrophe:
      return {222, 0};
    case Key::Minus:
      return {189, 173};
    case Key::Equal:
      return {187, 61};
    case Key::LeftBracket:
      return {219, 0};
    case Key::RightBracket:
      return {221, 0};
    case Key::Backslash:
      return {220, 0};
    case Key::GraveAccent:
      return {192, 0};
    default:
      return {0, 0};
  }
}

class WebMenu final : public ISystemMenu {
 public:
  [[nodiscard]] bool available() const override { return false; }
  void setMenus(const std::vector<MenuItem>& /*menus*/) override {}
  [[nodiscard]] std::vector<std::vector<int>> takeChoices() override { return {}; }

  void setWindowShortcuts(std::span<const Shortcut> shortcuts) override {
    std::vector<int> combinations;
    for (const Shortcut& shortcut : shortcuts) {
      const KeyModifiers held = keyOf(shortcut, hostShortcutStyle()).modifiers;
      const int bits = (held.shift ? 1 : 0) + (held.control ? 2 : 0) + (held.alt ? 4 : 0) + (held.super ? 8 : 0);
      for (const int code : domKeyCodes(shortcut.key)) {
        if (code != 0) {
          combinations.push_back((code * 16) + bits);
        }
      }
    }
    plum_menu_shortcuts(combinations.data(), static_cast<int>(combinations.size()));
  }
};

}  // namespace

// NOLINTNEXTLINE(performance-unnecessary-value-param): other systems keep it
std::unique_ptr<ISystemMenu> makeSystemMenu(std::function<void()> /*chosen*/) { return std::make_unique<WebMenu>(); }

}  // namespace plum::detail
