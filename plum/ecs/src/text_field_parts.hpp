// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal: where a text field's text, lines and caret are, for what draws, scrolls and
// describes fields.

#include <optional>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "plum/ecs/text_field.hpp"

namespace plum::detail {

/// A field's options and state together, to read...
struct FieldView {
  const TextField& options;
  const TextFieldState& state;
  float size;  // of the text: the options', or the theme's
};
/// ... and to change.
struct FieldEdit {
  TextField& options;
  TextFieldState& state;
  float size;

  operator FieldView() const { return {options, state, size}; }
};
[[nodiscard]] float fieldTextSize(const flecs::world& world, const TextField& options);
[[nodiscard]] std::optional<FieldView> viewField(flecs::entity entity);
/// With the text code may have set since taken over (syncText).
[[nodiscard]] std::optional<FieldEdit> editField(flecs::entity entity);

/// Makes TextField::text and the editor's text the same again after one of them changed; if
/// both did, TextField::text wins.
void syncText(FieldEdit field);

/// The scrollbar thumb of a multi-line field in its local space (left, top, width,
/// height); zero size when the text fits.
[[nodiscard]] glm::vec4 textFieldScrollbarThumb(FieldView field, glm::vec2 rectSize);
/// Whether a multi-line field can scroll its text by `dy` (> 0: down) from where it is.
[[nodiscard]] bool textFieldCanScroll(FieldView field, float dy);

/// The text as drawn: the typed text, one bullet (U+2022) per character in password fields,
/// or the text with what an input method is composing in place of the selection. Lines,
/// carets and clicks of the field work on it.
[[nodiscard]] std::string_view textFieldDisplayText(FieldView field);
/// Converts a byte offset of the typed text to the displayed text, and back.
[[nodiscard]] std::size_t textFieldToDisplay(FieldView field, std::size_t offset);
[[nodiscard]] std::size_t textFieldFromDisplay(FieldView field, std::size_t offset);

/// The visual lines of the displayed text: those of the last update, or new ones when code
/// changed the text's length since (a handler that ran after the fields).
[[nodiscard]] std::vector<TextLine> textFieldLines(FieldView field);
/// The caret in the displayed text (while composing: the input method's).
[[nodiscard]] std::size_t textFieldShownCaret(FieldView field);
/// Which of `lines` (the displayed text's) shows the caret.
[[nodiscard]] std::size_t textFieldCaretLine(FieldView field, const std::vector<TextLine>& lines);
/// The caret's rectangle in the field's local space (left, top, width, height), kept inside
/// the field; unset before the field's first update.
[[nodiscard]] std::optional<glm::vec4> textFieldCaretRect(FieldView field, glm::vec2 rectSize);

/// Where a visual line of the field starts, in pixels from the left of the text area (its
/// alignment; 0 for lines wider than the field). `order`: the line's (TextLine::order()). Needs
/// the field's font (after an update).
[[nodiscard]] float textFieldLineStart(FieldView field, std::string_view line, LineOrder order = {});

/// Distance between baselines of a field's lines, in pixels.
[[nodiscard]] float textFieldLineHeight(const TextField& options, float size, const SlugFontData& font);
/// Top of the first visual line in the field's local space (after scrolling).
[[nodiscard]] float textFieldTextTop(FieldView field, const SlugFontData& font,
                                     glm::vec2 rectSize);

/// Puts the caret and the selection's start at offsets of the displayed text, as the user's
/// selecting does. `lineEnd`: the caret stays at the end of a line that wraps there. Nothing
/// while an input method composes.
void selectInField(FieldEdit field, std::size_t anchor, std::size_t caret, bool lineEnd);
/// Puts `text` in place of the selection, or at the caret, as pasting does (what the field
/// accepts of it). Returns whether the text changed: tell with TextChanged. Nothing while an
/// input method composes.
bool insertInField(FieldEdit field, std::string_view text);

}  // namespace plum::detail
