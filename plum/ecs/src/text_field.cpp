// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/text_field.hpp"

#include "text_field_parts.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

#include "plum/core/profiling.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/theme.hpp"
#include "double_click.hpp"
#include "entity_tree_walk.hpp"
#include "given_by_widget.hpp"

namespace plum {

using namespace detail;

namespace {

constexpr float kBlinkPeriod = 1.0F;

// World singleton: services the text field observers need.
struct TextFieldServices {
  IClipboard* clipboard{};
};

bool composing(FieldView field) { return !field.state.composition.empty(); }

// Keeps `shown` in step with the text: bullets in password fields; while an input method
// composes, the text with the composition in place of the selection.
void updateShown(FieldEdit field) {
  field.state.shown.clear();
  if (field.options.password) {
    for (const char c : field.state.editor.text()) {
      if ((static_cast<unsigned char>(c) & 0xC0U) != 0x80U) {
        field.state.shown += "\xE2\x80\xA2";  // U+2022 BULLET
      }
    }
  } else if (composing(field)) {
    const TextEditor& e = field.state.editor;
    field.state.shown.append(e.text(), 0, e.selectionStart());
    field.state.shown += field.state.composition;
    field.state.shown.append(e.text(), e.selectionEnd());
  }
}

// Marks the field as just used: the caret stays solid for a moment. Anything but Up/Down
// also forgets the column Up/Down keep.
void touch(FieldEdit field, bool keepGoal = false) {
  syncText(field);
  updateShown(field);
  field.state.lastActivity = -1.0F;
  field.state.revealCaret = true;
  if (field.state.caretLineEnd != field.state.editor.caret()) {
    field.state.caretLineEnd = TextFieldState::kNoLineEnd;  // it went elsewhere
  }
  if (!keepGoal) {
    field.state.goalX = -1.0F;
  }
}

// Puts what is being composed into the text, as if the input method had committed it.
void commitComposition(flecs::entity entity, FieldEdit field) {
  if (!composing(field)) {
    return;
  }
  const std::string text = std::exchange(field.state.composition, {});
  field.state.compositionCaret = field.state.clauseStart = field.state.clauseEnd = 0;
  const bool changed = field.state.editor.insert(text);
  touch(field);
  if (changed) {
    entity.emit<TextChanged>();
  }
}

void compose(FieldEdit field, const TextComposition& composition) {
  if (field.options.password || field.options.readOnly || (!composing(field) && composition.text.empty())) {
    return;
  }
  field.state.composition = composition.text;
  field.state.compositionCaret = std::min(composition.caret, composition.text.size());
  field.state.clauseEnd = std::min(composition.clauseEnd, composition.text.size());
  field.state.clauseStart = std::min(composition.clauseStart, field.state.clauseEnd);
  touch(field);
}

// Visual lines (offsets into the displayed text) for the current text (re-wrapped, since
// edits in this frame may have changed it since the last update).
std::vector<TextLine> currentLines(FieldView field) {
  const std::string_view shown = textFieldDisplayText(field);
  if (field.state.fontData == nullptr) {
    return {TextLine{0, shown.size(), 0.0F}};
  }
  return wrapLines(*field.state.fontData, shown, field.size,
                   field.options.multiline && !field.options.password ? field.state.wrapWidth : 0.0F, field.options.features, {}, field.options.direction);
}

std::string_view lineText(FieldView field, const TextLine& line) {
  return textFieldDisplayText(field).substr(line.start, line.end - line.start);
}

// The caret's x within the text area (its visual line's alignment included).
float caretXInLine(FieldView field, const std::vector<TextLine>& lines) {
  const std::size_t shown = textFieldShownCaret(field);
  const TextLine& line = lines[textFieldCaretLine(field, lines)];
  const std::string_view text = lineText(field, line);
  return textFieldLineStart(field, text, line.order()) +
         caretX(*field.state.fontData, text, field.size, shown - line.start, field.options.features, line.order());
}

bool wrapsAfter(const std::vector<TextLine>& lines, std::size_t index) {
  return index + 1 < lines.size() && lines[index + 1].start == lines[index].end;
}

// Moves the caret to `offset` on visual line `index`: where that wraps without a space, its
// end is also the start of the next line, and the caret stays on the line meant.
void moveOnLine(FieldEdit field, const std::vector<TextLine>& lines, std::size_t index, std::size_t offset, bool extend) {
  field.state.editor.moveTo(offset, extend);
  const bool atEnd = wrapsAfter(lines, index) && textFieldToDisplay(field, offset) == lines[index].end;
  field.state.caretLineEnd = atEnd ? offset : TextFieldState::kNoLineEnd;
}

// The typed-text offset nearest to `x` on a visual line.
std::size_t offsetInLine(FieldView field, const TextLine& line, float x) {
  const std::string_view text = lineText(field, line);
  return textFieldFromDisplay(
      field, line.start + offsetAtX(*field.state.fontData, text, field.size, x - textFieldLineStart(field, text, line.order()),
                                    field.options.features, line.order()));
}

// End of a visual line for End: before the space a soft wrap broke after, so the caret
// stays on this line.
std::size_t visualLineEnd(FieldView field, const std::vector<TextLine>& lines, std::size_t index) {
  const TextLine& line = lines[index];
  std::size_t end = line.end;
  const std::string_view text = lineText(field, line);
  if (wrapsAfter(lines, index) && withoutTrailingSpaces(text).size() < text.size()) {
    do {
      --end;
    } while ((static_cast<unsigned char>(text[end - line.start]) & 0xC0U) == 0x80U);
  }
  return textFieldFromDisplay(field, end);
}

void moveVertically(FieldEdit field, int direction, bool extend) {
  if (field.state.fontData == nullptr) {
    return;
  }
  TextEditor& e = field.state.editor;
  const std::vector<TextLine> lines = currentLines(field);
  const std::size_t line = textFieldCaretLine(field, lines);
  if (field.state.goalX < 0.0F) {
    field.state.goalX = caretXInLine(field, lines);
  }
  if (direction < 0 && line == 0) {
    e.moveTo(0, extend);  // past the first line: text start, and the column is forgotten
    touch(field);
    return;
  }
  if (direction > 0 && line + 1 >= lines.size()) {
    e.moveTo(field.state.editor.text().size(), extend);  // past the last line: text end
    touch(field);
    return;
  }
  {
    const std::size_t target = direction < 0 ? line - 1 : line + 1;
    moveOnLine(field, lines, target,
               std::min(offsetInLine(field, lines[target], field.state.goalX), visualLineEnd(field, lines, target)), extend);
  }
  touch(field, /*keepGoal=*/true);
}

// Moves the caret to the start or end of its visual line (or of the whole text).
void moveToLineEdge(FieldEdit field, bool home, bool wholeText, bool extend) {
  TextEditor& e = field.state.editor;
  if (!field.options.multiline || wholeText || field.state.fontData == nullptr) {
    home ? e.moveHome(extend) : e.moveEnd(extend);
    return;
  }
  const std::vector<TextLine> lines = currentLines(field);
  const std::size_t line = textFieldCaretLine(field, lines);
  moveOnLine(field, lines, line, home ? lines[line].start : visualLineEnd(field, lines, line), extend);
}

// Erases the selection, else to the start or end of the caret's visual line; at that edge
// already, the character beyond it (the line break).
bool eraseToLineEdge(FieldEdit field, bool backward) {
  TextEditor& e = field.state.editor;
  if (!e.hasSelection()) {
    moveToLineEdge(field, backward, false, true);
  }
  return backward || e.hasSelection() ? e.backspace() : e.deleteForward();
}

// Word moves and double clicks see the words that lines break between.
void useWordsOfFont(FieldEdit field) {
  if (field.state.fontData != nullptr) {
    field.state.editor.setWordLists(field.state.fontData->wordLists());
  }
}

// What a field did with a key.
enum class KeyUse : std::uint8_t {
  Unused,   // the key bubbles to the field's ancestors
  Used,     // nothing left to do
  Moved,    // the caret or the selection (may have) moved
  Changed,  // the text changed
};
KeyUse edited(bool changed) { return changed ? KeyUse::Changed : KeyUse::Moved; }

// A key with what its modifiers mean in the world's ShortcutStyle.
struct FieldKey {
  const KeyEvent& event;
  bool mac;
  bool command;   // Ctrl, or Cmd
  bool word;      // Ctrl, or Option
  bool lineJump;  // Cmd+arrows, Cmd+Backspace
  bool extend;    // Shift: the selection
};

// A Mac's Ctrl+A/E/K: line start, line end, erase to the line's end.
bool isMacLineKey(const FieldKey& key) {
  const KeyModifiers& held = key.event.modifiers;
  return key.mac && held.control && !held.super && !held.alt &&
         (key.event.key == Key::A || key.event.key == Key::E || key.event.key == Key::K);
}
KeyUse macLineKey(FieldEdit field, const FieldKey& key) {
  if (key.event.key == Key::K) {
    return edited(eraseToLineEdge(field, false));
  }
  moveToLineEdge(field, key.event.key == Key::A, false, key.extend);
  return KeyUse::Moved;
}

KeyUse sideKey(FieldEdit field, const FieldKey& key) {
  const bool left = key.event.key == Key::Left;
  if (key.lineJump) {
    moveToLineEdge(field, left, false, key.extend);
  } else if (left) {
    field.state.editor.moveLeft(key.word, key.extend);
  } else {
    field.state.editor.moveRight(key.word, key.extend);
  }
  return KeyUse::Moved;
}

KeyUse verticalKey(FieldEdit field, const FieldKey& key) {
  const bool up = key.event.key == Key::Up;
  if (key.lineJump) {  // Cmd+Up/Down: start or end of the text
    moveToLineEdge(field, up, true, key.extend);
    return KeyUse::Moved;
  }
  if (!field.options.multiline) {
    return KeyUse::Unused;
  }
  moveVertically(field, up ? -1 : 1, key.extend);
  return KeyUse::Used;  // it remembers the column, which Moved would forget
}

KeyUse eraseKey(FieldEdit field, const FieldKey& key) {
  const bool backward = key.event.key == Key::Backspace;
  if (key.lineJump) {  // Cmd+Backspace/Delete: to the line's start/end
    return edited(eraseToLineEdge(field, backward));
  }
  return edited(backward ? field.state.editor.backspace(key.word) : field.state.editor.deleteForward(key.word));
}

KeyUse enterKey(flecs::entity entity, FieldEdit field, const FieldKey& key) {
  if (field.options.multiline && !key.command) {
    return edited(field.state.editor.insert(U'\n'));
  }
  if (key.event.action == KeyAction::Press) {
    entity.emit<TextSubmitted>();
  }
  return KeyUse::Used;
}

// Copy, cut and paste.
KeyUse clipboardKey(flecs::entity entity, FieldEdit field, const FieldKey& key) {
  const TextFieldServices* services = entity.world().try_get<TextFieldServices>();
  IClipboard* clipboard = services != nullptr ? services->clipboard : nullptr;
  if (clipboard == nullptr) {
    return KeyUse::Used;
  }
  TextEditor& e = field.state.editor;
  if (key.event.key == Key::V) {
    return edited(e.insert(clipboard->clipboardText()));
  }
  if (e.hasSelection() && !field.options.password) {  // passwords are not copied out
    clipboard->setClipboardText(e.selectedText());
    if (key.event.key == Key::X) {
      return edited(e.backspace());
    }
  }
  return KeyUse::Moved;
}

// The keys of a field nobody can edit: those that move the caret, select and copy.
bool worksReadOnly(FieldView field, const FieldKey& key) {
  switch (key.event.key) {
    case Key::Left:
    case Key::Right:
    case Key::Up:
    case Key::Down:
    case Key::Home:
    case Key::End:
    case Key::Escape:
      return true;
    case Key::A:
      return key.command || isMacLineKey(key);
    case Key::E:
      return isMacLineKey(key);
    case Key::C:
      return key.command && field.state.editor.hasSelection();
    default:
      return false;
  }
}

KeyUse useKey(flecs::entity entity, FieldEdit field, const FieldKey& key) {
  if (field.options.readOnly && !worksReadOnly(field, key)) {
    return KeyUse::Unused;
  }
  if (isMacLineKey(key)) {
    return macLineKey(field, key);
  }
  const KeyModifiers& held = key.event.modifiers;
  TextEditor& e = field.state.editor;
  switch (key.event.key) {
    case Key::Left:
    case Key::Right: return sideKey(field, key);
    case Key::Up:
    case Key::Down: return verticalKey(field, key);
    case Key::Home:
    case Key::End:
      moveToLineEdge(field, key.event.key == Key::Home, key.mac ? held.super : held.control, key.extend);
      return KeyUse::Moved;
    case Key::Backspace:
    case Key::Delete: return eraseKey(field, key);
    case Key::Escape:
      if (!e.hasSelection()) {
        return KeyUse::Unused;  // nothing to cancel here: let it clear focus
      }
      e.moveTo(e.caret(), false);
      return KeyUse::Moved;
    case Key::Enter: return enterKey(entity, field, key);
    case Key::A:
    case Key::Z:
    case Key::Y:
    case Key::C:
    case Key::X:
    case Key::V:
      if (!key.command) {
        // Typing (TextInput follows), except Ctrl+letter on a Mac, which is no text.
        return key.mac && held.control ? KeyUse::Unused : KeyUse::Used;
      }
      if (key.event.key == Key::A) {
        e.selectAll();
        return KeyUse::Moved;
      }
      if (key.event.key == Key::Z || key.event.key == Key::Y) {
        // Ctrl+Z undoes, Ctrl+Y or Ctrl+Shift+Z redoes (Cmd on a Mac).
        return edited(key.event.key == Key::Z && !key.extend ? e.undo() : e.redo());
      }
      return clipboardKey(entity, field, key);
    default: {
      const Key pressed = key.event.key;
      if ((pressed >= Key::F1 && pressed <= Key::F12) || (pressed >= Key::LeftShift && pressed <= Key::Menu)) {
        return KeyUse::Unused;  // no typing: global shortcuts, menus
      }
      // Other keys: typing (TextInput follows) is the field's; shortcuts it does not know
      // bubble on (e.g. Ctrl+S or Cmd+S to a global shortcut). On a Mac, Option+key types
      // characters, so only Cmd and Ctrl combinations bubble.
      const bool shortcut = held.control || (key.mac ? held.super : held.alt);
      return shortcut ? KeyUse::Unused : KeyUse::Used;
    }
  }
}

// Applies a key to a focused field; returns whether the field used it (unused keys bubble
// to its ancestors: Escape without a selection, Up/Down in single-line fields, command
// shortcuts it does not know). The modifiers follow the world's ShortcutStyle: Ctrl, or
// Cmd and Option on a Mac.
bool onKey(flecs::entity entity, FieldEdit field, const KeyEvent& event) {
  if (event.action == KeyAction::Release) {
    return false;
  }
  if (composing(field)) {
    return true;  // the keyboard is the input method's until it is done
  }
  const ShortcutStyle style = shortcutStyleOf(entity.world());
  const bool mac = style == ShortcutStyle::Mac;
  useWordsOfFont(field);
  const KeyUse use = useKey(entity, field,
                            {.event = event,
                             .mac = mac,
                             .command = primaryModifier(event.modifiers, style),
                             .word = wordModifier(event.modifiers, style),
                             .lineJump = mac && event.modifiers.super,
                             .extend = event.modifiers.shift});
  if (use == KeyUse::Moved || use == KeyUse::Changed) {
    touch(field);
  }
  if (use == KeyUse::Changed) {
    entity.emit<TextChanged>();
  }
  return use != KeyUse::Unused;
}

// The place in the text under a point in the field's own coordinates.
struct PlaceInText {
  std::size_t line;    // of field.state.lines
  std::size_t offset;  // in the typed text
};
PlaceInText placeAtPoint(FieldView field, glm::vec2 rectSize, glm::vec2 local) {
  const float lineHeight = textFieldLineHeight(field.options, field.size, field.state.fontData->data());
  const float top = textFieldTextTop(field, field.state.fontData->data(), rectSize);
  const float row = std::floor((local.y - top) / lineHeight);
  const auto index = static_cast<std::size_t>(
      std::clamp(row, 0.0F, static_cast<float>(field.state.lines.size() - 1)));
  const float x = local.x - field.options.padding.x + field.state.scroll.x;
  return {index, std::min(offsetInLine(field, field.state.lines[index], x), visualLineEnd(field, field.state.lines, index))};
}

constexpr float kBarInset = 2.0F;
constexpr float kBarThickness = 4.0F;
constexpr float kActiveBarThickness = 6.0F;
constexpr float kBarStrip = 12.0F;  // hit strip along the right edge
constexpr float kMinThumb = 16.0F;
constexpr float kWheelLines = 3.0F;

}  // namespace

namespace detail {

float fieldTextSize(const flecs::world& world, const TextField& options) {
  return options.textSize > 0.0F ? options.textSize : themeOf(world).textSize;
}

std::optional<FieldView> viewField(flecs::entity entity) {
  const TextField* options = entity.try_get<TextField>();
  const TextFieldState* state = entity.try_get<TextFieldState>();
  return options != nullptr && state != nullptr ? std::optional<FieldView>{{*options, *state, fieldTextSize(entity.world(), *options)}}
                                                : std::nullopt;
}

std::optional<FieldEdit> editField(flecs::entity entity) {
  TextField* options = entity.try_get_mut<TextField>();
  TextFieldState* state = entity.try_get_mut<TextFieldState>();
  if (options == nullptr || state == nullptr) {
    return std::nullopt;
  }
  const FieldEdit field{*options, *state, fieldTextSize(entity.world(), *options)};
  syncText(field);
  return field;
}

void syncText(FieldEdit field) {
  std::string& text = field.options.text;
  TextFieldState& state = field.state;
  if (text != state.synced) {
    if (text != state.editor.text()) {
      const std::size_t caret = state.editor.caret();
      state.editor.setText(text);
      if (field.options.readOnly) {
        state.editor.moveTo(caret, false);  // the reader stays where they are: at first at the start
      }
      state.composition.clear();
      state.compositionCaret = state.clauseStart = state.clauseEnd = 0;
      state.revealCaret = !field.options.readOnly;
      updateShown(field);
    }
    state.synced = text;
  } else if (state.editor.text() != state.synced) {
    state.synced = state.editor.text();
    text = state.synced;
    updateShown(field);
  }
}

glm::vec4 textFieldScrollbarThumb(FieldView field, glm::vec2 rectSize) {
  const float visible = rectSize.y - (2.0F * field.options.padding.y);
  if (!field.options.multiline || field.state.scrollRange <= 0.0F || visible <= 0.0F) {
    return glm::vec4{0.0F};
  }
  const float content = visible + field.state.scrollRange;
  const float track = rectSize.y - (2.0F * kBarInset);
  const float length = std::clamp(track * visible / content, kMinThumb, track);
  const float top = kBarInset + ((field.state.scroll.y / field.state.scrollRange) * (track - length));
  const float thickness = field.state.barActive ? kActiveBarThickness : kBarThickness;
  return {rectSize.x - kBarInset - thickness, top, thickness, length};
}

bool textFieldCanScroll(FieldView field, float dy) {
  if (!field.options.multiline || field.state.scrollRange <= 0.0F) {
    return false;
  }
  return dy > 0.0F ? field.state.scroll.y < field.state.scrollRange : (dy < 0.0F && field.state.scroll.y > 0.0F);
}

std::string_view textFieldDisplayText(FieldView field) {
  return field.options.password || composing(field) ? std::string_view{field.state.shown} : std::string_view{field.state.editor.text()};
}

std::vector<TextLine> textFieldLines(FieldView field) {
  const bool current = !field.state.lines.empty() && field.state.lines.back().end == textFieldDisplayText(field).size();
  return current ? field.state.lines : currentLines(field);
}

std::size_t textFieldShownCaret(FieldView field) {
  const std::size_t caret = composing(field) ? field.state.editor.selectionStart() + field.state.compositionCaret
                                             : textFieldToDisplay(field, field.state.editor.caret());
  return std::min(caret, textFieldDisplayText(field).size());
}

std::size_t textFieldCaretLine(FieldView field, const std::vector<TextLine>& lines) {
  const std::size_t caret = textFieldShownCaret(field);
  const std::size_t index = lineOf(lines, caret);
  const bool atEnd = !composing(field) && field.state.caretLineEnd == field.state.editor.caret() && index > 0 &&
                     lines[index].start == caret && lines[index - 1].end == caret;
  return atEnd ? index - 1 : index;
}

std::size_t textFieldToDisplay(FieldView field, std::size_t offset) {
  if (composing(field)) {
    // The selection is not shown: offsets in it are where the composition starts.
    const std::size_t start = field.state.editor.selectionStart();
    const std::size_t end = field.state.editor.selectionEnd();
    return offset < end || offset <= start ? std::min(offset, start) : offset - end + start + field.state.composition.size();
  }
  if (!field.options.password) {
    return offset;
  }
  std::size_t characters = 0;
  const std::string& text = field.state.editor.text();
  for (std::size_t i = 0; i < std::min(offset, text.size()); ++i) {
    characters += (static_cast<unsigned char>(text[i]) & 0xC0U) != 0x80U ? 1 : 0;
  }
  return characters * 3;  // a bullet is 3 bytes of UTF-8
}

std::size_t textFieldFromDisplay(FieldView field, std::size_t offset) {
  if (composing(field)) {
    const std::size_t start = field.state.editor.selectionStart();
    const std::size_t after = start + field.state.composition.size();
    return offset < after ? std::min(offset, start) : offset - after + field.state.editor.selectionEnd();
  }
  if (!field.options.password) {
    return offset;
  }
  std::size_t wanted = offset / 3;
  const std::string& text = field.state.editor.text();
  for (std::size_t i = 0; i < text.size(); ++i) {
    if ((static_cast<unsigned char>(text[i]) & 0xC0U) != 0x80U) {
      if (wanted == 0) {
        return i;
      }
      --wanted;
    }
  }
  return text.size();
}

float textFieldLineStart(FieldView field, std::string_view line, LineOrder order) {
  if (field.state.fontData == nullptr) {
    return 0.0F;
  }
  const std::string_view whole = line;
  line = withoutTrailingSpaces(line);  // spaces a wrap broke after do not count for alignment
  const auto run = field.state.fontData->shape(line, field.options.features, {}, order);
  const float width = run->width * field.size;
  if (width > field.state.wrapWidth) {
    return 0.0F;
  }
  const float start = alignedLineStart(field.options.align, run->rtl, field.state.wrapWidth, width);
  if (!run->rtl || whole.size() == line.size()) {
    return start;
  }
  // Right to left, those spaces stand left of the text: the line starts that much earlier. A
  // single line shows them (the caret is there), so it does not start outside the field.
  const float spaces = (field.state.fontData->shape(whole, field.options.features, {}, order)->width * field.size) - width;
  return field.options.multiline ? start - spaces : std::max(start - spaces, 0.0F);
}

float textFieldLineHeight(const TextField& options, float size, const SlugFontData& font) {
  const FontMetrics& m = font.metrics;
  const float gap = options.multiline ? m.lineGap : 0.0F;
  return (m.ascender - m.descender + gap) * size;
}

float textFieldTextTop(FieldView field, const SlugFontData& font, glm::vec2 rectSize) {
  if (field.options.multiline) {
    return field.options.padding.y - field.state.scroll.y;
  }
  return std::round((rectSize.y - textFieldLineHeight(field.options, field.size, font)) * 0.5F);  // centered
}

std::optional<glm::vec4> textFieldCaretRect(FieldView field, glm::vec2 rectSize) {
  if (field.state.fontData == nullptr || field.state.lines.empty()) {
    return std::nullopt;
  }
  const std::vector<TextLine> lines = textFieldLines(field);
  const FontMetrics& metrics = field.state.fontData->data().metrics;
  const auto line = static_cast<float>(textFieldCaretLine(field, lines));
  const glm::vec2 at{field.options.padding.x - field.state.scroll.x + caretXInLine(field, lines),
                     textFieldTextTop(field, field.state.fontData->data(), rectSize) +
                         (line * textFieldLineHeight(field.options, field.size, field.state.fontData->data()))};
  const glm::vec2 low = glm::clamp(at, glm::vec2{0.0F}, rectSize);
  const glm::vec2 high =
      glm::clamp(at + glm::vec2{1.5F, (metrics.ascender - metrics.descender) * field.size}, low, glm::max(low, rectSize));
  return glm::vec4{low, high - low};
}

void selectInField(FieldEdit field, std::size_t anchor, std::size_t caret, bool lineEnd) {
  if (composing(field)) {
    return;
  }
  field.state.editor.moveTo(textFieldFromDisplay(field, anchor), false);
  field.state.editor.moveTo(textFieldFromDisplay(field, caret), true);
  field.state.caretLineEnd = lineEnd ? field.state.editor.caret() : TextFieldState::kNoLineEnd;
  touch(field);
}

bool insertInField(FieldEdit field, std::string_view text) {
  if (composing(field) || field.options.readOnly || !field.state.editor.insert(text)) {
    return false;
  }
  touch(field);
  return true;
}

}  // namespace detail

void registerTextFieldComponents(const flecs::world& world, IClipboard* clipboard) {
  world.component<TextChanged>();
  world.component<TextSubmitted>();
  world.component<TextFieldServices>();
  world.component<TextField>()
      .add(flecs::With, world.component<TextFieldState>())
      .add(flecs::With, world.component<Transform2D>())
      .add(flecs::With, world.component<Interactive>())
      .add(flecs::With, world.component<Focusable>())
      .add(flecs::With, world.component<AcceptsText>());
  world.set<TextFieldServices>({clipboard});
  // A text set by code shows at once, also by a handler that runs after this frame's update.
  world.observer<TextField, TextFieldState>("TextFieldText")
      .event(flecs::OnSet)
      .each([](flecs::entity entity, TextField& options, TextFieldState& state) {
        const FieldEdit field{options, state, fieldTextSize(entity.world(), options)};
        syncText(field);
        if (options.readOnly && composing(field)) {
          state.composition.clear();
          state.compositionCaret = state.clauseStart = state.clauseEnd = 0;
          updateShown(field);
        }
        // Nothing is typed into a read-only field: no input method, no keyboard on a screen.
        if (options.readOnly && !entity.has<NotActivated>()) {
          entity.remove<AcceptsText>().add<NotActivated>();
        } else if (!options.readOnly && entity.has<NotActivated>()) {
          entity.remove<NotActivated>().add<AcceptsText>();
        }
      });

  // FocusManager emits KeyInput/TextInput on the entity itself (entity.emit without
  // component ids), which only entity observers receive, so each field gets its own.
  // They do nothing once the TextField component is removed.
  world.observer<TextField>("TextFieldInputObservers")
      .event(flecs::OnAdd)
      .each([](flecs::iter& it, std::size_t row, TextField&) {
        // Inside an observer the entity is bound to a deferred stage; observers must be
        // created on the real world.
        const flecs::world realWorld = it.world().get_world();
        const flecs::entity entity = realWorld.entity(it.entity(row).id());
        // A field without a box of its own gets the theme's field background (set through
        // the observer's stage, like any change made inside an observer).
        if (const flecs::entity staged = it.entity(row); !staged.has<BoxVisual>()) {
          const bool own = staged.has<Themed>();
          Themed themed = own ? staged.get<Themed>() : Themed{};
          themed.box = themed.box.value_or(ThemeColor::Field);
          themed.radius = themed.radius.value_or(ThemeRadius::Control);
          const BoxVisual box{};
          staged.set<BoxVisual>(box).set<Themed>(themed);
          const flecs::entity_t boxId = realWorld.component<BoxVisual>();
          const flecs::entity_t by = realWorld.component<TextField>();
          if (own) {
            detail::noteGiven(staged, by, {{boxId, &box}});
          } else {
            detail::noteGiven(staged, by, {{boxId, &box}, {realWorld.component<Themed>(), &themed}});
          }
        }
        entity.observe<KeyInput>([entity](KeyInput& input) {
          if (const std::optional<FieldEdit> field = editField(entity)) {
            input.handled = onKey(entity, *field, input.event) || input.handled;
          }
        });
        entity.observe<TextInput>([entity](TextInput& input) {
          const std::optional<FieldEdit> field = editField(entity);
          if (!field || field->options.readOnly) {
            return;
          }
          input.handled = true;  // a focused field takes all typing
          if (field->state.editor.insert(input.codepoint)) {
            touch(*field);
            entity.emit<TextChanged>();
          }
        });
        entity.observe<TextComposition>([entity](TextComposition& composition) {
          if (const std::optional<FieldEdit> field = editField(entity); field && !field->options.readOnly) {
            composition.handled = true;
            compose(*field, composition);
          }
        });
        // What was being composed stays in the text when the user goes elsewhere.
        entity.observe<FocusLost>([entity] {
          if (const std::optional<FieldEdit> field = editField(entity)) {
            commitComposition(entity, *field);
          }
        });
      });
}

void updateTextFields(const flecs::world& world, const PointerInteraction& interaction,
                      const PointerState& pointer, double seconds, const IRenderer& renderer,
                      flecs::entity root) {
  PLUM_ZONE_SCOPED;
  // A press in the field being composed in keeps what is shown (before the loop: a handler
  // of TextChanged may change the world).
  if (const flecs::entity pressed = interaction.pressedThisFrame() ? interaction.pressTarget() : flecs::entity{};
      pressed.id() != 0 && pressed.is_alive() && pressed.has<TextField>()) {
    commitComposition(pressed, *editField(pressed));
  }
  world.each([&](flecs::entity entity, TextField& options, TextFieldState& state, const LayoutRect& rect,
                 const WorldTransform2D& placement) {
    const FieldEdit field{options, state, fieldTextSize(world, options)};
    if (root.id() != 0) {
      flecs::entity top = entity;
      while (top.parent().id() != 0) {
        top = top.parent();
      }
      if (top != root) {
        return;  // another window's field
      }
    }
    syncText(field);
    field.state.fontData = renderer.font(field.options.font.id());
    if (field.state.fontData == nullptr) {
      return;
    }
    if (field.options.password) {
      field.options.multiline = false;  // password fields are single-line
    }
    field.state.editor.setMultiline(field.options.multiline);
    field.state.editor.setMaxLength(field.options.maxLength);
    field.state.editor.setFilter(field.options.accepts);
    updateShown(field);
    const glm::vec2 inner = glm::max(rect.size - (2.0F * field.options.padding), glm::vec2{1.0F});
    if (field.state.wrapWidth != inner.x) {
      field.state.revealCaret = true;  // re-wrapped: the caret may have moved to another line
    }
    field.state.wrapWidth = inner.x;
    field.state.lines = currentLines(field);
    const float lineHeight = textFieldLineHeight(field.options, field.size, field.state.fontData->data());
    if (field.options.multiline) {
      const float content = static_cast<float>(field.state.lines.size()) * lineHeight;
      const float beyond = content - inner.y;
      field.state.scrollRange = beyond >= 1.0F ? beyond : 0.0F;  // less is what adding up the sizes left over
    }
    // Both nullopt at scale 0: the pointer then does nothing here (a drag waits).
    const std::optional<glm::vec2> local = detail::toLocal(placement.matrix, pointer.position);
    const std::optional<glm::vec2> pressLocal = detail::toLocal(placement.matrix, pointer.pressPoint());
    const bool hasBar = field.options.multiline && field.state.scrollRange > 0.0F;
    const auto inStrip = [&](const std::optional<glm::vec2>& p) {
      return hasBar && p && p->x >= rect.size.x - kBarStrip && p->x <= rect.size.x && p->y >= 0.0F &&
             p->y <= rect.size.y;
    };

    // Scrollbar: drag the thumb, or press beside it to page.
    const bool pressedHere = pressLocal && interaction.pressedThisFrame() && interaction.pressTarget() == entity;
    if (pressedHere && inStrip(pressLocal)) {
      const glm::vec4 thumb = textFieldScrollbarThumb(field, rect.size);
      if (pressLocal->y >= thumb.y && pressLocal->y <= thumb.y + thumb.w) {
        field.state.barDragging = true;
        field.state.barGrab = pressLocal->y - thumb.y;
      } else {
        const float page = std::max(inner.y - lineHeight, lineHeight);
        field.state.scroll.y += pressLocal->y < thumb.y ? -page : page;
      }
      field.state.dragging = false;
    } else if (field.state.barDragging && pointer.primaryDown && local) {
      const glm::vec4 thumb = textFieldScrollbarThumb(field, rect.size);
      const float travel = rect.size.y - (2.0F * kBarInset) - thumb.w;
      if (travel > 0.0F) {
        const float fraction = std::clamp((local->y - field.state.barGrab - kBarInset) / travel, 0.0F, 1.0F);
        field.state.scroll.y = fraction * field.state.scrollRange;
      }
    }
    if (!pointer.primaryDown) {
      field.state.barDragging = false;
    }
    // Wheel over the field scrolls its text (ScrollInteraction leaves it to the field).
    if (field.options.multiline && entity.has<Hovered>() && pointer.wheel.y != 0.0F) {
      field.state.scroll.y -= pointer.wheel.y * kWheelLines * lineHeight;
    }
    field.state.barActive = field.state.barDragging || (entity.has<Hovered>() && inStrip(local));

    // Mouse: a press places the caret (a quick second press selects a word), dragging
    // extends the selection from there.
    if (pressedHere && inStrip(pressLocal)) {
      // handled above: the press was on the scrollbar
    } else if (pressedHere) {
      const auto [index, offset] = placeAtPoint(field, rect.size, *pressLocal);
      if (pointer.modifiers.shift) {
        moveOnLine(field, field.state.lines, index, offset, /*extend=*/true);  // Shift+click extends the selection
        field.state.dragging = true;
      } else if (seconds - field.state.lastPressTime < detail::kDoubleClickSeconds) {
        useWordsOfFont(field);
        field.state.editor.selectWordAt(offset);
        field.state.dragging = false;
      } else {
        moveOnLine(field, field.state.lines, index, offset, false);
        field.state.dragging = true;
      }
      field.state.lastPressTime = seconds;
      touch(field);
    } else if (field.state.dragging && pointer.primaryDown && local) {
      const auto [index, offset] = placeAtPoint(field, rect.size, *local);
      const std::size_t before = field.state.caretLineEnd;
      const bool moved = offset != field.state.editor.caret();
      moveOnLine(field, field.state.lines, index, offset, true);
      if (moved || field.state.caretLineEnd != before) {
        touch(field);
      }
    }
    if (!pointer.primaryDown) {
      field.state.dragging = false;
    }

    // Caret blink: solid right after activity, then on/off.
    if (field.state.lastActivity < 0.0F) {
      field.state.lastActivity = seconds;
    }
    // Steady in a read-only field: nothing is typed there.
    const bool blinksOff = !field.options.readOnly &&
                           std::fmod(static_cast<float>(seconds - field.state.lastActivity), kBlinkPeriod) >= kBlinkPeriod * 0.5F;
    field.state.caretVisible = entity.has<Focused>() && !blinksOff;
    if (entity.has<Focused>() && !field.options.readOnly) {
      // The next blink: when the caret turns on or off.
      const float half = kBlinkPeriod * 0.5F;
      requestFrame(world, half - std::fmod(static_cast<float>(seconds - field.state.lastActivity), half));
    }

    // After edits and caret moves, scroll so the caret is in view (multi-line fields can
    // also be scrolled away from it by wheel and scrollbar); never past the end.
    const std::size_t line = textFieldCaretLine(field, field.state.lines);
    if (field.options.multiline) {
      const float caretTop = static_cast<float>(line) * lineHeight;
      if (field.state.revealCaret) {
        if (caretTop + lineHeight - field.state.scroll.y > inner.y) {
          field.state.scroll.y = caretTop + lineHeight - inner.y;
        }
        if (caretTop - field.state.scroll.y < 0.0F) {
          field.state.scroll.y = caretTop;
        }
      }
      field.state.scroll.y = std::clamp(field.state.scroll.y, 0.0F, field.state.scrollRange);
      field.state.scroll.x = 0.0F;
    } else {
      const float caret = caretXInLine(field, field.state.lines);
      const float end = field.state.lines.front().width;
      if (caret - field.state.scroll.x > inner.x - 1.0F) {
        field.state.scroll.x = caret - inner.x + 1.0F;
      }
      if (caret - field.state.scroll.x < 0.0F) {
        field.state.scroll.x = caret;
      }
      field.state.scroll.x = std::clamp(field.state.scroll.x, 0.0F, std::max(0.0F, end - inner.x + 1.0F));
      field.state.scroll.y = 0.0F;
    }
    field.state.revealCaret = false;
  });
}

}  // namespace plum
