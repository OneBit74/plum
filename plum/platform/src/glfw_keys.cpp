// SPDX-License-Identifier: MPL-2.0
#include "glfw_keys.hpp"

#include <GLFW/glfw3.h>

#include "plum/platform/key_layout.hpp"

namespace plum::detail {
namespace {

#if !defined(__EMSCRIPTEN__)
// The one character of a key's name, 0 when it has none or a longer one.
char32_t characterOf(const char* name) {
  if (name == nullptr) {
    return 0;
  }
  // Only ASCII matters (keyOfCharacter()): anything else is a character no Key is named after.
  const auto first = static_cast<unsigned char>(name[0]);
  return first < 0x80 && first != 0 && name[1] == 0 ? static_cast<char32_t>(first) : 0;
}

char32_t characterAt(Key place) {
  for (int key = GLFW_KEY_APOSTROPHE; key <= GLFW_KEY_GRAVE_ACCENT; ++key) {
    if (keyFromGlfw(key) == place) {
      return characterOf(glfwGetKeyName(key, 0));
    }
  }
  return 0;
}
#endif

}  // namespace

Key keyFromGlfw(int glfwKey) {
  if (glfwKey >= GLFW_KEY_A && glfwKey <= GLFW_KEY_Z) {
    return static_cast<Key>(static_cast<int>(Key::A) + (glfwKey - GLFW_KEY_A));
  }
  if (glfwKey >= GLFW_KEY_0 && glfwKey <= GLFW_KEY_9) {
    return static_cast<Key>(static_cast<int>(Key::Num0) + (glfwKey - GLFW_KEY_0));
  }
  if (glfwKey >= GLFW_KEY_F1 && glfwKey <= GLFW_KEY_F12) {
    return static_cast<Key>(static_cast<int>(Key::F1) + (glfwKey - GLFW_KEY_F1));
  }
  switch (glfwKey) {
    case GLFW_KEY_SPACE: return Key::Space;
    case GLFW_KEY_ENTER:
    case GLFW_KEY_KP_ENTER: return Key::Enter;
    case GLFW_KEY_TAB: return Key::Tab;
    case GLFW_KEY_BACKSPACE: return Key::Backspace;
    case GLFW_KEY_DELETE: return Key::Delete;
    case GLFW_KEY_ESCAPE: return Key::Escape;
    case GLFW_KEY_MENU: return Key::Menu;
    case GLFW_KEY_INSERT: return Key::Insert;
    case GLFW_KEY_LEFT: return Key::Left;
    case GLFW_KEY_RIGHT: return Key::Right;
    case GLFW_KEY_UP: return Key::Up;
    case GLFW_KEY_DOWN: return Key::Down;
    case GLFW_KEY_HOME: return Key::Home;
    case GLFW_KEY_END: return Key::End;
    case GLFW_KEY_PAGE_UP: return Key::PageUp;
    case GLFW_KEY_PAGE_DOWN: return Key::PageDown;
    case GLFW_KEY_LEFT_SHIFT: return Key::LeftShift;
    case GLFW_KEY_RIGHT_SHIFT: return Key::RightShift;
    case GLFW_KEY_LEFT_CONTROL: return Key::LeftControl;
    case GLFW_KEY_RIGHT_CONTROL: return Key::RightControl;
    case GLFW_KEY_LEFT_ALT: return Key::LeftAlt;
    case GLFW_KEY_RIGHT_ALT: return Key::RightAlt;
    case GLFW_KEY_LEFT_SUPER: return Key::LeftSuper;
    case GLFW_KEY_RIGHT_SUPER: return Key::RightSuper;
    case GLFW_KEY_COMMA:
      return Key::Comma;
    case GLFW_KEY_PERIOD:
      return Key::Period;
    case GLFW_KEY_SLASH:
      return Key::Slash;
    case GLFW_KEY_SEMICOLON:
      return Key::Semicolon;
    case GLFW_KEY_APOSTROPHE:
      return Key::Apostrophe;
    case GLFW_KEY_MINUS:
      return Key::Minus;
    case GLFW_KEY_EQUAL:
      return Key::Equal;
    case GLFW_KEY_LEFT_BRACKET:
      return Key::LeftBracket;
    case GLFW_KEY_RIGHT_BRACKET:
      return Key::RightBracket;
    case GLFW_KEY_BACKSLASH:
      return Key::Backslash;
    case GLFW_KEY_GRAVE_ACCENT:
      return Key::GraveAccent;
    default: return Key::Unknown;
  }
}

#if !defined(__EMSCRIPTEN__)
Key keyTyped(Key place, int glfwKey, int scancode) {
  if (isCharacterKey(place)) {
    return KeyLayout::of(characterAt).keyAt(place);
  }
  // The key beside the left Shift, which a US keyboard does not have.
  const bool extra = glfwKey == GLFW_KEY_WORLD_1 || glfwKey == GLFW_KEY_WORLD_2;
  return extra ? keyOfCharacter(characterOf(glfwGetKeyName(GLFW_KEY_UNKNOWN, scancode))) : place;
}
#endif

KeyModifiers modifiersFromGlfw(int glfwMods) {
  return {.shift = (glfwMods & GLFW_MOD_SHIFT) != 0,
          .control = (glfwMods & GLFW_MOD_CONTROL) != 0,
          .alt = (glfwMods & GLFW_MOD_ALT) != 0,
          .super = (glfwMods & GLFW_MOD_SUPER) != 0};
}

}  // namespace plum::detail
