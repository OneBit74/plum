// SPDX-License-Identifier: MPL-2.0
// The order of text that runs in both directions: the Unicode Bidirectional Algorithm, UAX #9
// (https://www.unicode.org/reports/tr9/). The names of the rules are the document's.
#include "bidi.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <utility>

#include "plum/core/profiling.hpp"

namespace plum {
namespace {

// The order is tools/unicode/bidi_data.py's.
enum class BidiClass : std::uint8_t { L,
                                      R,
                                      AL,
                                      EN,
                                      ES,
                                      ET,
                                      AN,
                                      CS,
                                      NSM,
                                      BN,
                                      B,
                                      S,
                                      WS,
                                      ON,
                                      LRE,
                                      LRO,
                                      RLE,
                                      RLO,
                                      PDF,
                                      LRI,
                                      RLI,
                                      FSI,
                                      PDI };

struct Bracket {
  char32_t bracket;
  char32_t opening;  // of its pair
  bool opens;
};

#include "bidi_data.inc"

BidiClass classOf(char32_t c) {
  const auto next = std::ranges::upper_bound(kClassRanges, (static_cast<std::uint32_t>(c) << 8U) | 0xFFU);
  return static_cast<BidiClass>(*std::prev(next) & 0xFFU);
}

const Bracket* bracketOf(char32_t c) {
  const auto* const found = std::ranges::lower_bound(kBrackets, c, {}, &Bracket::bracket);
  return found != std::end(kBrackets) && found->bracket == c ? found : nullptr;
}

// Whether a character can put a left-to-right paragraph out of its written order: those of the
// right-to-left scripts' blocks and the explicit controls.
bool mayReorder(char32_t c) {
  return c >= 0x0590 && (c <= 0x08FF || c == 0x200F || (c >= 0x202A && c <= 0x202E) || (c >= 0x2066 && c <= 0x2069) ||
                         (c >= 0xFB1D && c <= 0xFDFF) || (c >= 0xFE70 && c <= 0xFEFF) || (c >= 0x10800 && c <= 0x10FFF) ||
                         (c >= 0x1E800 && c <= 0x1EFFF));
}

bool isStrong(BidiClass c) { return c == BidiClass::L || c == BidiClass::R || c == BidiClass::AL; }
bool isIsolateInitiator(BidiClass c) { return c == BidiClass::LRI || c == BidiClass::RLI || c == BidiClass::FSI; }
bool isIsolateControl(BidiClass c) { return isIsolateInitiator(c) || c == BidiClass::PDI; }
// Characters the algorithm goes on without (X9).
bool isRemoved(BidiClass c) { return c == BidiClass::BN || (c >= BidiClass::LRE && c <= BidiClass::PDF); }
bool isNeutral(BidiClass c) {
  return c == BidiClass::B || c == BidiClass::S || c == BidiClass::WS || c == BidiClass::ON || isIsolateControl(c);
}
bool isSpaceAtEnd(BidiClass c) { return c == BidiClass::WS || isIsolateControl(c); }

BidiClass directionOf(std::uint8_t level) { return (level & 1U) != 0 ? BidiClass::R : BidiClass::L; }

class Paragraph {
 public:
  explicit Paragraph(std::u32string_view text) : text_(text), classes_(text.size()), match_(text.size(), kNone) {
    std::ranges::transform(text, classes_.begin(), classOf);
    // BD9: which PDI ends which isolate.
    std::vector<std::size_t> open;
    for (std::size_t i = 0; i < size(); ++i) {
      if (isIsolateInitiator(classes_[i])) {
        open.push_back(i);
      } else if (classes_[i] == BidiClass::PDI && !open.empty()) {
        match_[open.back()] = i;
        match_[i] = open.back();
        open.pop_back();
      }
    }
  }

  // P2, P3: whether the first letter outside of isolates in [from, to) runs right to left.
  [[nodiscard]] bool startsRightToLeft(std::size_t from, std::size_t to) const {
    for (std::size_t i = from; i < to; ++i) {
      if (isStrong(classes_[i])) {
        return classes_[i] != BidiClass::L;
      }
      if (isIsolateInitiator(classes_[i])) {
        i = std::min(match_[i], to);
      }
    }
    return false;
  }

  std::vector<std::uint8_t> levels(std::uint8_t base) {
    base_ = base;
    types_ = classes_;
    levels_.assign(size(), base);
    applyControls();
    findRuns();
    explicitLevels_ = levels_;
    std::vector<std::size_t> sequence;
    for (std::size_t run = 0; run < runs_.size(); ++run) {
      const std::size_t first = runs_[run].begin;
      if (classes_[first] == BidiClass::PDI && match_[first] != kNone) {
        continue;  // goes on where its isolate started
      }
      collect(run, sequence);
      resolve(sequence);
    }
    finish();
    return std::move(levels_);
  }

 private:
  static constexpr std::size_t kNone = static_cast<std::size_t>(-1);
  static constexpr std::uint8_t kMaxDepth = 125;  // BD2
  static constexpr std::size_t kMaxOpenBrackets = 63;  // BD16

  // Neighbours of one level, in [begin, end); begin and last are not left out by X9.
  struct Run {
    std::size_t begin{};
    std::size_t end{};
    std::size_t last{};
  };

  [[nodiscard]] std::size_t size() const { return text_.size(); }

  // X1 to X8: levels and overrides from the explicit controls.
  void applyControls() {
    struct Status {
      std::uint8_t level{};
      BidiClass overrides{BidiClass::ON};  // L or R: what characters become
      bool isolate{false};
    };
    std::array<Status, kMaxDepth + 2> stack;
    std::size_t depth = 1;
    stack[0] = {.level = base_};
    std::size_t overflowIsolates = 0;
    std::size_t overflowEmbeddings = 0;
    std::size_t validIsolates = 0;
    const auto take = [&](std::size_t i) {
      const Status& status = stack[depth - 1];
      levels_[i] = status.level;
      if (status.overrides != BidiClass::ON) {
        types_[i] = status.overrides;
      }
    };
    for (std::size_t i = 0; i < size(); ++i) {
      const BidiClass c = classes_[i];
      switch (c) {
        case BidiClass::RLE:
        case BidiClass::LRE:
        case BidiClass::RLO:
        case BidiClass::LRO:
        case BidiClass::RLI:
        case BidiClass::LRI:
        case BidiClass::FSI: {
          const bool isolate = isIsolateInitiator(c);
          if (isolate) {
            take(i);
          }
          const bool rtl = c == BidiClass::RLE || c == BidiClass::RLO || c == BidiClass::RLI ||
                           (c == BidiClass::FSI && startsRightToLeft(i + 1, std::min(match_[i], size())));
          // The next higher odd or even level.
          const auto level = static_cast<std::uint8_t>(rtl ? (stack[depth - 1].level + 1) | 1 : (stack[depth - 1].level + 2) & ~1);
          if (level <= kMaxDepth && overflowIsolates == 0 && overflowEmbeddings == 0) {
            validIsolates += isolate ? 1 : 0;
            stack[depth++] = {.level = level,
                              .overrides = c == BidiClass::RLO   ? BidiClass::R
                                           : c == BidiClass::LRO ? BidiClass::L
                                                                 : BidiClass::ON,
                              .isolate = isolate};
          } else if (isolate) {
            ++overflowIsolates;
          } else if (overflowIsolates == 0) {
            ++overflowEmbeddings;
          }
          break;
        }
        case BidiClass::PDI:
          if (overflowIsolates > 0) {
            --overflowIsolates;
          } else if (validIsolates > 0) {
            overflowEmbeddings = 0;
            while (!stack[depth - 1].isolate) {
              --depth;
            }
            --depth;
            --validIsolates;
          }
          take(i);
          break;
        case BidiClass::PDF:
          if (overflowIsolates == 0) {
            if (overflowEmbeddings > 0) {
              --overflowEmbeddings;
            } else if (!stack[depth - 1].isolate && depth >= 2) {
              --depth;
            }
          }
          break;
        case BidiClass::BN:
        case BidiClass::B:
          break;
        default:
          take(i);
      }
    }
  }

  void findRuns() {
    for (std::size_t i = 0; i < size(); ++i) {
      if (isRemoved(classes_[i])) {
        continue;
      }
      if (runs_.empty() || levels_[runs_.back().last] != levels_[i]) {
        runs_.push_back({.begin = i});
      }
      runs_.back().last = i;
      runs_.back().end = i + 1;
    }
  }

  // BD13: a run and those that go on behind the isolates it ends with.
  void collect(std::size_t run, std::vector<std::size_t>& sequence) const {
    sequence.clear();
    for (;;) {
      for (std::size_t i = runs_[run].begin; i < runs_[run].end; ++i) {
        if (!isRemoved(classes_[i])) {
          sequence.push_back(i);
        }
      }
      const std::size_t last = runs_[run].last;
      if (!isIsolateInitiator(classes_[last]) || match_[last] == kNone) {
        return;
      }
      run = static_cast<std::size_t>(std::ranges::lower_bound(runs_, match_[last], {}, &Run::begin) - runs_.begin());
    }
  }

  void resolve(const std::vector<std::size_t>& sequence) {
    const std::uint8_t level = levels_[sequence.front()];
    // X10: what is beside the sequence.
    std::uint8_t before = base_;
    for (std::size_t i = sequence.front(); i > 0; --i) {
      if (!isRemoved(classes_[i - 1])) {
        before = explicitLevels_[i - 1];
        break;
      }
    }
    std::uint8_t after = base_;
    if (!isIsolateInitiator(classes_[sequence.back()])) {
      for (std::size_t i = sequence.back() + 1; i < size(); ++i) {
        if (!isRemoved(classes_[i])) {
          after = explicitLevels_[i];
          break;
        }
      }
    }
    const BidiClass sos = directionOf(std::max(level, before));
    const BidiClass eos = directionOf(std::max(level, after));
    resolveWeak(sequence, sos);
    resolveBrackets(sequence, sos, directionOf(level));
    resolveNeutral(sequence, sos, eos, directionOf(level));
    // I1, I2
    for (const std::size_t i : sequence) {
      if ((level & 1U) != 0) {
        levels_[i] = static_cast<std::uint8_t>(level + (types_[i] == BidiClass::R ? 0 : 1));
      } else if (types_[i] != BidiClass::L) {
        levels_[i] = static_cast<std::uint8_t>(level + (types_[i] == BidiClass::R ? 1 : 2));
      }
    }
  }

  // W1 to W7: marks, digits and what stands between and around them.
  void resolveWeak(const std::vector<std::size_t>& sequence, BidiClass sos) {
    const std::size_t n = sequence.size();
    const auto type = [&](std::size_t k) -> BidiClass& { return types_[sequence[k]]; };
    BidiClass strong = sos;
    for (std::size_t k = 0; k < n; ++k) {
      if (type(k) == BidiClass::NSM) {
        type(k) = k == 0 ? sos : isIsolateControl(type(k - 1)) ? BidiClass::ON
                                                               : type(k - 1);
      }
      if (isStrong(type(k))) {
        strong = type(k);
      } else if (type(k) == BidiClass::EN && strong == BidiClass::AL) {
        type(k) = BidiClass::AN;
      }
    }
    // W3 comes after all of W1 and W2, which look for AL.
    for (const std::size_t i : sequence) {
      if (types_[i] == BidiClass::AL) {
        types_[i] = BidiClass::R;
      }
    }
    for (std::size_t k = 1; k + 1 < n; ++k) {
      const BidiClass left = type(k - 1);
      if ((type(k) == BidiClass::CS && left == type(k + 1) && (left == BidiClass::EN || left == BidiClass::AN)) ||
          (type(k) == BidiClass::ES && left == BidiClass::EN && type(k + 1) == BidiClass::EN)) {
        type(k) = left;
      }
    }
    for (std::size_t k = 0; k < n;) {
      if (type(k) != BidiClass::ET) {
        ++k;
        continue;
      }
      std::size_t end = k;
      while (end < n && type(end) == BidiClass::ET) {
        ++end;
      }
      const bool number = (k > 0 && type(k - 1) == BidiClass::EN) || (end < n && type(end) == BidiClass::EN);
      for (; k < end; ++k) {
        type(k) = number ? BidiClass::EN : BidiClass::ON;
      }
    }
    strong = sos;
    for (const std::size_t i : sequence) {
      if (types_[i] == BidiClass::ES || types_[i] == BidiClass::CS) {
        types_[i] = BidiClass::ON;
      } else if (isStrong(types_[i])) {
        strong = types_[i];
      } else if (types_[i] == BidiClass::EN && strong == BidiClass::L) {
        types_[i] = BidiClass::L;
      }
    }
  }

  // L, R (which digits count as) or ON.
  [[nodiscard]] BidiClass sideOf(std::size_t i) const {
    const BidiClass t = types_[i];
    return t == BidiClass::L                                               ? BidiClass::L
           : t == BidiClass::R || t == BidiClass::EN || t == BidiClass::AN ? BidiClass::R
                                                                           : BidiClass::ON;
  }

  // N0: both brackets of a pair go the same way.
  void resolveBrackets(const std::vector<std::size_t>& sequence, BidiClass sos, BidiClass embedding) {
    struct Pair {
      std::size_t open{};
      std::size_t close{};
    };
    std::vector<Pair> pairs;
    std::vector<std::pair<char32_t, std::size_t>> open;
    for (std::size_t k = 0; k < sequence.size(); ++k) {
      const Bracket* bracket = types_[sequence[k]] == BidiClass::ON ? bracketOf(text_[sequence[k]]) : nullptr;
      if (bracket == nullptr) {
        continue;
      }
      if (bracket->opens) {
        if (open.size() == kMaxOpenBrackets) {
          pairs.clear();  // as Unicode's test has it: none counts
          break;
        }
        open.emplace_back(bracket->opening, k);
        continue;
      }
      const auto of = std::ranges::find(open.rbegin(), open.rend(), bracket->opening, &std::pair<char32_t, std::size_t>::first);
      if (of != open.rend()) {
        pairs.push_back({of->second, k});
        open.erase(std::prev(of.base()), open.end());
      }
    }
    std::ranges::sort(pairs, {}, &Pair::open);
    for (const Pair& pair : pairs) {
      BidiClass found = BidiClass::ON;
      for (std::size_t k = pair.open + 1; k < pair.close && found != embedding; ++k) {
        const BidiClass side = sideOf(sequence[k]);
        found = side != BidiClass::ON ? side : found;
      }
      if (found == BidiClass::ON) {
        continue;
      }
      if (found != embedding) {
        BidiClass context = sos;
        for (std::size_t k = pair.open; k > 0; --k) {
          if (const BidiClass side = sideOf(sequence[k - 1]); side != BidiClass::ON) {
            context = side;
            break;
          }
        }
        found = context;  // the other direction where that rules already, else the embedding's
      }
      for (const std::size_t bracket : {pair.open, pair.close}) {
        types_[sequence[bracket]] = found;
        for (std::size_t k = bracket + 1; k < sequence.size() && classes_[sequence[k]] == BidiClass::NSM; ++k) {
          types_[sequence[k]] = found;
        }
      }
    }
  }

  // N1, N2: spaces and punctuation go the way of both sides, if that is one, else the embedding's.
  void resolveNeutral(const std::vector<std::size_t>& sequence, BidiClass sos, BidiClass eos, BidiClass embedding) {
    const std::size_t n = sequence.size();
    for (std::size_t k = 0; k < n;) {
      if (!isNeutral(types_[sequence[k]])) {
        ++k;
        continue;
      }
      std::size_t end = k;
      while (end < n && isNeutral(types_[sequence[end]])) {
        ++end;
      }
      const BidiClass left = k == 0 ? sos : sideOf(sequence[k - 1]);
      const BidiClass right = end == n ? eos : sideOf(sequence[end]);
      for (; k < end; ++k) {
        types_[sequence[k]] = left == right ? left : embedding;
      }
    }
  }

  // The levels of what X9 left out, and L1 for tabs. The line's end is resetTrailingSpaces()'s.
  void finish() {
    for (std::size_t i = 0; i < size(); ++i) {
      if (isRemoved(classes_[i])) {
        levels_[i] = i == 0 ? base_ : levels_[i - 1];
      }
    }
    for (std::size_t i = 0; i < size(); ++i) {
      if (classes_[i] == BidiClass::S || classes_[i] == BidiClass::B) {
        levels_[i] = base_;
        for (std::size_t k = i; k > 0 && (isSpaceAtEnd(classes_[k - 1]) || isRemoved(classes_[k - 1])); --k) {
          levels_[k - 1] = base_;
        }
      }
    }
  }

  std::u32string_view text_;
  std::vector<BidiClass> classes_;  // the characters'
  std::vector<BidiClass> types_;    // what the rules make of them
  std::vector<std::size_t> match_;  // of isolate controls: the other end
  std::vector<std::uint8_t> levels_;
  std::vector<std::uint8_t> explicitLevels_;  // what the controls ask for: resolve() changes levels_
  std::vector<Run> runs_;
  std::uint8_t base_{};
};

}  // namespace

std::vector<std::uint8_t> bidiLevels(std::u32string_view text, TextDirection direction, bool& rtlParagraph) {
  PLUM_ZONE_SCOPED_N("Bidi levels");
  rtlParagraph = direction == TextDirection::RightToLeft;
  if (!rtlParagraph && std::ranges::none_of(text, mayReorder)) {
    return std::vector<std::uint8_t>(text.size(), 0);
  }
  Paragraph paragraph{text};
  if (direction == TextDirection::Auto) {
    rtlParagraph = paragraph.startsRightToLeft(0, text.size());
  }
  std::vector<std::uint8_t> levels = paragraph.levels(rtlParagraph ? 1 : 0);
  resetTrailingSpaces(text, rtlParagraph, levels);
  return levels;
}

void resetTrailingSpaces(std::u32string_view line, bool rtlParagraph, std::span<std::uint8_t> levels) {
  // Invisible characters right behind a word (a joiner) stay with it.
  std::size_t start = line.size();
  for (std::size_t i = line.size(); i > 0; --i) {
    const BidiClass c = classOf(line[i - 1]);
    if (isSpaceAtEnd(c) || c == BidiClass::S || c == BidiClass::B) {
      start = i - 1;
    } else if (!isRemoved(c)) {
      break;
    }
  }
  std::fill(levels.begin() + static_cast<std::ptrdiff_t>(start), levels.end(), rtlParagraph ? std::uint8_t{1} : std::uint8_t{0});
}

}  // namespace plum
