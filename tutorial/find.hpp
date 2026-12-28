// SPDX-License-Identifier: MIT-0
#pragma once

// Finds words in all lessons, for the bar that Ctrl+F opens (Cmd+F on a Mac): the browser's own
// search sees no text in a page that a program draws.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "markdown.hpp"

namespace tutorial {

/// The bytes [begin, end) of what a block of a lesson shows (blockText()). In the order they are read.
struct Match {
  int lesson{0};
  int block{0};
  std::uint32_t begin{0};
  std::uint32_t end{0};

  friend auto operator<=>(const Match&, const Match&) = default;
};

/// The text or the code of a block; empty when it shows only something running.
[[nodiscard]] const std::string& blockText(const Block& block);

/// The lessons' texts, prepared for searching.
class LessonTexts {
 public:
  LessonTexts();
  /// Every place that has `words`, large or small letters alike (A to Z). Nothing for no words.
  [[nodiscard]] std::vector<Match> find(std::string_view words) const;

 private:
  std::vector<std::vector<std::string>> texts_;  // by lesson and block, in small letters
};

/// The index of the first match at `from` or behind it, or before it when `backwards`; goes on at
/// the other end. nullopt without matches.
[[nodiscard]] std::optional<int> nearestMatch(std::span<const Match> matches, const Match& from, bool backwards = false);

/// The matches in one block, or in a whole lesson.
[[nodiscard]] std::span<const Match> matchesIn(std::span<const Match> matches, int lesson, std::optional<int> block = {});

}  // namespace tutorial
