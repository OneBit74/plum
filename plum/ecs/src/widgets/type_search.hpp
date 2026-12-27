// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal to the widgets: typing to jump to an item (dropdowns, lists, trees). Characters typed
// within a second of each other are the start of the item's text; ASCII letters count in either
// case.

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "ascii.hpp"
#include "plum/text/utf8.hpp"

namespace plum::detail {

inline constexpr double kSearchPause = 1.0;  // seconds after which typing starts a new search

/// Whether the next character typed at `now` starts a new search.
[[nodiscard]] inline bool startsSearch(const std::string& search, double lastTyped, double now) {
  return search.empty() || lastTyped < 0.0 || now - lastTyped > kSearchPause;
}

/// Adds a typed character to `search`, or starts a new one with it. Whether it is one of several:
/// the item found for the ones before may be the one for all.
inline bool typeForSearch(std::string& search, double& lastTyped, char32_t character, double now) {
  const bool first = startsSearch(search, lastTyped, now);
  if (first) {
    search.clear();
  }
  lastTyped = now;
  std::string bytes;
  appendUtf8(bytes, character);
  search += lowerAscii(std::move(bytes));
  return !first;
}

/// The first of `count` items `matches` says yes to, from the one after `current` on (`more`: from
/// `current` on; without one: from the first), going round.
template <typename Matches>
[[nodiscard]] std::optional<std::size_t> findTyped(std::size_t count, std::optional<std::size_t> current, bool more,
                                                   const Matches& matches) {
  const std::size_t first = current ? *current + (more ? 0 : 1) : 0;
  for (std::size_t n = 0; n < count; ++n) {
    if (const std::size_t i = (first + n) % count; matches(i)) {
      return i;
    }
  }
  return std::nullopt;
}

}  // namespace plum::detail
