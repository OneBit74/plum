// SPDX-License-Identifier: MPL-2.0
#include "plum/text/text_editor.hpp"
#include "plum/core/profiling.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>

#include "plum/text/utf8.hpp"

namespace plum {
namespace {

bool isContinuation(char c) { return (static_cast<std::uint8_t>(c) & 0xC0U) == 0x80U; }

// Letters, digits and anything outside ASCII count as word characters; ASCII spaces and
// punctuation separate words.
bool isWordByte(char c) {
  const auto b = static_cast<std::uint8_t>(c);
  return b >= 0x80U || std::isalnum(b) != 0 || b == '_';
}

}  // namespace

std::string_view TextEditor::selectedText() const {
  return std::string_view{text_}.substr(selectionStart(), selectionEnd() - selectionStart());
}

void TextEditor::setText(std::string text) {
  text_ = std::move(text);
  caret_ = text_.size();
  anchor_ = caret_;
  undo_.clear();
  redo_.clear();
  group_ = Group::None;
}

void TextEditor::checkpoint(Group group) {
  if (group == Group::None || group != group_) {
    undo_.push_back({text_, caret_, anchor_});
    if (undo_.size() > kMaxHistory) {
      undo_.erase(undo_.begin());
    }
  }
  redo_.clear();
  group_ = group;
}

bool TextEditor::undo() {
  if (undo_.empty()) {
    return false;
  }
  redo_.push_back({text_, caret_, anchor_});
  Snapshot& s = undo_.back();
  text_ = std::move(s.text);
  caret_ = s.caret;
  anchor_ = s.anchor;
  undo_.pop_back();
  group_ = Group::None;
  return true;
}

bool TextEditor::redo() {
  if (redo_.empty()) {
    return false;
  }
  undo_.push_back({text_, caret_, anchor_});
  Snapshot& s = redo_.back();
  text_ = std::move(s.text);
  caret_ = s.caret;
  anchor_ = s.anchor;
  redo_.pop_back();
  group_ = Group::None;
  return true;
}

bool TextEditor::eraseSelection() {
  if (!hasSelection()) {
    return false;
  }
  const std::size_t start = selectionStart();
  text_.erase(start, selectionEnd() - start);
  caret_ = start;
  anchor_ = start;
  return true;
}

bool TextEditor::insert(std::string_view utf8) {
  std::string clean;
  const std::u32string codepoints = decodeUtf8(utf8);
  for (std::size_t i = 0; i < codepoints.size(); ++i) {
    const char32_t c = codepoints[i];
    if (c == U'\r' && i + 1 < codepoints.size() && codepoints[i + 1] == U'\n') {
      continue;  // "\r\n" counts once, as its '\n'
    }
    if (c == U'\n' || c == U'\r') {
      appendUtf8(clean, multiline_ ? U'\n' : U' ');
    } else if (c == U'\t') {
      appendUtf8(clean, U' ');
    } else if (c >= 0x20 && c != 0x7F && (!filter_ || filter_(c))) {
      appendUtf8(clean, c);
    }
  }
  // Length limit: keep only as many code points as still fit after the selection goes.
  if (maxLength_ > 0) {
    const std::size_t kept = decodeUtf8(text_).size() - decodeUtf8(selectedText()).size();
    const std::size_t room = maxLength_ > kept ? maxLength_ - kept : 0;
    const std::u32string fitting = decodeUtf8(clean);
    if (fitting.size() > room) {
      clean.clear();
      for (std::size_t i = 0; i < room; ++i) {
        appendUtf8(clean, fitting[i]);
      }
    }
  }
  if (clean.empty() && !hasSelection()) {
    return false;
  }
  // One typed character continues a typing step (a space ends it after itself).
  const std::u32string typed = decodeUtf8(clean);
  const bool typing = typed.size() == 1 && !hasSelection();
  checkpoint(typing ? Group::Typing : Group::None);
  eraseSelection();
  text_.insert(caret_, clean);
  caret_ += clean.size();
  anchor_ = caret_;
  if (!typing || typed[0] == U' ' || typed[0] == U'\n') {
    endGroup();
  }
  return true;
}

bool TextEditor::insert(char32_t codepoint) {
  std::string utf8;
  appendUtf8(utf8, codepoint);
  return insert(std::string_view{utf8});
}

std::size_t TextEditor::previousBoundary(std::size_t offset) const {
  if (offset == 0) {
    return 0;
  }
  --offset;
  while (offset > 0 && isContinuation(text_[offset])) {
    --offset;
  }
  return offset;
}

std::size_t TextEditor::nextBoundary(std::size_t offset) const {
  if (offset >= text_.size()) {
    return text_.size();
  }
  ++offset;
  while (offset < text_.size() && isContinuation(text_[offset])) {
    ++offset;
  }
  return offset;
}

// Start of the word before `offset`: skip separators, then word characters.
std::size_t TextEditor::previousWord(std::size_t offset) const {
  while (offset > 0 && !isWordByte(text_[previousBoundary(offset)])) {
    offset = previousBoundary(offset);
  }
  while (offset > 0 && isWordByte(text_[previousBoundary(offset)])) {
    offset = previousBoundary(offset);
  }
  return offset;
}

// End of the word after `offset`: skip separators, then word characters.
std::size_t TextEditor::nextWord(std::size_t offset) const {
  while (offset < text_.size() && !isWordByte(text_[offset])) {
    offset = nextBoundary(offset);
  }
  while (offset < text_.size() && isWordByte(text_[offset])) {
    offset = nextBoundary(offset);
  }
  return offset;
}

bool TextEditor::backspace(bool word) {
  if (hasSelection()) {
    checkpoint(Group::None);
    eraseSelection();
    endGroup();
    return true;
  }
  const std::size_t from = word ? previousWord(caret_) : previousBoundary(caret_);
  if (from == caret_) {
    return false;
  }
  checkpoint(word ? Group::None : Group::Deleting);
  if (word) {
    endGroup();
  }
  text_.erase(from, caret_ - from);
  caret_ = from;
  anchor_ = from;
  return true;
}

bool TextEditor::deleteForward(bool word) {
  if (hasSelection()) {
    checkpoint(Group::None);
    eraseSelection();
    endGroup();
    return true;
  }
  const std::size_t to = word ? nextWord(caret_) : nextBoundary(caret_);
  if (to == caret_) {
    return false;
  }
  checkpoint(word ? Group::None : Group::Deleting);
  if (word) {
    endGroup();
  }
  text_.erase(caret_, to - caret_);
  return true;
}

void TextEditor::moveTo(std::size_t offset, bool extend) {
  endGroup();  // moving the caret ends the current undo step
  offset = std::min(offset, text_.size());
  while (offset > 0 && offset < text_.size() && isContinuation(text_[offset])) {
    --offset;
  }
  caret_ = offset;
  if (!extend) {
    anchor_ = caret_;
  }
}

void TextEditor::moveLeft(bool word, bool extend) {
  if (hasSelection() && !extend && !word) {
    moveTo(selectionStart(), false);
    return;
  }
  moveTo(word ? previousWord(caret_) : previousBoundary(caret_), extend);
}

void TextEditor::moveRight(bool word, bool extend) {
  if (hasSelection() && !extend && !word) {
    moveTo(selectionEnd(), false);
    return;
  }
  moveTo(word ? nextWord(caret_) : nextBoundary(caret_), extend);
}

void TextEditor::moveHome(bool extend) { moveTo(0, extend); }
void TextEditor::moveEnd(bool extend) { moveTo(text_.size(), extend); }

void TextEditor::selectAll() {
  endGroup();
  anchor_ = 0;
  caret_ = text_.size();
}

void TextEditor::selectWordAt(std::size_t offset) {
  endGroup();
  moveTo(offset, false);
  std::size_t start = caret_;
  std::size_t end = caret_;
  const bool inWord = caret_ < text_.size() && isWordByte(text_[caret_]);
  if (!inWord) {
    // Between words: select the single character (or nothing at the end).
    anchor_ = caret_;
    caret_ = nextBoundary(caret_);
    return;
  }
  while (start > 0 && isWordByte(text_[previousBoundary(start)])) {
    start = previousBoundary(start);
  }
  while (end < text_.size() && isWordByte(text_[end])) {
    end = nextBoundary(end);
  }
  anchor_ = start;
  caret_ = end;
}

std::vector<TextLine> wrapLines(SlugFont& font, std::string_view text, float pixelsPerEm,
                                float maxWidth, std::string_view features) {
  PLUM_ZONE_SCOPED;
  std::vector<TextLine> lines;
  TextLine line{};
  // Last place a soft wrap may happen on this line: after a run of spaces.
  std::size_t breakAt = 0;
  float widthAtBreak = 0.0F;
  bool haveBreak = false;
  // Character widths come from the shaped paragraph (kerning and ligatures included).
  std::shared_ptr<const ShapedRun> paragraph;
  std::size_t paragraphStart = 0;

  std::size_t offset = 0;
  while (offset < text.size()) {
    if (paragraph == nullptr) {
      paragraphStart = offset;
      const std::size_t end = text.find('\n', offset);
      paragraph = font.shape(text.substr(offset, end == std::string_view::npos ? std::string_view::npos : end - offset),
                             features);
    }
    std::size_t next = offset + 1;
    while (next < text.size() && isContinuation(text[next])) {
      ++next;
    }
    const char c = text[offset];
    if (c == '\n') {
      line.end = offset;
      lines.push_back(line);
      line = {.start = next};
      haveBreak = false;
      paragraph = nullptr;
      offset = next;
      continue;
    }
    const float advance = paragraph->advanceAt(offset - paragraphStart) * pixelsPerEm;
    const bool fits = maxWidth <= 0.0F || line.width + advance <= maxWidth || c == ' ';
    if (!fits && offset > line.start) {
      if (haveBreak) {
        // Wrap after the last spaces; the rest of the current word moves down.
        lines.push_back({line.start, breakAt, widthAtBreak});
        line = {.start = breakAt, .width = line.width - widthAtBreak};
      } else {
        // One word wider than the line: split it here.
        line.end = offset;
        lines.push_back(line);
        line = {.start = offset};
      }
      haveBreak = false;
    }
    line.width += advance;
    offset = next;
    if (c == ' ' && (offset >= text.size() || text[offset] != ' ')) {
      breakAt = offset;
      widthAtBreak = line.width;
      haveBreak = true;
    }
  }
  line.end = text.size();
  lines.push_back(line);
  return lines;
}

std::size_t lineOf(const std::vector<TextLine>& lines, std::size_t offset) {
  std::size_t index = 0;
  for (std::size_t i = 0; i < lines.size(); ++i) {
    if (lines[i].start <= offset) {
      index = i;
    }
  }
  return index;
}

float caretX(SlugFont& font, std::string_view text, float pixelsPerEm, std::size_t offset,
             std::string_view features) {
  return font.shape(text, features)->caretAt(std::min(offset, text.size())) * pixelsPerEm;
}

std::size_t offsetAtX(SlugFont& font, std::string_view text, float pixelsPerEm, float x,
                      std::string_view features) {
  if (pixelsPerEm <= 0.0F) {
    return 0;
  }
  return font.shape(text, features)->offsetAt(x / pixelsPerEm);
}

namespace textFilters {

bool digits(char32_t c) { return c >= U'0' && c <= U'9'; }
bool decimal(char32_t c) { return digits(c) || c == U'.' || c == U',' || c == U'-' || c == U'+'; }
bool hexDigits(char32_t c) {
  return digits(c) || (c >= U'a' && c <= U'f') || (c >= U'A' && c <= U'F') || c == U'#';
}

}  // namespace textFilters

}  // namespace plum
