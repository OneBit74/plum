#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include "engine/text/slug_font_data.hpp"

namespace engine {

/// Single-line UTF-8 text with a caret and a selection, all positions byte offsets on
/// code point boundaries. The selection runs between `anchor` and `caret` (either order);
/// it is empty when they are equal. Pure logic: no input, rendering or clipboard.
class TextEditor {
 public:
  TextEditor() = default;
  explicit TextEditor(std::string text) : text_(std::move(text)), caret_(text_.size()), anchor_(caret_) {}

  [[nodiscard]] const std::string& text() const { return text_; }
  [[nodiscard]] std::size_t caret() const { return caret_; }
  [[nodiscard]] std::size_t anchor() const { return anchor_; }
  [[nodiscard]] bool hasSelection() const { return caret_ != anchor_; }
  [[nodiscard]] std::size_t selectionStart() const { return std::min(caret_, anchor_); }
  [[nodiscard]] std::size_t selectionEnd() const { return std::max(caret_, anchor_); }
  [[nodiscard]] std::string_view selectedText() const;

  /// Replaces the whole text; the caret goes to the end.
  void setText(std::string text);

  /// Replaces the selection (or inserts at the caret). Line breaks become spaces and other
  /// control characters are dropped, since this is a single line. Returns true if the text
  /// changed.
  bool insert(std::string_view utf8);
  bool insert(char32_t codepoint);

  /// Deletes the selection, or the code point (or word, with `word`) before / after the
  /// caret. Return true if the text changed.
  bool backspace(bool word = false);
  bool deleteForward(bool word = false);

  /// Caret movement; `extend` keeps the anchor (Shift), otherwise the selection collapses.
  /// Moving left/right with a selection and no `extend` jumps to its start/end.
  void moveLeft(bool word, bool extend);
  void moveRight(bool word, bool extend);
  void moveHome(bool extend);
  void moveEnd(bool extend);
  /// Places the caret at `offset` (snapped to a code point boundary).
  void moveTo(std::size_t offset, bool extend);
  void selectAll();
  /// Selects the word around `offset` (for double clicks).
  void selectWordAt(std::size_t offset);

 private:
  [[nodiscard]] std::size_t previousBoundary(std::size_t offset) const;
  [[nodiscard]] std::size_t nextBoundary(std::size_t offset) const;
  [[nodiscard]] std::size_t previousWord(std::size_t offset) const;
  [[nodiscard]] std::size_t nextWord(std::size_t offset) const;
  bool eraseSelection();

  std::string text_;
  std::size_t caret_{0};
  std::size_t anchor_{0};
};

/// Horizontal pen position (pixels) of byte offset `offset` in single-line `text`, using
/// the same advances as layoutText.
[[nodiscard]] float caretX(const SlugFontData& font, std::string_view text, float pixelsPerEm,
                           std::size_t offset);

/// The byte offset whose caret position is closest to `x` (pixels from the text start).
[[nodiscard]] std::size_t offsetAtX(const SlugFontData& font, std::string_view text,
                                    float pixelsPerEm, float x);

}  // namespace engine
