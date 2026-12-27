// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "plum/text/slug_font_data.hpp"

namespace plum {

/// UTF-8 text with a caret and a selection, all positions byte offsets on code point
/// boundaries. Single-line by default; in multiline mode '\n' separates lines. The selection runs between `anchor` and `caret` (either order);
/// it is empty when they are equal. Pure logic: no input, rendering or clipboard.
class TextEditor {
 public:
  TextEditor() = default;
  explicit TextEditor(std::string text, bool multiline = false)
      : text_(std::move(text)), caret_(text_.size()), anchor_(caret_), multiline_(multiline) {}

  [[nodiscard]] bool multiline() const { return multiline_; }
  /// Switching to single-line does not change existing text.
  void setMultiline(bool multiline) { multiline_ = multiline; }

  [[nodiscard]] const std::string& text() const { return text_; }
  [[nodiscard]] std::size_t caret() const { return caret_; }
  [[nodiscard]] std::size_t anchor() const { return anchor_; }
  [[nodiscard]] bool hasSelection() const { return caret_ != anchor_; }
  [[nodiscard]] std::size_t selectionStart() const { return std::min(caret_, anchor_); }
  [[nodiscard]] std::size_t selectionEnd() const { return std::max(caret_, anchor_); }
  [[nodiscard]] std::string_view selectedText() const;

  /// Replaces the whole text; the caret goes to the end. Clears the undo history.
  void setText(std::string text);

  /// At most this many code points (0: no limit). Inserting more truncates what is
  /// inserted; existing text is not cut.
  void setMaxLength(std::size_t codepoints) { maxLength_ = codepoints; }
  /// Only code points `accepts` returns true for can be inserted (typed or pasted);
  /// others are dropped. Empty: everything. See textFilters for common ones.
  void setFilter(std::function<bool(char32_t)> accepts) { filter_ = std::move(accepts); }
  [[nodiscard]] std::size_t maxLength() const { return maxLength_; }

  /// The words of languages written without spaces between them, for moves, deletions and double
  /// clicks by word: SlugFont::wordLists() of the font it is shown in (text fields set them).
  void setWordLists(WordLists lists) { wordLists_ = std::move(lists); }

  /// Undo / redo of edits (text, caret and selection). Typing a word is one step (a space
  /// ends it), so is a run of Backspace or Delete presses; a paste or a word deletion is
  /// a step of its own; moving the caret ends the current step. Return true if anything
  /// changed. Keeps the last kMaxHistory steps.
  bool undo();
  bool redo();
  [[nodiscard]] bool canUndo() const { return !undo_.empty(); }
  [[nodiscard]] bool canRedo() const { return !redo_.empty(); }
  static constexpr std::size_t kMaxHistory = 200;

  /// Replaces the selection (or inserts at the caret). Line breaks ("\r\n", "\r", "\n")
  /// become '\n' in multiline mode and spaces otherwise; tabs become spaces and other
  /// control characters are dropped. Returns true if the text changed.
  bool insert(std::string_view utf8);
  bool insert(char32_t codepoint);

  /// Deletes the selection, or the code point (or word, with `word`) before / after the
  /// caret. Bidi controls between it and the caret stay, except a pair around nothing. Return true
  /// if the text changed.
  bool backspace(bool word = false);
  bool deleteForward(bool word = false);

  /// Caret movement; `extend` keeps the anchor (Shift), otherwise the selection collapses.
  /// Moving left/right with a selection and no `extend` jumps to its start/end. A step passes
  /// invisible bidi controls together with the character behind them.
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
  // Past the bidi controls beside `offset`.
  [[nodiscard]] std::size_t beforeControls(std::size_t offset) const;
  [[nodiscard]] std::size_t afterControls(std::size_t offset) const;
  bool eraseCharacter(std::size_t from, std::size_t to);
  // The word the character at `offset` is in, which is a letter: where it starts and ends.
  [[nodiscard]] std::pair<std::size_t, std::size_t> wordAround(std::size_t offset) const;
  [[nodiscard]] std::size_t previousWord(std::size_t offset) const;
  [[nodiscard]] std::size_t nextWord(std::size_t offset) const;
  bool eraseSelection();

  struct Snapshot {
    std::string text;
    std::size_t caret{};
    std::size_t anchor{};
  };
  enum class Group : std::uint8_t { None, Typing, Deleting };
  // Records the state before an edit, unless it continues the current group.
  void checkpoint(Group group);
  void endGroup() { group_ = Group::None; }

  std::string text_;
  std::size_t caret_{0};
  std::size_t anchor_{0};
  bool multiline_{false};
  std::size_t maxLength_{0};
  std::function<bool(char32_t)> filter_;
  WordLists wordLists_;
  std::vector<Snapshot> undo_;
  std::vector<Snapshot> redo_;
  Group group_{Group::None};
};

/// Whether a word starts at byte `offset` of `text`, as TextEditor's word moves and double
/// clicks see it without word lists (with them, also at wordStartsWithin()).
[[nodiscard]] bool startsWord(std::string_view text, std::size_t offset);

/// Common TextEditor / TextField filters.
namespace textFilters {
/// 0-9.
[[nodiscard]] bool digits(char32_t c);
/// 0-9, a sign and a decimal separator (. or ,): number entry.
[[nodiscard]] bool decimal(char32_t c);
/// 0-9, a-f, A-F and #: hex colors and codes.
[[nodiscard]] bool hexDigits(char32_t c);
}  // namespace textFilters

/// One visual line of wrapped text: bytes [start, end) of the text, without the '\n' of a
/// hard break. After a soft wrap the next line starts at `end`; after a hard break at
/// `end + 1`.
struct TextLine {
  std::size_t start{};
  std::size_t end{};
  float width{};    // pixels
  bool rtl{false};  // its paragraph's direction, also where the line has other words only
  /// How it is ordered when it is shaped on its own, as it is for drawing: see order().
  TextDirection direction{TextDirection::Auto};
  std::vector<std::uint8_t> levels{};  // empty in left-to-right paragraphs and unwrapped lines
  /// What SlugFont::shape(), layoutText(), caretX() and offsetAtX() take for the line's text,
  /// also without the spaces at its end. Valid as long as the line.
  [[nodiscard]] LineOrder order() const { return {.direction = direction, .levels = levels}; }
  friend bool operator==(const TextLine&, const TextLine&) = default;
};

/// Splits text into visual lines: at '\n', and (if maxWidth > 0) where the next word would
/// pass maxWidth. Lines break where Unicode's rules allow it (UAX #14): behind spaces and
/// hyphens, between Chinese, Japanese and Korean characters (but not before their closing
/// punctuation)..., never at a no-break space, and at a soft hyphen (U+00AD), which then
/// shows. Spaces at a line's end stay on it, also past maxWidth. A word wider than maxWidth
/// on its own is split between characters. Widths come from the shaped text, and the places
/// are kept with it: wrapping cached text only adds up its words. `fonts`: parts in other fonts,
/// in bytes of `text` (see SlugFont::shape). `direction`: of every paragraph in it; the lines
/// of one keep its direction and the order its characters have in it (TextLine::order()).
/// Always returns at least one line.
[[nodiscard]] std::vector<TextLine> wrapLines(SlugFont& font, std::string_view text,
                                              float pixelsPerEm, float maxWidth,
                                              std::string_view features = {},
                                              std::span<const FontRange> fonts = {},
                                              TextDirection direction = TextDirection::Auto);

/// The smallest maxWidth (pixels) at which wrapLines() splits no word: its widest one.
[[nodiscard]] float narrowestWrap(SlugFont& font, std::string_view text, float pixelsPerEm,
                                  std::string_view features = {}, std::span<const FontRange> fonts = {},
                                  TextDirection direction = TextDirection::Auto);

/// Index of the line showing the caret at `offset` (at a soft wrap: the next line's start).
[[nodiscard]] std::size_t lineOf(const std::vector<TextLine>& lines, std::size_t offset);

/// Horizontal caret position (pixels) of byte offset `offset` in single-line `text`, from
/// the same shaping as layoutText (inside a ligature the carets are spread over it).
[[nodiscard]] float caretX(SlugFont& font, std::string_view text, float pixelsPerEm,
                           std::size_t offset, std::string_view features = {}, LineOrder order = {});

/// The byte offset whose caret position is closest to `x` (pixels from the text start).
[[nodiscard]] std::size_t offsetAtX(SlugFont& font, std::string_view text,
                                    float pixelsPerEm, float x, std::string_view features = {},
                                    LineOrder order = {});

}  // namespace plum
