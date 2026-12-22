// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "plum/platform/input.hpp"
#include "plum/platform/window.hpp"

struct GLFWwindow;

// Input methods, which GLFW leaves out: one implementation per platform
// (text_input_<platform>.cpp) behind the functions at the end.

namespace plum::detail {

/// Calls `use` for every code point of UTF-16 text; surrogates without their other half
/// become U+FFFD.
template <typename F>
void eachCodepoint(std::u16string_view text, const F& use) {
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char32_t unit = text[i];
    const bool high = unit >= 0xD800 && unit <= 0xDBFF;
    if (high && i + 1 < text.size() && text[i + 1] >= 0xDC00 && text[i + 1] <= 0xDFFF) {
      use(0x10000 + ((unit - 0xD800) << 10U) + (static_cast<char32_t>(text[i + 1]) - 0xDC00));
      ++i;
    } else {
      use(unit >= 0xD800 && unit <= 0xDFFF ? char32_t{0xFFFD} : unit);
    }
  }
}

inline void appendUtf8(std::string& out, char32_t c) {
  const auto byte = [&out](char32_t value) { out += static_cast<char>(static_cast<unsigned char>(value)); };
  if (c < 0x80) {
    byte(c);
  } else if (c < 0x800) {
    byte(0xC0 | (c >> 6U));
    byte(0x80 | (c & 0x3FU));
  } else if (c < 0x10000) {
    byte(0xE0 | (c >> 12U));
    byte(0x80 | ((c >> 6U) & 0x3FU));
    byte(0x80 | (c & 0x3FU));
  } else {
    byte(0xF0 | (c >> 18U));
    byte(0x80 | ((c >> 12U) & 0x3FU));
    byte(0x80 | ((c >> 6U) & 0x3FU));
    byte(0x80 | (c & 0x3FU));
  }
}

/// What systems tell about a composition (UTF-16, the caret in its units) as an event.
inline CompositionEvent compositionEvent(std::u16string_view text, std::size_t caret) {
  caret = std::min(caret, text.size());
  if (caret > 0 && caret < text.size() && text[caret] >= 0xDC00 && text[caret] <= 0xDFFF) {
    --caret;  // between the halves of a surrogate pair
  }
  CompositionEvent event;
  const auto append = [&event](char32_t c) { appendUtf8(event.text, c); };
  eachCodepoint(text.substr(0, caret), append);
  event.caret = event.text.size();
  eachCodepoint(text.substr(caret), append);
  return event;
}

/// The input method used the key presses among the events from `since` on: they are taken
/// out. `passedOn`: it left them to the program after all (an arrow that also accepted the
/// text): they go behind the text it produced.
inline void settleKeyPresses(std::vector<InputEvent>& events, std::size_t since, bool passedOn) {
  std::vector<InputEvent> presses;
  const auto first = events.begin() + static_cast<std::ptrdiff_t>(std::min(since, events.size()));
  const auto kept = std::remove_if(first, events.end(), [&presses](const InputEvent& event) {
    const auto* key = std::get_if<KeyEvent>(&event);
    if (key == nullptr || key->action == KeyAction::Release) {
      return false;
    }
    presses.emplace_back(*key);
    return true;
  });
  events.erase(kept, events.end());
  if (passedOn) {
    std::ranges::copy(presses, std::back_inserter(events));
  }
}

/// Before glfwInit(): what has to see the system's events before GLFW does (web).
void prepareTextInput();
/// Reports the window's compositions and what they become into `events` (which GLFW's
/// callbacks fill too); disconnect before the window or `events` go.
void connectTextInput(GLFWwindow* window, std::vector<InputEvent>* events);
void disconnectTextInput(GLFWwindow* window);
/// See IWindow::setTextInput(); `area` in window coordinates.
void setTextInput(GLFWwindow* window, const std::optional<TextInputArea>& area);
/// See IWindow::cancelComposition().
void cancelComposition(GLFWwindow* window);

}  // namespace plum::detail
