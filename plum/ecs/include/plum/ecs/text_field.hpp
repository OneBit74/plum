// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/assets/font_cache.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/platform/clipboard.hpp"
#include "plum/platform/window.hpp"
#include "plum/render/renderer.hpp"
#include "plum/text/text_editor.hpp"

namespace plum {

/// An editable text field, single-line (default) or multi-line. The entity must be laid out
/// so it has a LayoutRect. Without a BoxVisual of its own it gets one in the theme's Field
/// color with Control corners (Themed); give it a BoxVisual for another background. Its fit size
/// comes from the placeholder width (multi-line: at most 12 em; the placeholder wraps) and
/// `rows` lines (plus padding), never from the typed text, which scrolls inside instead. Adding the component also adds Interactive,
/// Focusable and AcceptsText.
///
/// Keys while focused: Left/Right (Ctrl: by word, Shift: select), Home/End (multi-line:
/// visual line; Ctrl: whole text), Up/Down (multi-line), Backspace / Delete (Ctrl: by
/// word), Ctrl+A, Ctrl+C / Ctrl+X / Ctrl+V, Escape (clears the selection). Enter emits
/// TextSubmitted in single-line fields and inserts a line break in multi-line ones, where
/// Ctrl+Enter submits. Mouse: click places the caret, drag selects, double click selects a
/// word. Every edit emits TextChanged on the entity.
///
/// Multi-line fields wrap at their inner width (see wrapLines(); overlong words are split) and
/// scroll vertically: they follow the caret after edits and caret moves, and scroll by
/// the wheel and by a scrollbar in the right padding (drag the thumb, press beside it to
/// page) when the text is taller than the field. Single-line fields scroll horizontally.
struct TextField {
  std::string fontPath{};  // like TextVisual: path, else `font`, else the default font
  FontHandle font{};
  float size{16.0F};  // pixels per em
  std::string placeholder{};
  bool multiline{false};
  int rows{1};  // visible lines used for the fit height (multi-line fields)
  glm::vec2 padding{8.0F, 5.0F};
  // Colors; unset ones come from the theme (Text, TextDim, Selection, Text).
  std::optional<glm::vec4> color{};
  std::optional<glm::vec4> placeholderColor{};
  std::optional<glm::vec4> selectionColor{};
  std::optional<glm::vec4> caretColor{};
  std::optional<glm::vec4> scrollbarColor{};  // multi-line fields; unset: the theme's
  std::string features{};  // OpenType features for text and placeholder (see Text::features)
  /// Line alignment inside the field (Start: right for right-to-left lines). Lines wider
  /// than the field start at the left and scroll.
  TextAlign align{TextAlign::Start};
  std::size_t maxLength{0};  // at most this many characters (code points); 0: no limit
  /// Which characters can be typed or pasted (others are dropped); empty: all. E.g.
  /// `plum::textFilters::digits`, or any `bool(char32_t)` callable.
  std::function<bool(char32_t)> accepts{};
  /// Shows one bullet per character and refuses copy and cut. Single-line only (the
  /// update sets `multiline` back to false).
  bool password{false};

  // Editing and view state, maintained by the text field system.
  TextEditor editor{};
  std::vector<TextLine> lines{};       // visual lines of the last update
  std::shared_ptr<SlugFont> fontData{};
  float wrapWidth{0.0F};               // inner width multi-line text wraps at
  glm::vec2 scroll{0.0F};              // pixels the text is shifted left / up
  float goalX{-1.0F};                  // column kept by Up/Down; negative when unset
  static constexpr std::size_t kNoLineEnd = static_cast<std::size_t>(-1);
  std::size_t caretLineEnd{kNoLineEnd};  // the caret, when it stands at the end of a line that
                                         // wraps there, not at the start of the next
  double lastActivity{0.0};            // seconds of the last edit or caret move
  bool caretVisible{false};
  bool dragging{false};
  double lastPressTime{-1.0};          // for double clicks
  bool revealCaret{true};              // scroll to the caret on the next update
  std::string shown{};                 // what is drawn when that is not the text: a password
                                       // field's bullets, or the text with `composition` in it
  std::string composition{};           // text an input method is composing at the caret
  std::size_t compositionCaret{0};     // the input method's caret in it (bytes)
  std::size_t clauseStart{0};          // the clause of it being converted (equal: none)
  std::size_t clauseEnd{0};
  float scrollRange{0.0F};             // how far a multi-line field can scroll (>= 0)
  bool barActive{false};               // scrollbar hovered or dragged: drawn wider
  bool barDragging{false};
  float barGrab{0.0F};                 // pointer - thumb top at the press

  [[nodiscard]] const std::string& text() const { return editor.text(); }
};

/// Events emitted on the text field's entity.
struct TextChanged {};
struct TextSubmitted {};

/// Registers TextField and its events, and the observers that apply KeyInput/TextInput to
/// focused fields. `clipboard` may be null (copy and paste then do nothing); it must
/// outlive the world.
void registerTextFieldComponents(flecs::world& world, IClipboard* clipboard);

/// Per frame, after FocusManager::update(): wraps the text, places the caret and selection
/// from the mouse, blinks the caret and scrolls to keep it in view. With `root` (several
/// windows: the pointer is one window's), only the fields under it.
void updateTextFields(flecs::world& world, const PointerInteraction& interaction,
                      const PointerState& pointer, double seconds, const IRenderer& renderer,
                      flecs::entity root = {});

/// The scrollbar thumb of a multi-line field in its local space (left, top, width,
/// height); zero size when the text fits.
[[nodiscard]] glm::vec4 textFieldScrollbarThumb(const TextField& field, glm::vec2 rectSize);
/// Whether a multi-line field can scroll its text by `dy` (> 0: down) from where it is.
[[nodiscard]] bool textFieldCanScroll(const TextField& field, float dy);

/// The text as drawn: the typed text, one bullet (U+2022) per character in password fields,
/// or the text with what an input method is composing in place of the selection. Lines,
/// carets and clicks of the field work on it.
[[nodiscard]] std::string_view textFieldDisplayText(const TextField& field);
/// Converts a byte offset of the typed text to the displayed text, and back.
[[nodiscard]] std::size_t textFieldToDisplay(const TextField& field, std::size_t offset);
[[nodiscard]] std::size_t textFieldFromDisplay(const TextField& field, std::size_t offset);

/// The visual lines of the displayed text: those of the last update, or new ones when code
/// changed the text's length since (a handler that ran after the fields).
[[nodiscard]] std::vector<TextLine> textFieldLines(const TextField& field);
/// The caret in the displayed text (while composing: the input method's).
[[nodiscard]] std::size_t textFieldShownCaret(const TextField& field);
/// Which of `lines` (the displayed text's) shows the caret.
[[nodiscard]] std::size_t textFieldCaretLine(const TextField& field, const std::vector<TextLine>& lines);
/// The caret's rectangle in the field's local space (left, top, width, height), kept inside
/// the field; unset before the field's first update.
[[nodiscard]] std::optional<glm::vec4> textFieldCaretRect(const TextField& field, glm::vec2 rectSize);

/// Where a visual line of the field starts, in pixels from the left of the text area (its
/// alignment; 0 for lines wider than the field). Needs the field's font (after an update).
[[nodiscard]] float textFieldLineStart(const TextField& field, std::string_view line);

/// Distance between baselines of a field's lines, in pixels.
[[nodiscard]] float textFieldLineHeight(const TextField& field, const SlugFontData& font);
/// Top of the first visual line in the field's local space (after scrolling).
[[nodiscard]] float textFieldTextTop(const TextField& field, const SlugFontData& font,
                                     glm::vec2 rectSize);

namespace detail {
/// Puts the caret and the selection's start at offsets of the displayed text, as the user's
/// selecting does. `lineEnd`: the caret stays at the end of a line that wraps there. Nothing
/// while an input method composes.
void selectInField(TextField& field, std::size_t anchor, std::size_t caret, bool lineEnd);
/// Puts `text` in place of the selection, or at the caret, as pasting does (what the field
/// accepts of it). Returns whether the text changed: tell with TextChanged. Nothing while an
/// input method composes.
bool insertInField(TextField& field, std::string_view text);
}  // namespace detail

}  // namespace plum
