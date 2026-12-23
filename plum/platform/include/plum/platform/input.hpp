// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>

#if defined(__EMSCRIPTEN__)
#include <emscripten/em_asm.h>
#endif

namespace plum {

/// The keys the engine knows about, by the names they have on a US keyboard. In a KeyEvent
/// a key is meant either by what it types or by its place, see there. Typed characters arrive
/// separately as TextEvent, after the keyboard layout and dead keys are applied, so text
/// entry must use TextEvent, never these codes.
// clang-format off: a line per group of keys
enum class Key : std::uint8_t {
  Unknown,
  A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
  Num0, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,
  Space, Enter, Tab, Backspace, Delete, Escape, Insert,
  Left, Right, Up, Down, Home, End, PageUp, PageDown,
  F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
  LeftShift, RightShift, LeftControl, RightControl, LeftAlt, RightAlt, LeftSuper, RightSuper,
  Menu,  // the context menu key
  Comma, Period, Slash, Semicolon, Apostrophe, Minus, Equal, LeftBracket, RightBracket, Backslash, GraveAccent,
};
// clang-format on

enum class KeyAction : std::uint8_t { Press, Repeat, Release };

struct KeyModifiers {
  bool shift{false};
  bool control{false};
  bool alt{false};
  bool super{false};

  friend bool operator==(const KeyModifiers&, const KeyModifiers&) = default;
};

/// Which modifier keys editing shortcuts use. `Standard` (Windows, Linux): Ctrl+C/V/X/A/Z,
/// Ctrl+arrows by word, Home/End by line. `Mac`: Cmd+C/V/X/A/Z, Cmd+Shift+Z redo,
/// Option+arrows by word, Cmd+Left/Right to the line's start/end, Cmd+Up/Down to the
/// text's start/end, Option+Backspace by word, Cmd+Backspace to the line start.
enum class ShortcutStyle : std::uint8_t { Standard, Mac };

/// The style of the machine the program runs on: Mac on macOS, and on the web when the
/// browser runs on a Mac, iPhone or iPad; Standard elsewhere.
[[nodiscard]] inline ShortcutStyle hostShortcutStyle() {
#if defined(__APPLE__)
  return ShortcutStyle::Mac;
#elif defined(__EMSCRIPTEN__)
  static const bool mac = EM_ASM_INT({
    const nav = globalThis.navigator;
    if (!nav) return 0;
    const platform = (nav.userAgentData && nav.userAgentData.platform) || nav.platform || "";
    return /mac|iphone|ipad|ipod/i.test(platform) ? 1 : 0;
  }) != 0;
  return mac ? ShortcutStyle::Mac : ShortcutStyle::Standard;
#else
  return ShortcutStyle::Standard;
#endif
}

/// The modifier of command shortcuts (copy, paste, undo, save...): Cmd on a Mac, Ctrl
/// elsewhere. Use it for application shortcuts: `primaryModifier(mods, style) && key == S`.
[[nodiscard]] constexpr bool primaryModifier(const KeyModifiers& modifiers, ShortcutStyle style) {
  return style == ShortcutStyle::Mac ? modifiers.super : modifiers.control;
}

/// The modifier that makes arrows, Backspace and Delete act on words: Option (Alt) on a
/// Mac, Ctrl elsewhere.
[[nodiscard]] constexpr bool wordModifier(const KeyModifiers& modifiers, ShortcutStyle style) {
  return style == ShortcutStyle::Mac ? modifiers.alt : modifiers.control;
}

/// A key pressed, held or released. `key` is the key by what it types, for shortcuts: Ctrl+Z
/// is the key that types a z, wherever the layout has it (KeyLayout tells the rules; layouts
/// without Latin letters go by the place). `place` is where the key is, by the name of the key
/// there on a US keyboard, for keys used by their position: a game's W, A, S and D are Z, Q, S
/// and D on a French keyboard. The two are the same for keys that type no character.
struct KeyEvent {
  Key key{Key::Unknown};
  KeyAction action{KeyAction::Press};
  KeyModifiers modifiers{};
  Key place{Key::Unknown};  // windows and HostInput always set it; the UI takes Unknown for `key`

  friend bool operator==(const KeyEvent&, const KeyEvent&) = default;
};

/// One typed Unicode character.
struct TextEvent {
  char32_t codepoint{};

  friend bool operator==(const TextEvent&, const TextEvent&) = default;
};

/// Text an input method (Chinese, Japanese, Korean, dead keys...) is composing: it is shown
/// at the caret but not part of the text yet. Each event replaces the one before; an empty
/// text ends the composition. What the user accepts then arrives as TextEvents. Keys the
/// input method uses meanwhile (Enter, arrows...) are not reported.
struct CompositionEvent {
  std::string text;     // UTF-8
  std::size_t caret{};  // the input method's caret, a byte offset into `text`
  // The clause (a part of the text) being converted, in bytes; equal: none, or the system
  // does not tell.
  std::size_t clauseStart{};
  std::size_t clauseEnd{};

  friend bool operator==(const CompositionEvent&, const CompositionEvent&) = default;
};

/// A gamepad's buttons, by their place: A is the lower one of the four (a cross on
/// PlayStation pads, B on Nintendo's), X the left one.
enum class GamepadButton : std::uint8_t {
  A,
  B,
  X,
  Y,
  LeftBumper,
  RightBumper,
  Back,
  Start,
  Guide,
  LeftStick,  // pressed down
  RightStick,
  Up,  // the D-pad
  Right,
  Down,
  Left,
};
inline constexpr int kGamepadButtons = 15;

enum class GamepadAction : std::uint8_t { Pressed,
                                          Released,
                                          Connected,
                                          Disconnected };

/// A gamepad button went down or up, or a gamepad came or went. Sticks and triggers are state:
/// IWindow::gamepads().
struct GamepadEvent {
  int gamepad{0};  // Gamepad::id
  GamepadAction action{GamepadAction::Pressed};
  GamepadButton button{GamepadButton::A};  // of Pressed and Released

  friend bool operator==(const GamepadEvent&, const GamepadEvent&) = default;
};

using InputEvent = std::variant<KeyEvent, TextEvent, CompositionEvent, GamepadEvent>;

}  // namespace plum
