// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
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

/// A part of UTF-16 text: [start, end).
struct Utf16Range {
  std::size_t start{};
  std::size_t end{};
};

/// What systems tell about a composition (UTF-16; the caret and the clause being converted in
/// its units) as an event.
inline CompositionEvent compositionEvent(std::u16string_view text, std::size_t caret, Utf16Range clause = {}) {
  CompositionEvent event;
  // The UTF-8 offset; between the halves of a surrogate pair: before it.
  const auto offset = [&text](std::size_t at) {
    at = std::min(at, text.size());
    if (at > 0 && at < text.size() && text[at] >= 0xDC00 && text[at] <= 0xDFFF) {
      --at;
    }
    std::string before;
    eachCodepoint(text.substr(0, at), [&before](char32_t c) { appendUtf8(before, c); });
    return before.size();
  };
  eachCodepoint(text, [&event](char32_t c) { appendUtf8(event.text, c); });
  event.caret = offset(caret);
  if (clause.start < clause.end) {
    event.clauseStart = offset(clause.start);
    event.clauseEnd = offset(clause.end);
  }
  return event;
}

/// The clause being converted from the attributes Windows gives per UTF-16 unit
/// (GCS_COMPATTR): the first run of ATTR_TARGET_CONVERTED or ATTR_TARGET_NOTCONVERTED.
inline Utf16Range targetClause(std::string_view attributes) {
  const auto target = [](char attribute) { return attribute == 1 || attribute == 3; };
  const auto first = std::ranges::find_if(attributes, target);
  const auto last = std::find_if_not(first, attributes.end(), target);
  return {static_cast<std::size_t>(first - attributes.begin()), static_cast<std::size_t>(last - attributes.begin())};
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
#if defined(__EMSCRIPTEN__)
/// See IWindow::setPasswordInput() and setTextInputPicker().
void setPasswordInput(const std::optional<TextInputArea>& area);
void setTextInputPicker(const std::weak_ptr<const TextInputPicker>& picker);
#endif
/// See IWindow::cancelComposition().
void cancelComposition(GLFWwindow* window);

}  // namespace plum::detail
