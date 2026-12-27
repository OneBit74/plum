// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

namespace plum {

/// The words of a language that is written without spaces between them (Thai, Lao, Khmer,
/// Burmese), for breaking lines between words and moving by them. PLUM has lists for these four
/// (CMake targets Plum::words_thai and so on); tools/words/word_list.py makes one from any text
/// file. It is read where it is, never unpacked: it takes as much memory as the file has bytes.
class WordList {
 public:
  /// `file`: the contents of a .words file. Throws std::runtime_error when it is something else.
  explicit WordList(std::vector<unsigned char> file);

  /// How many characters the words have that `text` starts with, short ones first, into `lengths`
  /// (after what it has).
  void lengthsAt(std::u32string_view text, std::vector<std::uint8_t>& lengths) const;

  [[nodiscard]] std::size_t bytes() const { return file_.size(); }

 private:
  static constexpr std::uint8_t kNoLetter = 0xFF;

  std::vector<unsigned char> file_;
  std::size_t states_{};  // where they start in the file
  std::size_t root_{};    // counted from there
  char32_t first_{};      // the letter numbers_ starts with
  std::vector<std::uint8_t> numbers_;  // of the letters, in the order of Unicode
};

/// Lists of any languages; several of one language count as one.
using WordLists = std::vector<std::shared_ptr<const WordList>>;

/// Where a word starts right behind another in the stretches of `text` (UTF-8) that are written
/// without spaces: byte offsets, in order. Each stretch is cut into the fewest words of `lists`,
/// with as little left over as possible. What no list has stays in one piece, and no letter is
/// parted from its marks. Empty without lists and for text in other scripts.
[[nodiscard]] std::vector<std::size_t> wordStartsWithin(std::string_view text, const WordLists& lists);

namespace detail {
/// The same for decoded text: indices of characters.
[[nodiscard]] std::vector<std::size_t> wordStartsWithin(std::u32string_view text, const WordLists& lists);
/// Whether a character is one of a script that is written without spaces between words.
[[nodiscard]] bool hasNoSpaces(char32_t c);
/// Whether a character takes the one behind it below itself, so that nothing comes between them
/// (Khmer's coeng, Burmese's virama). Unicode's character boundaries have a break there.
[[nodiscard]] constexpr bool stacksNext(char32_t c) { return c == 0x17D2 || c == 0x1039; }
}  // namespace detail

}  // namespace plum
