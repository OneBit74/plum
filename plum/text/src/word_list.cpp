// SPDX-License-Identifier: MPL-2.0
// Words in text that has no spaces between them, found with a dictionary.
#include "plum/text/word_list.hpp"

#include <algorithm>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

#include "plum/core/profiling.hpp"
#include "plum/text/utf8.hpp"
#include "shaper.hpp"

namespace plum {
namespace {

constexpr std::string_view kMagic = "PLUMWRD1";
constexpr std::size_t kLetters = kMagic.size() + 4 + 2;  // where they are in the file
constexpr std::uint8_t kEnds = 0x80;
constexpr std::uint8_t kLastEdge = 0x40;
constexpr std::uint8_t kLetterBits = 0x3F;  // all of them set: the number is in the next byte

// The scripts written without spaces between words. Their digits and signs that stand alone are
// not among them: Unicode's rules know how lines break there.
enum class Script : std::uint8_t { None,
                                   Thai,
                                   Lao,
                                   Khmer,
                                   Burmese };

Script scriptOf(char32_t c) {
  if (c < 0x0E01 || c > 0xAA7F) {
    return Script::None;
  }
  if (c <= 0x0E7F) {
    return c <= 0x0E3A || (c >= 0x0E40 && c <= 0x0E4E) ? Script::Thai : Script::None;
  }
  if (c <= 0x0EFF) {
    return c >= 0x0ED0 && c <= 0x0ED9 ? Script::None : Script::Lao;
  }
  if (c >= 0x1780 && c <= 0x17FF) {
    return c <= 0x17D3 || c == 0x17D7 || c == 0x17DC || c == 0x17DD ? Script::Khmer : Script::None;
  }
  if ((c >= 0x1000 && c <= 0x109F) || (c >= 0xA9E0 && c <= 0xA9FE) || c >= 0xAA60) {
    return (c >= 0x1040 && c <= 0x104F) || (c >= 0x1090 && c <= 0x1099) || (c >= 0xA9F0 && c <= 0xA9F9) ? Script::None
                                                                                                        : Script::Burmese;
  }
  return Script::None;
}

// The signs for "again" and "and so on": they stay with the word before them.
bool isSignBehind(char32_t c) { return c == 0x0E2F || c == 0x0E46 || c == 0x0EAF || c == 0x0EC6 || c == 0x17D7; }

// Vowels of Thai and Lao: some are written before the consonant they are spoken after, others
// belong to what stands before them, also those that are no marks.
bool isVowelBefore(char32_t c) { return (c >= 0x0E40 && c <= 0x0E44) || (c >= 0x0EC0 && c <= 0x0EC4); }
bool belongsToBefore(char32_t c) {
  return (c >= 0x0E30 && c <= 0x0E3A) || c == 0x0E45 || (c >= 0x0EB0 && c <= 0x0EBC) || isSignBehind(c) || Shaper::isMark(c);
}

// Whether a word can start at `i`, which is not the start of the stretch.
bool canStart(std::u32string_view text, std::size_t i) {
  const char32_t before = text[i - 1];
  if (belongsToBefore(text[i]) || detail::stacksNext(before) || isVowelBefore(before)) {
    return false;
  }
  // A Burmese consonant with an asat or a virama ends the syllable before it.
  std::size_t next = i + 1;
  while (next < text.size() && (text[next] == 0x1037 || text[next] == 0x1038)) {
    ++next;
  }
  return next == text.size() || (text[next] != 0x103A && text[next] != 0x1039);
}

// Cuts one stretch, from its end backwards: the best way to go on from each character.
class Cutter {
 public:
  explicit Cutter(const WordLists& lists) : lists_(lists) {}

  void cut(std::u32string_view text, std::size_t offset, std::vector<std::size_t>& starts) {
    const std::size_t n = text.size();
    ways_.assign(n + 1, {});
    ways_[n] = {.unknown = 0, .words = 0};
    for (std::size_t i = n; i-- > 0;) {
      if (i > 0 && !canStart(text, i)) {
        continue;
      }
      Way& way = ways_[i];
      // Not in a list: the character with all that belongs to it.
      std::size_t next = i + 1;
      while (next < n && ways_[next].unknown == kNoWay) {
        ++next;
      }
      way = {.unknown = ways_[next].unknown + static_cast<std::uint32_t>(next - i),
             .words = ways_[next].words + (ways_[next].known || next == n ? 1U : 0U),
             .next = next,
             .known = false};
      lengths_.clear();
      for (const auto& list : lists_) {
        list->lengthsAt(text.substr(i), lengths_);
      }
      for (const std::uint8_t length : lengths_) {
        std::size_t end = i + length;
        while (end < n && isSignBehind(text[end])) {
          ++end;
        }
        const Way& rest = ways_[end];
        if (rest.unknown == kNoWay) {
          continue;
        }
        const Way through{.unknown = rest.unknown, .words = rest.words + 1, .next = end, .known = true};
        // Of ways as good, the one with the longer word first.
        if (std::pair{through.unknown, through.words} < std::pair{way.unknown, way.words} ||
            (std::pair{through.unknown, through.words} == std::pair{way.unknown, way.words} && through.next > way.next)) {
          way = through;
        }
      }
    }
    for (std::size_t i = 0; i < n;) {
      std::size_t next = ways_[i].next;
      bool endsHere = true;
      if (!ways_[i].known) {
        while (next < n && !ways_[next].known) {
          next = ways_[next].next;
        }
        // A single letter is no word: it goes to the one before it, or else to the one behind.
        if (next - i == 1 && i > 0) {
          starts.pop_back();
        } else {
          endsHere = next - i > 1;
        }
      }
      if (endsHere && next < n) {
        starts.push_back(offset + next);
      }
      i = next;
    }
  }

 private:
  static constexpr std::uint32_t kNoWay = std::numeric_limits<std::uint32_t>::max();
  struct Way {
    std::uint32_t unknown{kNoWay};  // characters outside of words from here to the end
    std::uint32_t words{};
    std::size_t next{};
    bool known{true};
  };

  const WordLists& lists_;
  std::vector<Way> ways_;
  std::vector<std::uint8_t> lengths_;
};

}  // namespace

WordList::WordList(std::vector<unsigned char> file) : file_(std::move(file)) {
  const auto number = [this](std::size_t at, std::size_t size) {
    std::uint32_t value = 0;
    for (std::size_t i = size; i-- > 0;) {
      value = (value << 8U) | file_[at + i];
    }
    return value;
  };
  if (file_.size() < kLetters || !std::ranges::equal(kMagic, std::span{file_}.first(kMagic.size()))) {
    throw std::runtime_error("not a word list of PLUM");
  }
  root_ = number(kMagic.size(), 4);
  const std::size_t letters = number(kMagic.size() + 4, 2);
  states_ = kLetters + (letters * 2);
  if (letters == 0 || letters >= kNoLetter || states_ >= file_.size() || root_ >= file_.size() - states_) {
    throw std::runtime_error("a damaged word list");
  }
  char32_t last = 0;
  first_ = 0xFFFF;
  for (std::size_t i = 0; i < letters; ++i) {
    first_ = std::min<char32_t>(first_, number(kLetters + (i * 2), 2));
    last = std::max<char32_t>(last, number(kLetters + (i * 2), 2));
  }
  numbers_.assign(last - first_ + 1, kNoLetter);
  for (std::size_t i = 0; i < letters; ++i) {
    numbers_[number(kLetters + (i * 2), 2) - first_] = static_cast<std::uint8_t>(i);
  }
}

void WordList::lengthsAt(std::u32string_view text, std::vector<std::uint8_t>& lengths) const {
  const std::span<const unsigned char> states = std::span{file_}.subspan(states_);
  std::size_t state = root_;
  // A damaged file must not lead out of it: `at` is checked, and each round takes a character.
  const std::size_t longest = std::min<std::size_t>(text.size(), std::numeric_limits<std::uint8_t>::max());
  for (std::size_t i = 0; i < longest; ++i) {
    if (text[i] < first_ || text[i] - first_ >= numbers_.size()) {
      return;
    }
    const std::uint8_t letter = numbers_[text[i] - first_];
    if (letter == kNoLetter) {
      return;
    }
    std::size_t at = state;
    for (;;) {
      if (at + 2 >= states.size() + 1) {
        return;
      }
      const std::uint8_t edge = states[at++];
      const std::uint8_t number = (edge & kLetterBits) != kLetterBits ? (edge & kLetterBits) : states[at++];
      std::size_t distance = 0;
      for (unsigned shift = 0; at < states.size() && shift < 32; shift += 7) {
        const std::uint8_t part = states[at++];
        distance |= static_cast<std::size_t>(part & 0x7FU) << shift;
        if ((part & 0x80U) == 0) {
          break;
        }
      }
      if (number == letter) {
        if ((edge & kEnds) != 0) {
          lengths.push_back(static_cast<std::uint8_t>(i + 1));
        }
        if (distance == 0 || distance > state) {
          return;
        }
        state -= distance;
        break;
      }
      // The numbers of a state's edges ascend.
      if (number > letter || (edge & kLastEdge) != 0) {
        return;
      }
    }
  }
}

bool detail::hasNoSpaces(char32_t c) { return scriptOf(c) != Script::None; }

std::vector<std::size_t> detail::wordStartsWithin(std::u32string_view text, const WordLists& lists) {
  std::vector<std::size_t> starts;
  if (lists.empty()) {
    return starts;
  }
  Cutter cutter{lists};
  for (std::size_t i = 0; i < text.size();) {
    const Script script = scriptOf(text[i]);
    if (script == Script::None) {
      ++i;
      continue;
    }
    std::size_t end = i + 1;
    while (end < text.size() && scriptOf(text[end]) == script) {
      ++end;
    }
    PLUM_ZONE_SCOPED_N("Find words");
    cutter.cut(text.substr(i, end - i), i, starts);
    i = end;
  }
  return starts;
}

std::vector<std::size_t> wordStartsWithin(std::string_view text, const WordLists& lists) {
  if (lists.empty()) {
    return {};
  }
  std::vector<std::size_t> starts = detail::wordStartsWithin(decodeUtf8(text), lists);
  // Characters to bytes, both in order.
  std::size_t character = 0;
  std::size_t byte = 0;
  for (std::size_t& start : starts) {
    for (; character < start; ++character) {
      ++byte;
      while (byte < text.size() && (static_cast<unsigned char>(text[byte]) & 0xC0U) == 0x80U) {
        ++byte;
      }
    }
    start = byte;
  }
  return starts;
}

}  // namespace plum
