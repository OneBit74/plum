// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>

namespace plum {

/// Whether IUrlOpener opens `url`: an http, https or mailto address in plain ASCII, without
/// spaces, quotes or control characters (write others percent-encoded). Everything else could
/// start programs or open files when the address comes from someone else's text.
[[nodiscard]] constexpr bool isOpenableUrl(std::string_view url) {
  constexpr std::size_t kLongest = 8192;
  if (url.size() > kLongest || !std::ranges::all_of(url, [](char c) {
        return c > ' ' && c < '\x7F' && c != '"' && c != '\'' && c != '<' && c != '>' && c != '\\' && c != '`';
      })) {
    return false;
  }
  constexpr std::array<std::string_view, 3> kStarts{"http://", "https://", "mailto:"};
  return std::ranges::any_of(kStarts, [url](std::string_view start) {
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; };
    return url.size() > start.size() && std::ranges::equal(url.substr(0, start.size()), start, {}, lower);
  });
}

/// Opens addresses in the user's browser or mail program (a new tab on the web). For the UI
/// thread only.
class IUrlOpener {
 public:
  virtual ~IUrlOpener() = default;

  /// Hands `url` to the system. False: it is not one of isOpenableUrl(), or the system has
  /// nothing to open it with, as far as is known at once. On the web call it soon after a click
  /// or key: browsers block pages that open tabs by themselves.
  virtual bool open(std::string_view url) = 0;
};

}  // namespace plum
