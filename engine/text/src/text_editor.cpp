#include "engine/text/text_editor.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>

#include "engine/text/utf8.hpp"

namespace engine {
namespace {

bool isContinuation(char c) { return (static_cast<std::uint8_t>(c) & 0xC0U) == 0x80U; }

// Letters, digits and anything outside ASCII count as word characters; ASCII spaces and
// punctuation separate words.
bool isWordByte(char c) {
  const auto b = static_cast<std::uint8_t>(c);
  return b >= 0x80U || std::isalnum(b) != 0 || b == '_';
}

float advanceOf(const SlugFontData& font, char32_t c, float pixelsPerEm) {
  const SlugGlyph* glyph = font.find(c);
  if (glyph == nullptr) {
    glyph = font.find(U'\0');
  }
  return glyph != nullptr ? glyph->advance * pixelsPerEm : 0.0F;
}

}  // namespace

std::string_view TextEditor::selectedText() const {
  return std::string_view{text_}.substr(selectionStart(), selectionEnd() - selectionStart());
}

void TextEditor::setText(std::string text) {
  text_ = std::move(text);
  caret_ = text_.size();
  anchor_ = caret_;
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
    } else if (c >= 0x20 && c != 0x7F) {
      appendUtf8(clean, c);
    }
  }
  const bool erased = eraseSelection();
  if (clean.empty()) {
    return erased;
  }
  text_.insert(caret_, clean);
  caret_ += clean.size();
  anchor_ = caret_;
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
  if (eraseSelection()) {
    return true;
  }
  const std::size_t from = word ? previousWord(caret_) : previousBoundary(caret_);
  if (from == caret_) {
    return false;
  }
  text_.erase(from, caret_ - from);
  caret_ = from;
  anchor_ = from;
  return true;
}

bool TextEditor::deleteForward(bool word) {
  if (eraseSelection()) {
    return true;
  }
  const std::size_t to = word ? nextWord(caret_) : nextBoundary(caret_);
  if (to == caret_) {
    return false;
  }
  text_.erase(caret_, to - caret_);
  return true;
}

void TextEditor::moveTo(std::size_t offset, bool extend) {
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
  anchor_ = 0;
  caret_ = text_.size();
}

void TextEditor::selectWordAt(std::size_t offset) {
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

std::vector<TextLine> wrapLines(const SlugFontData& font, std::string_view text,
                                float pixelsPerEm, float maxWidth) {
  std::vector<TextLine> lines;
  TextLine line{};
  // Last place a soft wrap may happen on this line: after a run of spaces.
  std::size_t breakAt = 0;
  float widthAtBreak = 0.0F;
  bool haveBreak = false;

  std::size_t offset = 0;
  while (offset < text.size()) {
    std::size_t next = offset + 1;
    while (next < text.size() && isContinuation(text[next])) {
      ++next;
    }
    const char32_t c = decodeUtf8(text.substr(offset, next - offset)).front();
    if (c == U'\n') {
      line.end = offset;
      lines.push_back(line);
      line = {.start = next};
      haveBreak = false;
      offset = next;
      continue;
    }
    const float advance = advanceOf(font, c, pixelsPerEm);
    const bool fits = maxWidth <= 0.0F || line.width + advance <= maxWidth || c == U' ';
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
    if (c == U' ' && (offset >= text.size() || text[offset] != ' ')) {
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

float caretX(const SlugFontData& font, std::string_view text, float pixelsPerEm,
             std::size_t offset) {
  float x = 0.0F;
  for (const char32_t c : decodeUtf8(text.substr(0, std::min(offset, text.size())))) {
    x += advanceOf(font, c, pixelsPerEm);
  }
  return x;
}

std::size_t offsetAtX(const SlugFontData& font, std::string_view text, float pixelsPerEm,
                      float x) {
  float pen = 0.0F;
  std::size_t offset = 0;
  while (offset < text.size()) {
    std::size_t next = offset + 1;
    while (next < text.size() && isContinuation(text[next])) {
      ++next;
    }
    const char32_t c = decodeUtf8(text.substr(offset, next - offset)).front();
    const float advance = advanceOf(font, c, pixelsPerEm);
    if (x < pen + (advance * 0.5F)) {
      return offset;  // closer to this character's left edge
    }
    pen += advance;
    offset = next;
  }
  return text.size();
}

}  // namespace engine
