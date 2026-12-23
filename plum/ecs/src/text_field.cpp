// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/text_field.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

#include "plum/core/profiling.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/theme.hpp"
#include "double_click.hpp"
#include "entity_tree_walk.hpp"

namespace plum {
namespace {

constexpr float kBlinkPeriod = 1.0F;

// World singleton: services the text field observers need.
struct TextFieldServices {
  IClipboard* clipboard{};
};

bool composing(const TextField& field) { return !field.composition.empty(); }

// Keeps `shown` in step with the text: bullets in password fields; while an input method
// composes, the text with the composition in place of the selection.
void updateShown(TextField& field) {
  field.shown.clear();
  if (field.password) {
    for (const char c : field.text()) {
      if ((static_cast<unsigned char>(c) & 0xC0U) != 0x80U) {
        field.shown += "\xE2\x80\xA2";  // U+2022 BULLET
      }
    }
  } else if (composing(field)) {
    const TextEditor& e = field.editor;
    field.shown.append(e.text(), 0, e.selectionStart());
    field.shown += field.composition;
    field.shown.append(e.text(), e.selectionEnd());
  }
}

// Marks the field as just used: the caret stays solid for a moment. Anything but Up/Down
// also forgets the column Up/Down keep.
void touch(TextField& field, bool keepGoal = false) {
  updateShown(field);
  field.lastActivity = -1.0F;
  field.revealCaret = true;
  if (field.caretLineEnd != field.editor.caret()) {
    field.caretLineEnd = TextField::kNoLineEnd;  // it went elsewhere
  }
  if (!keepGoal) {
    field.goalX = -1.0F;
  }
}

// Puts what is being composed into the text, as if the input method had committed it.
void commitComposition(flecs::entity entity, TextField& field) {
  if (!composing(field)) {
    return;
  }
  const std::string text = std::exchange(field.composition, {});
  field.compositionCaret = field.clauseStart = field.clauseEnd = 0;
  const bool changed = field.editor.insert(text);
  touch(field);
  if (changed) {
    entity.emit<TextChanged>();
  }
}

void compose(TextField& field, const TextComposition& composition) {
  if (field.password || (!composing(field) && composition.text.empty())) {
    return;
  }
  field.composition = composition.text;
  field.compositionCaret = std::min(composition.caret, composition.text.size());
  field.clauseEnd = std::min(composition.clauseEnd, composition.text.size());
  field.clauseStart = std::min(composition.clauseStart, field.clauseEnd);
  touch(field);
}

// Visual lines (offsets into the displayed text) for the current text (re-wrapped, since
// edits in this frame may have changed it since the last update).
std::vector<TextLine> currentLines(const TextField& field) {
  const std::string_view shown = textFieldDisplayText(field);
  if (field.fontData == nullptr) {
    return {TextLine{0, shown.size(), 0.0F}};
  }
  return wrapLines(*field.fontData, shown, field.size,
                   field.multiline && !field.password ? field.wrapWidth : 0.0F, field.features);
}

std::string_view lineText(const TextField& field, const TextLine& line) {
  return textFieldDisplayText(field).substr(line.start, line.end - line.start);
}

// The caret's x within the text area (its visual line's alignment included).
float caretXInLine(const TextField& field, const std::vector<TextLine>& lines) {
  const std::size_t shown = textFieldShownCaret(field);
  const TextLine& line = lines[textFieldCaretLine(field, lines)];
  const std::string_view text = lineText(field, line);
  return textFieldLineStart(field, text) +
         caretX(*field.fontData, text, field.size, shown - line.start, field.features);
}

bool wrapsAfter(const std::vector<TextLine>& lines, std::size_t index) {
  return index + 1 < lines.size() && lines[index + 1].start == lines[index].end;
}

// Moves the caret to `offset` on visual line `index`: where that wraps without a space, its
// end is also the start of the next line, and the caret stays on the line meant.
void moveOnLine(TextField& field, const std::vector<TextLine>& lines, std::size_t index, std::size_t offset, bool extend) {
  field.editor.moveTo(offset, extend);
  const bool atEnd = wrapsAfter(lines, index) && textFieldToDisplay(field, offset) == lines[index].end;
  field.caretLineEnd = atEnd ? offset : TextField::kNoLineEnd;
}

// The typed-text offset nearest to `x` on a visual line.
std::size_t offsetInLine(const TextField& field, const TextLine& line, float x) {
  const std::string_view text = lineText(field, line);
  return textFieldFromDisplay(
      field, line.start + offsetAtX(*field.fontData, text, field.size, x - textFieldLineStart(field, text),
                                    field.features));
}

// End of a visual line for End: before the space a soft wrap broke after, so the caret
// stays on this line.
std::size_t visualLineEnd(const TextField& field, const std::vector<TextLine>& lines, std::size_t index) {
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

void moveVertically(TextField& field, int direction, bool extend) {
  if (field.fontData == nullptr) {
    return;
  }
  TextEditor& e = field.editor;
  const std::vector<TextLine> lines = currentLines(field);
  const std::size_t line = textFieldCaretLine(field, lines);
  if (field.goalX < 0.0F) {
    field.goalX = caretXInLine(field, lines);
  }
  if (direction < 0 && line == 0) {
    e.moveTo(0, extend);  // past the first line: text start, and the column is forgotten
    touch(field);
    return;
  }
  if (direction > 0 && line + 1 >= lines.size()) {
    e.moveTo(field.text().size(), extend);  // past the last line: text end
    touch(field);
    return;
  }
  {
    const std::size_t target = direction < 0 ? line - 1 : line + 1;
    moveOnLine(field, lines, target,
               std::min(offsetInLine(field, lines[target], field.goalX), visualLineEnd(field, lines, target)), extend);
  }
  touch(field, /*keepGoal=*/true);
}

// Moves the caret to the start or end of its visual line (or of the whole text).
void moveToLineEdge(TextField& field, bool home, bool wholeText, bool extend) {
  TextEditor& e = field.editor;
  if (!field.multiline || wholeText || field.fontData == nullptr) {
    home ? e.moveHome(extend) : e.moveEnd(extend);
    return;
  }
  const std::vector<TextLine> lines = currentLines(field);
  const std::size_t line = textFieldCaretLine(field, lines);
  moveOnLine(field, lines, line, home ? lines[line].start : visualLineEnd(field, lines, line), extend);
}

// Erases the selection, else to the start or end of the caret's visual line; at that edge
// already, the character beyond it (the line break).
bool eraseToLineEdge(TextField& field, bool backward) {
  TextEditor& e = field.editor;
  if (!e.hasSelection()) {
    moveToLineEdge(field, backward, false, true);
  }
  return backward || e.hasSelection() ? e.backspace() : e.deleteForward();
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
KeyUse macLineKey(TextField& field, const FieldKey& key) {
  if (key.event.key == Key::K) {
    return edited(eraseToLineEdge(field, false));
  }
  moveToLineEdge(field, key.event.key == Key::A, false, key.extend);
  return KeyUse::Moved;
}

KeyUse sideKey(TextField& field, const FieldKey& key) {
  const bool left = key.event.key == Key::Left;
  if (key.lineJump) {
    moveToLineEdge(field, left, false, key.extend);
  } else if (left) {
    field.editor.moveLeft(key.word, key.extend);
  } else {
    field.editor.moveRight(key.word, key.extend);
  }
  return KeyUse::Moved;
}

KeyUse verticalKey(TextField& field, const FieldKey& key) {
  const bool up = key.event.key == Key::Up;
  if (key.lineJump) {  // Cmd+Up/Down: start or end of the text
    moveToLineEdge(field, up, true, key.extend);
    return KeyUse::Moved;
  }
  if (!field.multiline) {
    return KeyUse::Unused;
  }
  moveVertically(field, up ? -1 : 1, key.extend);
  return KeyUse::Used;  // it remembers the column, which Moved would forget
}

KeyUse eraseKey(TextField& field, const FieldKey& key) {
  const bool backward = key.event.key == Key::Backspace;
  if (key.lineJump) {  // Cmd+Backspace/Delete: to the line's start/end
    return edited(eraseToLineEdge(field, backward));
  }
  return edited(backward ? field.editor.backspace(key.word) : field.editor.deleteForward(key.word));
}

KeyUse enterKey(flecs::entity entity, TextField& field, const FieldKey& key) {
  if (field.multiline && !key.command) {
    return edited(field.editor.insert(U'\n'));
  }
  if (key.event.action == KeyAction::Press) {
    entity.emit<TextSubmitted>();
  }
  return KeyUse::Used;
}

// Copy, cut and paste.
KeyUse clipboardKey(flecs::entity entity, TextField& field, const FieldKey& key) {
  const TextFieldServices* services = entity.world().try_get<TextFieldServices>();
  IClipboard* clipboard = services != nullptr ? services->clipboard : nullptr;
  if (clipboard == nullptr) {
    return KeyUse::Used;
  }
  TextEditor& e = field.editor;
  if (key.event.key == Key::V) {
    return edited(e.insert(clipboard->clipboardText()));
  }
  if (e.hasSelection() && !field.password) {  // passwords are not copied out
    clipboard->setClipboardText(e.selectedText());
    if (key.event.key == Key::X) {
      return edited(e.backspace());
    }
  }
  return KeyUse::Moved;
}

KeyUse useKey(flecs::entity entity, TextField& field, const FieldKey& key) {
  if (isMacLineKey(key)) {
    return macLineKey(field, key);
  }
  const KeyModifiers& held = key.event.modifiers;
  TextEditor& e = field.editor;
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
bool onKey(flecs::entity entity, TextField& field, const KeyEvent& event) {
  if (event.action == KeyAction::Release) {
    return false;
  }
  if (composing(field)) {
    return true;  // the keyboard is the input method's until it is done
  }
  const ShortcutStyle style = shortcutStyleOf(entity.world());
  const bool mac = style == ShortcutStyle::Mac;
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
  std::size_t line;    // of field.lines
  std::size_t offset;  // in the typed text
};
PlaceInText placeAtPoint(const TextField& field, glm::vec2 rectSize, glm::vec2 local) {
  const float lineHeight = textFieldLineHeight(field, field.fontData->data());
  const float top = textFieldTextTop(field, field.fontData->data(), rectSize);
  const float row = std::floor((local.y - top) / lineHeight);
  const auto index = static_cast<std::size_t>(
      std::clamp(row, 0.0F, static_cast<float>(field.lines.size() - 1)));
  const float x = local.x - field.padding.x + field.scroll.x;
  return {index, std::min(offsetInLine(field, field.lines[index], x), visualLineEnd(field, field.lines, index))};
}

constexpr float kBarInset = 2.0F;
constexpr float kBarThickness = 4.0F;
constexpr float kActiveBarThickness = 6.0F;
constexpr float kBarStrip = 12.0F;  // hit strip along the right edge
constexpr float kMinThumb = 16.0F;
constexpr float kWheelLines = 3.0F;

}  // namespace

glm::vec4 textFieldScrollbarThumb(const TextField& field, glm::vec2 rectSize) {
  const float visible = rectSize.y - (2.0F * field.padding.y);
  if (!field.multiline || field.scrollRange <= 0.0F || visible <= 0.0F) {
    return glm::vec4{0.0F};
  }
  const float content = visible + field.scrollRange;
  const float track = rectSize.y - (2.0F * kBarInset);
  const float length = std::clamp(track * visible / content, kMinThumb, track);
  const float top = kBarInset + ((field.scroll.y / field.scrollRange) * (track - length));
  const float thickness = field.barActive ? kActiveBarThickness : kBarThickness;
  return {rectSize.x - kBarInset - thickness, top, thickness, length};
}

bool textFieldCanScroll(const TextField& field, float dy) {
  if (!field.multiline || field.scrollRange <= 0.0F) {
    return false;
  }
  return dy > 0.0F ? field.scroll.y < field.scrollRange : (dy < 0.0F && field.scroll.y > 0.0F);
}

std::string_view textFieldDisplayText(const TextField& field) {
  return field.password || composing(field) ? std::string_view{field.shown} : std::string_view{field.text()};
}

std::vector<TextLine> textFieldLines(const TextField& field) {
  const bool current = !field.lines.empty() && field.lines.back().end == textFieldDisplayText(field).size();
  return current ? field.lines : currentLines(field);
}

std::size_t textFieldShownCaret(const TextField& field) {
  const std::size_t caret = composing(field) ? field.editor.selectionStart() + field.compositionCaret
                                             : textFieldToDisplay(field, field.editor.caret());
  return std::min(caret, textFieldDisplayText(field).size());
}

std::size_t textFieldCaretLine(const TextField& field, const std::vector<TextLine>& lines) {
  const std::size_t caret = textFieldShownCaret(field);
  const std::size_t index = lineOf(lines, caret);
  const bool atEnd = !composing(field) && field.caretLineEnd == field.editor.caret() && index > 0 &&
                     lines[index].start == caret && lines[index - 1].end == caret;
  return atEnd ? index - 1 : index;
}

std::size_t textFieldToDisplay(const TextField& field, std::size_t offset) {
  if (composing(field)) {
    // The selection is not shown: offsets in it are where the composition starts.
    const std::size_t start = field.editor.selectionStart();
    const std::size_t end = field.editor.selectionEnd();
    return offset < end || offset <= start ? std::min(offset, start) : offset - end + start + field.composition.size();
  }
  if (!field.password) {
    return offset;
  }
  std::size_t characters = 0;
  const std::string& text = field.text();
  for (std::size_t i = 0; i < std::min(offset, text.size()); ++i) {
    characters += (static_cast<unsigned char>(text[i]) & 0xC0U) != 0x80U ? 1 : 0;
  }
  return characters * 3;  // a bullet is 3 bytes of UTF-8
}

std::size_t textFieldFromDisplay(const TextField& field, std::size_t offset) {
  if (composing(field)) {
    const std::size_t start = field.editor.selectionStart();
    const std::size_t after = start + field.composition.size();
    return offset < after ? std::min(offset, start) : offset - after + field.editor.selectionEnd();
  }
  if (!field.password) {
    return offset;
  }
  std::size_t wanted = offset / 3;
  const std::string& text = field.text();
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

float textFieldLineStart(const TextField& field, std::string_view line) {
  if (field.fontData == nullptr) {
    return 0.0F;
  }
  const std::string_view whole = line;
  line = withoutTrailingSpaces(line);  // spaces a wrap broke after do not count for alignment
  const auto run = field.fontData->shape(line, field.features);
  const float width = run->width * field.size;
  if (width > field.wrapWidth) {
    return 0.0F;
  }
  const float start = alignedLineStart(field.align, run->rtl, field.wrapWidth, width);
  if (!run->rtl || whole.size() == line.size()) {
    return start;
  }
  // Right to left, those spaces stand left of the text: the line starts that much earlier. A
  // single line shows them (the caret is there), so it does not start outside the field.
  const float spaces = (field.fontData->shape(whole, field.features)->width * field.size) - width;
  return field.multiline ? start - spaces : std::max(start - spaces, 0.0F);
}

float textFieldLineHeight(const TextField& field, const SlugFontData& font) {
  const FontMetrics& m = font.metrics;
  const float gap = field.multiline ? m.lineGap : 0.0F;
  return (m.ascender - m.descender + gap) * field.size;
}

float textFieldTextTop(const TextField& field, const SlugFontData& font, glm::vec2 rectSize) {
  if (field.multiline) {
    return field.padding.y - field.scroll.y;
  }
  return std::round((rectSize.y - textFieldLineHeight(field, font)) * 0.5F);  // centered
}

std::optional<glm::vec4> textFieldCaretRect(const TextField& field, glm::vec2 rectSize) {
  if (field.fontData == nullptr || field.lines.empty()) {
    return std::nullopt;
  }
  const std::vector<TextLine> lines = textFieldLines(field);
  const FontMetrics& metrics = field.fontData->data().metrics;
  const auto line = static_cast<float>(textFieldCaretLine(field, lines));
  const glm::vec2 at{field.padding.x - field.scroll.x + caretXInLine(field, lines),
                     textFieldTextTop(field, field.fontData->data(), rectSize) +
                         (line * textFieldLineHeight(field, field.fontData->data()))};
  const glm::vec2 low = glm::clamp(at, glm::vec2{0.0F}, rectSize);
  const glm::vec2 high =
      glm::clamp(at + glm::vec2{1.5F, (metrics.ascender - metrics.descender) * field.size}, low, glm::max(low, rectSize));
  return glm::vec4{low, high - low};
}

void detail::selectInField(TextField& field, std::size_t anchor, std::size_t caret, bool lineEnd) {
  if (composing(field)) {
    return;
  }
  field.editor.moveTo(textFieldFromDisplay(field, anchor), false);
  field.editor.moveTo(textFieldFromDisplay(field, caret), true);
  field.caretLineEnd = lineEnd ? field.editor.caret() : TextField::kNoLineEnd;
  touch(field);
}

bool detail::insertInField(TextField& field, std::string_view text) {
  if (composing(field) || !field.editor.insert(text)) {
    return false;
  }
  touch(field);
  return true;
}

void registerTextFieldComponents(flecs::world& world, IClipboard* clipboard) {
  world.component<TextChanged>();
  world.component<TextSubmitted>();
  world.component<TextFieldServices>();
  world.component<TextField>()
      .add(flecs::With, world.component<Transform2D>())
      .add(flecs::With, world.component<Interactive>())
      .add(flecs::With, world.component<Focusable>())
      .add(flecs::With, world.component<AcceptsText>());
  world.set<TextFieldServices>({clipboard});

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
          Themed themed = staged.has<Themed>() ? staged.get<Themed>() : Themed{};
          themed.box = themed.box.value_or(ThemeColor::Field);
          themed.radius = themed.radius.value_or(ThemeRadius::Control);
          staged.set<BoxVisual>({}).set<Themed>(themed);
        }
        entity.observe<KeyInput>([entity](KeyInput& input) {
          if (TextField* field = entity.try_get_mut<TextField>()) {
            input.handled = onKey(entity, *field, input.event) || input.handled;
          }
        });
        entity.observe<TextInput>([entity](TextInput& input) {
          TextField* field = entity.try_get_mut<TextField>();
          if (field == nullptr) {
            return;
          }
          input.handled = true;  // a focused field takes all typing
          if (field->editor.insert(input.codepoint)) {
            touch(*field);
            entity.emit<TextChanged>();
          }
        });
        entity.observe<TextComposition>([entity](TextComposition& composition) {
          if (TextField* field = entity.try_get_mut<TextField>()) {
            composition.handled = true;
            compose(*field, composition);
          }
        });
        // What was being composed stays in the text when the user goes elsewhere.
        entity.observe<FocusLost>([entity] {
          if (TextField* field = entity.try_get_mut<TextField>()) {
            commitComposition(entity, *field);
          }
        });
      });
}

void updateTextFields(flecs::world& world, const PointerInteraction& interaction,
                      const PointerState& pointer, double seconds, const IRenderer& renderer,
                      flecs::entity root) {
  PLUM_ZONE_SCOPED;
  // A press in the field being composed in keeps what is shown (before the loop: a handler
  // of TextChanged may change the world).
  if (const flecs::entity pressed = interaction.pressedThisFrame() ? interaction.pressTarget() : flecs::entity{};
      pressed.id() != 0 && pressed.is_alive() && pressed.has<TextField>()) {
    commitComposition(pressed, pressed.ensure<TextField>());
  }
  world.each([&](flecs::entity entity, TextField& field, const LayoutRect& rect,
                 const WorldTransform2D& placement) {
    if (root.id() != 0) {
      flecs::entity top = entity;
      while (top.parent().id() != 0) {
        top = top.parent();
      }
      if (top != root) {
        return;  // another window's field
      }
    }
    field.fontData = renderer.font(field.font.id());
    if (field.fontData == nullptr) {
      return;
    }
    if (field.password) {
      field.multiline = false;  // password fields are single-line
    }
    field.editor.setMultiline(field.multiline);
    field.editor.setMaxLength(field.maxLength);
    field.editor.setFilter(field.accepts);
    updateShown(field);
    const glm::vec2 inner = glm::max(rect.size - (2.0F * field.padding), glm::vec2{1.0F});
    if (field.wrapWidth != inner.x) {
      field.revealCaret = true;  // re-wrapped: the caret may have moved to another line
    }
    field.wrapWidth = inner.x;
    field.lines = currentLines(field);
    const float lineHeight = textFieldLineHeight(field, field.fontData->data());
    if (field.multiline) {
      const float content = static_cast<float>(field.lines.size()) * lineHeight;
      field.scrollRange = std::max(0.0F, content - inner.y);
    }
    // Both nullopt at scale 0: the pointer then does nothing here (a drag waits).
    const std::optional<glm::vec2> local = detail::toLocal(placement.matrix, pointer.position);
    const std::optional<glm::vec2> pressLocal = detail::toLocal(placement.matrix, pointer.pressPoint());
    const bool hasBar = field.multiline && field.scrollRange > 0.0F;
    const auto inStrip = [&](const std::optional<glm::vec2>& p) {
      return hasBar && p && p->x >= rect.size.x - kBarStrip && p->x <= rect.size.x && p->y >= 0.0F &&
             p->y <= rect.size.y;
    };

    // Scrollbar: drag the thumb, or press beside it to page.
    const bool pressedHere = pressLocal && interaction.pressedThisFrame() && interaction.pressTarget() == entity;
    if (pressedHere && inStrip(pressLocal)) {
      const glm::vec4 thumb = textFieldScrollbarThumb(field, rect.size);
      if (pressLocal->y >= thumb.y && pressLocal->y <= thumb.y + thumb.w) {
        field.barDragging = true;
        field.barGrab = pressLocal->y - thumb.y;
      } else {
        const float page = std::max(inner.y - lineHeight, lineHeight);
        field.scroll.y += pressLocal->y < thumb.y ? -page : page;
      }
      field.dragging = false;
    } else if (field.barDragging && pointer.primaryDown && local) {
      const glm::vec4 thumb = textFieldScrollbarThumb(field, rect.size);
      const float travel = rect.size.y - (2.0F * kBarInset) - thumb.w;
      if (travel > 0.0F) {
        const float fraction = std::clamp((local->y - field.barGrab - kBarInset) / travel, 0.0F, 1.0F);
        field.scroll.y = fraction * field.scrollRange;
      }
    }
    if (!pointer.primaryDown) {
      field.barDragging = false;
    }
    // Wheel over the field scrolls its text (ScrollInteraction leaves it to the field).
    if (field.multiline && entity.has<Hovered>() && pointer.wheel.y != 0.0F) {
      field.scroll.y -= pointer.wheel.y * kWheelLines * lineHeight;
    }
    field.barActive = field.barDragging || (entity.has<Hovered>() && inStrip(local));

    // Mouse: a press places the caret (a quick second press selects a word), dragging
    // extends the selection from there.
    if (pressedHere && inStrip(pressLocal)) {
      // handled above: the press was on the scrollbar
    } else if (pressedHere) {
      const auto [index, offset] = placeAtPoint(field, rect.size, *pressLocal);
      if (pointer.modifiers.shift) {
        moveOnLine(field, field.lines, index, offset, /*extend=*/true);  // Shift+click extends the selection
        field.dragging = true;
      } else if (seconds - field.lastPressTime < detail::kDoubleClickSeconds) {
        field.editor.selectWordAt(offset);
        field.dragging = false;
      } else {
        moveOnLine(field, field.lines, index, offset, false);
        field.dragging = true;
      }
      field.lastPressTime = seconds;
      touch(field);
    } else if (field.dragging && pointer.primaryDown && local) {
      const auto [index, offset] = placeAtPoint(field, rect.size, *local);
      const std::size_t before = field.caretLineEnd;
      const bool moved = offset != field.editor.caret();
      moveOnLine(field, field.lines, index, offset, true);
      if (moved || field.caretLineEnd != before) {
        touch(field);
      }
    }
    if (!pointer.primaryDown) {
      field.dragging = false;
    }

    // Caret blink: solid right after activity, then on/off.
    if (field.lastActivity < 0.0F) {
      field.lastActivity = seconds;
    }
    field.caretVisible = entity.has<Focused>() &&
                         std::fmod(static_cast<float>(seconds - field.lastActivity), kBlinkPeriod) < kBlinkPeriod * 0.5F;
    if (entity.has<Focused>()) {
      // The next blink: when the caret turns on or off.
      const float half = kBlinkPeriod * 0.5F;
      requestFrame(world, half - std::fmod(static_cast<float>(seconds - field.lastActivity), half));
    }

    // After edits and caret moves, scroll so the caret is in view (multi-line fields can
    // also be scrolled away from it by wheel and scrollbar); never past the end.
    const std::size_t line = textFieldCaretLine(field, field.lines);
    if (field.multiline) {
      const float caretTop = static_cast<float>(line) * lineHeight;
      if (field.revealCaret) {
        if (caretTop + lineHeight - field.scroll.y > inner.y) {
          field.scroll.y = caretTop + lineHeight - inner.y;
        }
        if (caretTop - field.scroll.y < 0.0F) {
          field.scroll.y = caretTop;
        }
      }
      field.scroll.y = std::clamp(field.scroll.y, 0.0F, field.scrollRange);
      field.scroll.x = 0.0F;
    } else {
      const float caret = caretXInLine(field, field.lines);
      const float end = field.lines.front().width;
      if (caret - field.scroll.x > inner.x - 1.0F) {
        field.scroll.x = caret - inner.x + 1.0F;
      }
      if (caret - field.scroll.x < 0.0F) {
        field.scroll.x = caret;
      }
      field.scroll.x = std::clamp(field.scroll.x, 0.0F, std::max(0.0F, end - inner.x + 1.0F));
      field.scroll.y = 0.0F;
    }
    field.revealCaret = false;
  });
}

}  // namespace plum
