// SPDX-License-Identifier: MPL-2.0
#include "access_text.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <string_view>
#include <utility>

#include "plum/core/profiling.hpp"
#include "plum/text/shaped_run.hpp"
#include "plum/text/text_editor.hpp"

namespace plum::detail {
namespace {

// Where a word starts in a run is a byte: no run has more characters than that can tell.
constexpr std::size_t kRunCharacters = std::numeric_limits<std::uint8_t>::max();
constexpr float kTouching = 0.01F;  // em

// What readers see as one character: bytes of the line, and where it stands (em).
struct Character {
  std::size_t start;
  std::size_t end;
  float left;
  float right;
  bool rtl;
};

std::vector<Character> charactersOf(const ShapedRun& shaped) {
  std::vector<Character> characters;
  for (std::size_t i = 0; i + 1 < shaped.boundaries.size(); ++i) {
    const std::size_t start = shaped.boundaries[i];
    const std::size_t end = shaped.boundaries[i + 1];
    const float left = shaped.lefts[i];
    const float right = left + shaped.advances[i];
    // An accent, the rest of an emoji: part of the character before (as far as a byte can count).
    if (!shaped.characterStarts[i] && !characters.empty() &&
        end - characters.back().start <= std::numeric_limits<std::uint8_t>::max()) {
      Character& whole = characters.back();
      whole.end = end;
      if (right > left) {
        whole.left = whole.right > whole.left ? std::min(whole.left, left) : left;
        whole.right = std::max(whole.right, right);
      }
      continue;
    }
    // The caret before a character stands at its right edge in right-to-left text. Without a
    // width it goes the way of the text around it.
    const bool before = characters.empty() ? shaped.rtl : characters.back().rtl;
    characters.push_back({.start = start,
                          .end = end,
                          .left = left,
                          .right = right,
                          .rtl = right > left ? shaped.carets[i] > (left + right) * 0.5F : before});
  }
  return characters;
}

// Whether `next` continues the run that ends with `last`: the same way, right beside it.
bool continuesRun(const Character& last, const Character& next) {
  const float gap = next.rtl ? last.left - next.right : next.left - last.right;
  return last.rtl == next.rtl && std::abs(gap) <= kTouching;
}

// One visual line of the field.
class LineRuns {
 public:
  LineRuns(FieldView field, std::string_view shown, std::vector<AccessTextRun>& runs)
      : field_(field), shown_(shown), runs_(runs) {}

  void add(const TextLine& line, std::size_t index) {
    const std::string_view text = shown_.substr(line.start, line.end - line.start);
    const std::shared_ptr<const ShapedRun> shaped = field_.state.fontData->shape(text, field_.options.features);
    const FontMetrics& metrics = field_.state.fontData->data().metrics;
    const float start = textFieldLineStart(field_, text);
    const float top = static_cast<float>(index) * textFieldLineHeight(field_.options, field_.state.fontData->data());
    const float bottom = top + ((metrics.ascender - metrics.descender) * field_.options.size);
    const std::vector<Character> characters = charactersOf(*shaped);
    const std::size_t first = runs_.size();
    for (std::size_t from = 0; from < characters.size();) {
      std::size_t to = from + 1;
      while (to < characters.size() && to - from < kRunCharacters && continuesRun(characters[to - 1], characters[to])) {
        ++to;
      }
      addRun(std::span{characters}.subspan(from, to - from), line.start, start, top, bottom);
      from = to;
    }
    if (runs_.size() == first) {  // an empty line
      const glm::vec2 at{start, top};
      runs_.push_back({.rtl = shaped->rtl, .min = at, .max = {start, bottom}});
    }
    if (line.end < shown_.size() && shown_[line.end] == '\n') {
      endParagraph();
    }
    runs_[first].startsLine = true;
    runs_.back().endsLine = true;
  }

 private:
  void addRun(std::span<const Character> characters, std::size_t offset, float start, float top, float bottom) {
    AccessTextRun run{.rtl = characters.front().rtl};
    const float left = run.rtl ? characters.back().left : characters.front().left;
    const float right = run.rtl ? characters.front().right : characters.back().right;
    run.text = shown_.substr(offset + characters.front().start, characters.back().end - characters.front().start);
    run.min = {start + (left * field_.options.size), top};
    run.max = {start + (right * field_.options.size), bottom};
    for (std::size_t i = 0; i < characters.size(); ++i) {
      const Character& c = characters[i];
      run.lengths.push_back(static_cast<std::uint8_t>(c.end - c.start));
      run.positions.push_back((run.rtl ? right - c.right : c.left - left) * field_.options.size);
      run.widths.push_back((c.right - c.left) * field_.options.size);
      if (!field_.options.password && startsWord(shown_, offset + c.start)) {  // where they start is a secret too
        run.wordStarts.push_back(static_cast<std::uint8_t>(i));
      }
    }
    runs_.push_back(std::move(run));
  }

  // The line break is a character of the line's last run, without a width; of a run of its own
  // when that one is full.
  void endParagraph() {
    if (runs_.back().lengths.size() == kRunCharacters) {
      const AccessTextRun& full = runs_.back();
      const float x = full.rtl ? full.min.x : full.max.x;
      runs_.push_back({.rtl = full.rtl, .min = {x, full.min.y}, .max = {x, full.max.y}});
    }
    AccessTextRun& last = runs_.back();
    last.text += '\n';
    last.lengths.push_back(1);
    last.positions.push_back(last.max.x - last.min.x);
    last.widths.push_back(0.0F);
  }

  FieldView field_;
  std::string_view shown_;
  std::vector<AccessTextRun>& runs_;
};

// `lineEnd`: at a soft wrap without a space the end of the line, not the start of the next.
AccessTextPosition positionOf(const AccessText& text, std::size_t offset, bool lineEnd) {
  AccessTextPosition at;
  std::size_t start = 0;
  for (std::size_t r = 0; r < text.runs.size(); ++r) {
    const AccessTextRun& run = *text.runs[r];
    const std::size_t end = start + run.text.size();
    if (offset < end || (offset == end && (r + 1 == text.runs.size() || (lineEnd && run.endsLine)))) {
      at.run = r;
      std::size_t next = start;
      for (const std::uint8_t length : run.lengths) {
        next += length;
        if (offset < next) {
          break;
        }
        ++at.character;
      }
      return at;
    }
    start = end;
  }
  return at;
}

std::size_t offsetOf(const AccessText& text, const AccessTextPosition& position) {
  std::size_t offset = 0;
  for (std::size_t r = 0; r < text.runs.size(); ++r) {
    const AccessTextRun& run = *text.runs[r];
    if (r == position.run) {
      for (std::size_t c = 0; c < std::min(position.character, run.lengths.size()); ++c) {
        offset += run.lengths[c];
      }
      return offset;
    }
    offset += run.text.size();
  }
  return offset;
}

bool sameLines(const std::vector<TextLine>& a, const std::vector<TextLine>& b) {
  return std::ranges::equal(a, b, [](const TextLine& x, const TextLine& y) {
    return x.start == y.start && x.end == y.end && x.width == y.width;
  });
}

}  // namespace

std::shared_ptr<const AccessText> makeAccessText(FieldView field, const AccessText* before) {
  PLUM_ZONE_SCOPED;
  if (field.state.fontData == nullptr) {
    return nullptr;
  }
  std::vector<AccessTextRun> runs;
  LineRuns lineRuns{field, textFieldDisplayText(field), runs};
  const std::vector<TextLine> lines = textFieldLines(field);
  for (std::size_t i = 0; i < lines.size(); ++i) {
    lineRuns.add(lines[i], i);
  }
  auto text = std::make_shared<AccessText>();
  text->runs.reserve(runs.size());
  for (std::size_t i = 0; i < runs.size(); ++i) {
    if (before != nullptr && i < before->runs.size() && *before->runs[i] == runs[i]) {
      text->runs.push_back(before->runs[i]);
    } else {
      text->runs.push_back(std::make_shared<AccessTextRun>(std::move(runs[i])));
    }
  }
  return text;
}

AccessTextSelection accessSelection(FieldView field, const AccessText& text) {
  const std::size_t caret = textFieldShownCaret(field);
  const std::vector<TextLine> lines = textFieldLines(field);
  const bool lineEnd = textFieldCaretLine(field, lines) < lineOf(lines, caret);
  const AccessTextPosition at = positionOf(text, caret, lineEnd);
  const bool selects = field.state.composition.empty() && field.state.editor.hasSelection();
  return {.anchor = selects ? positionOf(text, textFieldToDisplay(field, field.state.editor.anchor()), false) : at,
          .focus = at};
}

void selectAsAsked(FieldEdit field, const AccessText& text, const AccessTextSelection& selection) {
  const std::size_t caret = offsetOf(text, selection.focus);
  const bool lineEnd = selection.focus.run < text.runs.size() && selection.focus.character > 0 &&
                       selection.focus.character >= text.runs[selection.focus.run]->lengths.size() &&
                       text.runs[selection.focus.run]->endsLine;
  selectInField(field, offsetOf(text, selection.anchor), caret, lineEnd);
}

const std::shared_ptr<const AccessText>& AccessTexts::of(flecs::entity entity, FieldView field) {
  Kept& kept = kept_[entity.id()];
  const std::string_view shown = textFieldDisplayText(field);
  std::vector<TextLine> lines = textFieldLines(field);
  const bool current = kept.text != nullptr && kept.shown == shown && sameLines(kept.lines, lines) &&
                       kept.font == field.state.fontData && kept.size == field.options.size && kept.wrapWidth == field.state.wrapWidth &&
                       kept.features == field.options.features && kept.align == field.options.align;
  if (!current) {
    kept = {.shown = std::string{shown},
            .lines = std::move(lines),
            .font = field.state.fontData,
            .size = field.options.size,
            .wrapWidth = field.state.wrapWidth,
            .features = field.options.features,
            .align = field.options.align,
            .text = makeAccessText(field, kept.text.get())};
  }
  return kept.text;
}

void AccessTexts::prune(const flecs::world& world) {
  std::erase_if(kept_, [&world](const auto& entry) { return !world.is_alive(entry.first); });
}

}  // namespace plum::detail
