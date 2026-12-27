// SPDX-License-Identifier: MPL-2.0
// Internal: comparing texts without regard to the case of ASCII letters (typed searches,
// filters, file extensions). Also used by plum/dev.
#pragma once

#include <algorithm>
#include <string>
#include <string_view>

namespace plum::detail {

[[nodiscard]] constexpr char lowerAscii(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

/// `text` with its ASCII letters in lower case; other bytes (UTF-8) stay.
[[nodiscard]] inline std::string lowerAscii(std::string text) {
  for (char& c : text) {
    c = lowerAscii(c);
  }
  return text;
}

/// Whether `text` starts with `lower` (ASCII letters in lower case), whatever the case of its own.
[[nodiscard]] constexpr bool startsWithLower(std::string_view text, std::string_view lower) {
  return text.size() >= lower.size() &&
         std::ranges::equal(text.substr(0, lower.size()), lower, {}, [](char c) { return lowerAscii(c); });
}

}  // namespace plum::detail
