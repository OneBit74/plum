// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>

#include "plum/platform/input.hpp"

namespace plum {

/// Whether the key types a character: what it is depends on the keyboard layout.
[[nodiscard]] constexpr bool isCharacterKey(Key key) {
  return (key >= Key::A && key <= Key::Num9) || (key >= Key::Comma && key <= Key::GraveAccent);
}
[[nodiscard]] constexpr bool isLetterKey(Key key) { return key >= Key::A && key <= Key::Z; }
[[nodiscard]] constexpr bool isDigitKey(Key key) { return key >= Key::Num0 && key <= Key::Num9; }

/// The key named after a character (`z` and `Z`: Key::Z); Unknown when none is.
[[nodiscard]] constexpr Key keyOfCharacter(char32_t character) {
  const auto from = [character](Key first, char32_t start) {
    return static_cast<Key>(static_cast<char32_t>(first) + (character - start));
  };
  if (character >= U'a' && character <= U'z') {
    return from(Key::A, U'a');
  }
  if (character >= U'A' && character <= U'Z') {
    return from(Key::A, U'A');
  }
  if (character >= U'0' && character <= U'9') {
    return from(Key::Num0, U'0');
  }
  switch (character) {
    case U',':
      return Key::Comma;
    case U'.':
      return Key::Period;
    case U'/':
      return Key::Slash;
    case U';':
      return Key::Semicolon;
    case U'\'':
      return Key::Apostrophe;
    case U'-':
      return Key::Minus;
    case U'=':
      return Key::Equal;
    case U'[':
      return Key::LeftBracket;
    case U']':
      return Key::RightBracket;
    case U'\\':
      return Key::Backslash;
    case U'`':
      return Key::GraveAccent;
    default:
      return Key::Unknown;
  }
}

/// What the keys of a keyboard are by the characters they type, for KeyEvent::key: on a
/// German one the key at Key::Y's place is Key::Z. The window system asks for it; a program
/// that feeds HostInput can do the same. The rules:
///
/// - A key that types a letter, digit or sign of `Key` without Shift is that key.
/// - The digit row keeps its digits (a French one types signs there without Shift).
/// - Another key keeps the name of its place (a German `ö` is Semicolon), unless a key
///   elsewhere has that name: then it is Unknown.
/// - A layout without Latin letters (Russian, Greek) leaves every key as its place.
class KeyLayout {
 public:
  /// `characterAt(place)`: the character the key at `place` types without Shift (char32_t; 0:
  /// none), asked for every character key.
  template <typename CharacterAt>
  [[nodiscard]] static KeyLayout of(const CharacterAt& characterAt) {
    KeyLayout layout;
    std::array<Key, kKeys> typed{};
    int letters = 0;
    eachPlace([&](Key place, Key& /*key*/) {
      const Key key = keyOfCharacter(characterAt(place));
      typed[at(place)] = isDigitKey(place) && !isDigitKey(key) ? place : key;
      letters += isLetterKey(key) ? 1 : 0;
    },
              layout);
    constexpr int kLatinLetters = 13;  // half of them: Greek and Hebrew layouts type a few signs
    if (letters < kLatinLetters) {
      return layout;
    }
    eachPlace([&](Key place, Key& key) {
      key = typed[at(place)];
      if (key == Key::Unknown && !std::ranges::contains(typed, place)) {
        key = place;
      }
    },
              layout);
    return layout;
  }

  /// The key at `place`; places that type no character are themselves.
  [[nodiscard]] Key keyAt(Key place) const { return isCharacterKey(place) ? keys_[at(place)] : place; }

  /// A US keyboard: every key is its place.
  KeyLayout() {
    eachPlace([](Key place, Key& key) { key = place; }, *this);
  }

 private:
  static constexpr std::size_t kKeys = static_cast<std::size_t>(Key::GraveAccent) + 1;
  [[nodiscard]] static constexpr std::size_t at(Key key) { return static_cast<std::size_t>(key); }

  template <typename Visit>
  static void eachPlace(const Visit& visit, KeyLayout& layout) {
    for (std::size_t i = 0; i < kKeys; ++i) {
      if (isCharacterKey(static_cast<Key>(i))) {
        visit(static_cast<Key>(i), layout.keys_[i]);
      }
    }
  }

  std::array<Key, kKeys> keys_{};
};

namespace detail {

/// The same from what a browser tells about one key press, which knows no whole layout:
/// `typed`, the character of KeyboardEvent.key (0: none), `plain` when neither Shift nor Alt
/// changed it, `place` from KeyboardEvent.code, and `legacy` from KeyboardEvent.keyCode, which
/// is a letter of the US layout on keyboards without Latin ones.
[[nodiscard]] constexpr Key keyFromBrowser(Key place, Key legacy, char32_t typed, bool plain) {
  const Key key = keyOfCharacter(typed);
  if (isLetterKey(key)) {
    return key;
  }
  if (isDigitKey(place) || !isCharacterKey(place)) {
    return place;
  }
  if (plain && key != Key::Unknown) {
    return isLetterKey(place) && isLetterKey(legacy) ? legacy : key;
  }
  return place;
}

}  // namespace detail
}  // namespace plum
