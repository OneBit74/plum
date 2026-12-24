// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <functional>
#include <string>
#include <string_view>

namespace plum {

/// The part of the web page's address after its `#`, so that a place in the program (a page, a
/// document) has a link, and the browser's Back and Forward go through the places visited. A
/// program that is no web page has none: there it only keeps what the program sets, so the same
/// code runs everywhere.
class IPageAddress {
 public:
  virtual ~IPageAddress() = default;

  /// The part after `#`, percent-decoded; empty without one. Anyone can make a link with
  /// anything in it: look it up among the places there are, do not use it as a path.
  [[nodiscard]] virtual std::string fragment() const = 0;
  /// The user went to another place: a new entry in the history, which Back leaves again.
  /// Nothing when the page is there already. onChange() handlers do not run.
  virtual void go(std::string_view fragment) = 0;
  /// The same without an entry in the history, e.g. for the place the program starts at.
  virtual void replace(std::string_view fragment) = 0;
  /// Called with the new fragment when the user changed it: Back, Forward, or by editing the
  /// address. Between two frames, and a frame follows. One handler; an empty one ends it.
  virtual void onChange(std::function<void(const std::string&)> changed) = 0;
};

}  // namespace plum
