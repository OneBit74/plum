// SPDX-License-Identifier: MIT-0
#include "find.hpp"

#include <algorithm>
#include <iterator>
#include <utility>

#include "lessons.hpp"

namespace tutorial {
namespace {

// Only A to Z, so that every byte stays where it is.
std::string inSmallLetters(std::string_view text) {
  std::string small{text};
  std::ranges::transform(small, small.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
  return small;
}

}  // namespace

const std::string& blockText(const Block& block) {
  return block.kind == BlockKind::Code || block.kind == BlockKind::Example ? block.code : block.text.text;
}

LessonTexts::LessonTexts() {
  for (const Lesson& lesson : lessons()) {
    std::vector<std::string>& texts = texts_.emplace_back();
    for (const Block& block : parseLesson(lesson.markdown).blocks) {
      texts.push_back(inSmallLetters(blockText(block)));
    }
  }
}

std::vector<Match> LessonTexts::find(std::string_view words) const {
  std::vector<Match> found;
  if (words.empty()) {
    return found;
  }
  const std::string wanted = inSmallLetters(words);
  for (std::size_t lesson = 0; lesson < texts_.size(); ++lesson) {
    for (std::size_t block = 0; block < texts_[lesson].size(); ++block) {
      const std::string& text = texts_[lesson][block];
      for (std::size_t at = text.find(wanted); at != std::string::npos; at = text.find(wanted, at + wanted.size())) {
        found.push_back({.lesson = static_cast<int>(lesson), .block = static_cast<int>(block), .begin = static_cast<std::uint32_t>(at), .end = static_cast<std::uint32_t>(at + wanted.size())});
      }
    }
  }
  return found;
}

std::optional<int> nearestMatch(std::span<const Match> matches, const Match& from, bool backwards) {
  if (matches.empty()) {
    return std::nullopt;
  }
  const auto count = static_cast<int>(matches.size());
  const auto behind = static_cast<int>(std::ranges::lower_bound(matches, from) - matches.begin());
  return backwards ? (behind + count - 1) % count : behind % count;
}

std::span<const Match> matchesIn(std::span<const Match> matches, int lesson, std::optional<int> block) {
  const auto place = [&](const Match& match) { return std::pair{match.lesson, block ? match.block : 0}; };
  const auto [first, last] = std::ranges::equal_range(matches, std::pair{lesson, block.value_or(0)}, {}, place);
  return {first, last};
}

}  // namespace tutorial
