#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "engine/assets/font_cache.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/platform/clipboard.hpp"
#include "engine/platform/window.hpp"
#include "engine/render/renderer.hpp"
#include "engine/text/text_editor.hpp"

namespace engine {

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
/// Multi-line fields wrap at their inner width (at spaces; overlong words are split) and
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
  /// `engine::textFilters::digits`, or any `bool(char32_t)` callable.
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
  float lastActivity{0.0F};            // seconds of the last edit or caret move
  bool caretVisible{false};
  bool dragging{false};
  float lastPressTime{-1.0F};          // for double clicks
  bool revealCaret{true};              // scroll to the caret on the next update
  std::string masked{};                // password fields: the bullets drawn instead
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
                      const PointerState& pointer, float seconds, const IRenderer& renderer,
                      flecs::entity root = {});

/// The scrollbar thumb of a multi-line field in its local space (left, top, width,
/// height); zero size when the text fits.
[[nodiscard]] glm::vec4 textFieldScrollbarThumb(const TextField& field, glm::vec2 rectSize);
/// Whether a multi-line field can scroll its text by `dy` (> 0: down) from where it is.
[[nodiscard]] bool textFieldCanScroll(const TextField& field, float dy);

/// The text as drawn: the typed text, or one bullet (U+2022) per character in password
/// fields. Lines, carets and clicks of the field work on it.
[[nodiscard]] std::string_view textFieldDisplayText(const TextField& field);
/// Converts a byte offset of the typed text to the displayed text, and back.
[[nodiscard]] std::size_t textFieldToDisplay(const TextField& field, std::size_t offset);
[[nodiscard]] std::size_t textFieldFromDisplay(const TextField& field, std::size_t offset);

/// Where a visual line of the field starts, in pixels from the left of the text area (its
/// alignment; 0 for lines wider than the field). Needs the field's font (after an update).
[[nodiscard]] float textFieldLineStart(const TextField& field, std::string_view line);

/// Distance between baselines of a field's lines, in pixels.
[[nodiscard]] float textFieldLineHeight(const TextField& field, const SlugFontData& font);
/// Top of the first visual line in the field's local space (after scrolling).
[[nodiscard]] float textFieldTextTop(const TextField& field, const SlugFontData& font,
                                     glm::vec2 rectSize);

}  // namespace engine
