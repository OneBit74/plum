#pragma once

#include <cstdint>
#include <variant>

namespace engine {

/// Physical keys the engine knows about (US layout names). Typed characters arrive
/// separately as TextEvent, after the keyboard layout and dead keys are applied, so text
/// entry must use TextEvent, never these codes.
enum class Key : std::uint16_t {
  Unknown,
  A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
  Num0, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,
  Space, Enter, Tab, Backspace, Delete, Escape, Insert,
  Left, Right, Up, Down, Home, End, PageUp, PageDown,
  F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
  LeftShift, RightShift, LeftControl, RightControl, LeftAlt, RightAlt, LeftSuper, RightSuper,
};

enum class KeyAction : std::uint8_t { Press, Repeat, Release };

struct KeyModifiers {
  bool shift{false};
  bool control{false};
  bool alt{false};
  bool super{false};

  friend bool operator==(const KeyModifiers&, const KeyModifiers&) = default;
};

struct KeyEvent {
  Key key{Key::Unknown};
  KeyAction action{KeyAction::Press};
  KeyModifiers modifiers{};

  friend bool operator==(const KeyEvent&, const KeyEvent&) = default;
};

/// One typed Unicode character.
struct TextEvent {
  char32_t codepoint{};

  friend bool operator==(const TextEvent&, const TextEvent&) = default;
};

using InputEvent = std::variant<KeyEvent, TextEvent>;

}  // namespace engine
