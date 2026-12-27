// SPDX-License-Identifier: MPL-2.0
#include "plum/text/text_editor.hpp"
#include "plum/core/profiling.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <memory>
#include <tuple>
#include <utility>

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

// The character that starts at `offset`.
char32_t characterAt(std::string_view text, std::size_t offset) { return decodeUtf8(text.substr(offset, 4)).front(); }

// An opening bidi control and the one that ends it.
bool isControlPair(char32_t opening, char32_t closing) {
  return closing == 0x2069 ? opening >= 0x2066 && opening <= 0x2068
                           : closing == 0x202C && opening >= 0x202A && opening <= 0x202E && opening != 0x202C;
}

}  // namespace

bool startsWord(std::string_view text, std::size_t offset) {
  return offset < text.size() && isWordByte(text[offset]) && (offset == 0 || !isWordByte(text[offset - 1]));
}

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

std::size_t TextEditor::beforeControls(std::size_t offset) const {
  while (offset > 0) {
    // All of them have two or three bytes; plain text is done with one look.
    const std::size_t start = isContinuation(text_[offset - 1]) ? previousBoundary(offset) : offset;
    if (start == offset || !isBidiControl(characterAt(text_, start))) {
      break;
    }
    offset = start;
  }
  return offset;
}

std::size_t TextEditor::afterControls(std::size_t offset) const {
  while (offset < text_.size() && static_cast<std::uint8_t>(text_[offset]) >= 0x80U) {
    if (!isBidiControl(characterAt(text_, offset))) {
      break;
    }
    offset = nextBoundary(offset);
  }
  return offset;
}

// Erases the character [from, to), and the pairs of controls that then have nothing between them,
// unless the caret is in there.
bool TextEditor::eraseCharacter(std::size_t from, std::size_t to) {
  if (from == to) {
    // Nothing visible on this side. A text of controls only looks empty: then it shall be.
    if (text_.empty() || afterControls(0) != text_.size()) {
      return false;
    }
    from = 0;
    to = text_.size();
  }
  checkpoint(Group::Deleting);
  text_.erase(from, to - from);
  caret_ = caret_ >= to ? caret_ - (to - from) : std::min(caret_, from);
  for (std::size_t at = beforeControls(from); at < afterControls(at);) {
    const std::size_t middle = nextBoundary(at);
    const std::size_t end = nextBoundary(middle);
    if (caret_ == middle || middle == end || !isControlPair(characterAt(text_, at), characterAt(text_, middle))) {
      at = middle;
      continue;
    }
    text_.erase(at, end - at);
    caret_ -= caret_ > at ? end - at : 0;
    at = beforeControls(at);  // one around it may have nothing between it now
  }
  anchor_ = caret_;
  return true;
}

std::pair<std::size_t, std::size_t> TextEditor::wordAround(std::size_t offset) const {
  std::size_t start = offset;
  std::size_t end = offset;
  while (start > 0 && isWordByte(text_[start - 1])) {
    --start;
  }
  while (end < text_.size() && isWordByte(text_[end])) {
    ++end;
  }
  // Several words, where the language has no spaces between them.
  const std::size_t first = start;
  for (const std::size_t next : wordStartsWithin(std::string_view{text_}.substr(start, end - start), wordLists_)) {
    if (first + next > offset) {
      end = first + next;
      break;
    }
    start = first + next;
  }
  return {start, end};
}

// Start of the word before `offset`: skip separators, then the word.
std::size_t TextEditor::previousWord(std::size_t offset) const {
  while (offset > 0 && !isWordByte(text_[previousBoundary(offset)])) {
    offset = previousBoundary(offset);
  }
  return offset > 0 ? wordAround(previousBoundary(offset)).first : 0;
}

// End of the word after `offset`: skip separators, then the word.
std::size_t TextEditor::nextWord(std::size_t offset) const {
  while (offset < text_.size() && !isWordByte(text_[offset])) {
    offset = nextBoundary(offset);
  }
  return offset < text_.size() ? wordAround(offset).second : offset;
}

bool TextEditor::backspace(bool word) {
  if (hasSelection()) {
    checkpoint(Group::None);
    eraseSelection();
    endGroup();
    return true;
  }
  if (!word) {
    const std::size_t to = beforeControls(caret_);
    return eraseCharacter(previousBoundary(to), to);
  }
  const std::size_t from = previousWord(caret_);
  if (from == caret_) {
    return false;
  }
  checkpoint(Group::None);
  endGroup();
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
  if (!word) {
    const std::size_t from = afterControls(caret_);
    return eraseCharacter(from, nextBoundary(from));
  }
  const std::size_t to = nextWord(caret_);
  if (to == caret_) {
    return false;
  }
  checkpoint(Group::None);
  endGroup();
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
  moveTo(word ? previousWord(caret_) : previousBoundary(beforeControls(caret_)), extend);
}

void TextEditor::moveRight(bool word, bool extend) {
  if (hasSelection() && !extend && !word) {
    moveTo(selectionEnd(), false);
    return;
  }
  moveTo(word ? nextWord(caret_) : nextBoundary(afterControls(caret_)), extend);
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
  if (caret_ == text_.size() || !isWordByte(text_[caret_])) {
    // Between words: select the single character (or nothing at the end).
    anchor_ = caret_;
    caret_ = nextBoundary(caret_);
    return;
  }
  std::tie(anchor_, caret_) = wordAround(caret_);
}

namespace {

// Rounding: a line's width, given to layout and back, may come out a little smaller.
constexpr float kRoomSlack = 0.01F;  // pixels

// The visual lines of one paragraph (no '\n' in it). Widths are in em until a line is done.
class ParagraphWrapper {
 public:
  ParagraphWrapper(const ShapedRun& run, std::size_t start, float pixelsPerEm, float maxWidth, TextDirection direction, std::vector<TextLine>& lines)
      : run_(run), start_(start), size_(pixelsPerEm), room_((maxWidth + kRoomSlack) / pixelsPerEm), direction_(directionOfLines(run, direction)), lines_(lines), lineStart_(start) {}

  void wrap() {
    // Greedy: a line ends behind the last piece that fits, and the next one starts there.
    std::size_t next = 0;
    std::size_t last = 0;      // the line can end before this piece; 0: nowhere yet
    float lastWidth = 0.0F;
    while (next < run_.pieces.size()) {
      const ShapedPiece& piece = run_.pieces[next];
      if (width_ + piece.body > room_) {
        if (last != 0) {
          endLine(start_ + run_.pieces[last - 1].end, lastWidth);
          next = std::exchange(last, 0);
          continue;
        }
        split(next);  // wider than a line on its own
      } else {
        width_ += piece.width;
      }
      ++next;
      if (piece.hyphen == 0.0F || width_ + piece.hyphen <= room_) {
        last = next;
        lastWidth = width_ + piece.hyphen;
      }
    }
    endLine(start_ + run_.boundaries.back(), width_);
  }

 private:
  void endLine(std::size_t end, float width) {
    TextLine line{.start = lineStart_, .end = end, .width = width * size_, .rtl = run_.rtl, .direction = direction_};
    if (!run_.levels.empty()) {
      const auto level = [this](std::size_t offset) { return run_.levels.begin() + static_cast<std::ptrdiff_t>(boundary(offset - start_)); };
      line.levels.assign(level(lineStart_), level(end));
    }
    lines_.push_back(std::move(line));
    lineStart_ = end;
    width_ = 0.0F;
  }

  // The paragraph's, which the characters of a line may not tell. Where all of it runs left
  // to right they do, and the lines keep what was asked for.
  static TextDirection directionOfLines(const ShapedRun& run, TextDirection asked) {
    if (run.rtl) {
      return TextDirection::RightToLeft;
    }
    return run.levels.empty() ? asked : TextDirection::LeftToRight;
  }

  // Which character starts at a byte of the paragraph.
  [[nodiscard]] std::size_t boundary(std::size_t offset) const {
    return static_cast<std::size_t>(std::ranges::lower_bound(run_.boundaries, offset) - run_.boundaries.begin());
  }

  // Adds a piece character by character, starting a line wherever the next does not fit.
  void split(std::size_t index) {
    const ShapedPiece& piece = run_.pieces[index];
    const std::size_t end = boundary(piece.end);
    float left = piece.body;  // spaces at the end always fit
    for (std::size_t i = boundary(index > 0 ? run_.pieces[index - 1].end : 0); i < end;) {
      float character = 0.0F;
      const std::size_t from = start_ + run_.boundaries[i];
      do {
        character += run_.advances[i++];
      } while (i < end && !run_.characterStarts[i]);
      if (left > kRoomSlack / size_ && width_ + character > room_ && from > lineStart_) {
        endLine(from, width_);
      }
      width_ += character;
      left -= character;
    }
  }

  const ShapedRun& run_;
  std::size_t start_;
  float size_;
  float room_;
  TextDirection direction_;  // of the lines
  std::vector<TextLine>& lines_;
  std::size_t lineStart_;
  float width_{0.0F};  // of the line so far
};

}  // namespace

std::vector<TextLine> wrapLines(SlugFont& font, std::string_view text, float pixelsPerEm,
                                float maxWidth, std::string_view features, std::span<const FontRange> fonts, TextDirection direction) {
  PLUM_ZONE_SCOPED;
  std::vector<TextLine> lines;
  for (std::size_t start = 0;;) {
    const std::size_t end = std::min(text.find('\n', start), text.size());
    const std::shared_ptr<const ShapedRun> run = font.shape(text.substr(start, end - start), features, fontsWithin(fonts, start, end), {direction});
    const float width = run->width * pixelsPerEm;
    if (maxWidth <= 0.0F || width <= maxWidth + kRoomSlack) {
      lines.push_back({.start = start, .end = end, .width = width, .rtl = run->rtl, .direction = direction});
    } else {
      ParagraphWrapper{*run, start, pixelsPerEm, maxWidth, direction, lines}.wrap();
    }
    if (end == text.size()) {
      return lines;
    }
    start = end + 1;
  }
}

float narrowestWrap(SlugFont& font, std::string_view text, float pixelsPerEm, std::string_view features,
                    std::span<const FontRange> fonts, TextDirection direction) {
  float widest = 0.0F;
  for (std::size_t start = 0; start <= text.size();) {
    const std::size_t end = std::min(text.find('\n', start), text.size());
    widest = std::max(widest, font.shape(text.substr(start, end - start), features, fontsWithin(fonts, start, end), {direction})->widestPiece);
    start = end + 1;
  }
  return widest * pixelsPerEm;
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
             std::string_view features, LineOrder order) {
  return font.shape(text, features, {}, order)->caretAt(std::min(offset, text.size())) * pixelsPerEm;
}

std::size_t offsetAtX(SlugFont& font, std::string_view text, float pixelsPerEm, float x,
                      std::string_view features, LineOrder order) {
  if (pixelsPerEm <= 0.0F) {
    return 0;
  }
  return font.shape(text, features, {}, order)->offsetAt(x / pixelsPerEm);
}

namespace textFilters {

bool digits(char32_t c) { return c >= U'0' && c <= U'9'; }
bool decimal(char32_t c) { return digits(c) || c == U'.' || c == U',' || c == U'-' || c == U'+'; }
bool hexDigits(char32_t c) {
  return digits(c) || (c >= U'a' && c <= U'f') || (c >= U'A' && c <= U'F') || c == U'#';
}

}  // namespace textFilters

}  // namespace plum
