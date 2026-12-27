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
  /// What is typed; set it to show another text (the caret goes to its end and the undo
  /// history starts anew). Follows every edit, so it can be bound: `bind(e, &TextField::text,
  /// name)`.
  std::string text{};
  std::string fontPath{};  // like TextVisual: path, else `font`, else the default font
  FontHandle font{};
  float textSize{0.0F};  // pixels per em; 0: the theme's textSize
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
  /// Of every paragraph, the placeholder's too, as in TextVisual. An empty right-to-left field
  /// has its caret at the right edge.
  TextDirection direction{TextDirection::Auto};
  std::size_t maxLength{0};  // at most this many characters (code points); 0: no limit
  /// Which characters can be typed or pasted (others are dropped); empty: all. E.g.
  /// `plum::textFilters::digits`, or any `bool(char32_t)` callable.
  std::function<bool(char32_t)> accepts{};
  /// Shows one bullet per character and refuses copy and cut. Single-line only (the
  /// update sets `multiline` back to false).
  bool password{false};
  /// The text can be selected and copied but not changed by the user (your code still can). Every
  /// key that would change it bubbles on, so Ctrl+Z reaches the program. Such a field fits its
  /// text, wrapped lines included (`rows` is the least), and has no AcceptsText.
  bool readOnly{false};
  /// Parts of `text` in other colors or underlined, e.g. the keywords of code; their fonts and
  /// addresses are for TextVisual. They stay where they are when the text changes: set them again
  /// in a TextChanged handler. Not shown in password fields.
  std::vector<TextSpan> spans{};
};

/// The caret, selection and undo history of a TextField, and what it shows. Added with the
/// TextField and kept by it, so it survives `set<TextField>(...)`. `editor` can be used from
/// code (`selectAll()`, `moveTo()`, `undo()`; TextField::text follows); the rest is for reading.
struct TextFieldState {
  TextEditor editor{};
  std::string synced{};                // the text `editor` and TextField::text last agreed on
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
};

/// Events emitted on the text field's entity.
struct TextChanged {};
struct TextSubmitted {};

}  // namespace plum
