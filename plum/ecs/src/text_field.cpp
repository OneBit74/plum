#include "plum/ecs/text_field.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

#include "plum/core/profiling.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/theme.hpp"
#include "entity_tree_walk.hpp"

namespace plum {
namespace {

constexpr float kDoubleClickSeconds = 0.4F;
constexpr float kBlinkPeriod = 1.0F;

// World singleton: services the text field observers need.
struct TextFieldServices {
  IClipboard* clipboard{};
};

// Marks the field as just used: the caret stays solid for a moment. Anything but Up/Down
// also forgets the column Up/Down keep.
void updateMask(TextField& field);

void touch(TextField& field, bool keepGoal = false) {
  updateMask(field);
  field.lastActivity = -1.0F;
  field.revealCaret = true;
  if (!keepGoal) {
    field.goalX = -1.0F;
  }
}

// Visual lines for the current text (re-wrapped, since edits in this frame may have
// changed it since the last update).
// Password fields draw bullets: keep them in step with the text.
void updateMask(TextField& field) {
  if (!field.password) {
    field.masked.clear();
    return;
  }
  field.masked.clear();
  for (std::size_t i = 0; i < field.text().size(); ++i) {
    if ((static_cast<unsigned char>(field.text()[i]) & 0xC0U) != 0x80U) {
      field.masked += "\xE2\x80\xA2";  // U+2022 BULLET
    }
  }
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

// Caret x within the text area (its visual line's alignment included); `offset` is in
// the typed text.
float caretXInLine(const TextField& field, const std::vector<TextLine>& lines, std::size_t offset) {
  const std::size_t shown = textFieldToDisplay(field, offset);
  const TextLine& line = lines[lineOf(lines, shown)];
  const std::string_view text = lineText(field, line);
  return textFieldLineStart(field, text) +
         caretX(*field.fontData, text, field.size, shown - line.start, field.features);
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
  const bool softWrap = index + 1 < lines.size() && lines[index + 1].start == line.end;
  if (softWrap && line.end > line.start && textFieldDisplayText(field)[line.end - 1] == ' ') {
    return textFieldFromDisplay(field, line.end - 1);
  }
  return textFieldFromDisplay(field, line.end);
}

void moveVertically(TextField& field, int direction, bool extend) {
  if (field.fontData == nullptr) {
    return;
  }
  TextEditor& e = field.editor;
  const std::vector<TextLine> lines = currentLines(field);
  const std::size_t line = lineOf(lines, e.caret());
  if (field.goalX < 0.0F) {
    field.goalX = caretXInLine(field, lines, e.caret());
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
    e.moveTo(std::min(offsetInLine(field, lines[target], field.goalX),
                      visualLineEnd(field, lines, target)),
             extend);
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
  const std::size_t line = lineOf(lines, e.caret());
  e.moveTo(home ? lines[line].start : visualLineEnd(field, lines, line), extend);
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

// Applies a key to a focused field; returns whether the field used it (unused keys bubble
// to its ancestors: Escape without a selection, Up/Down in single-line fields, command
// shortcuts it does not know). The modifiers follow the world's ShortcutStyle: Ctrl, or
// Cmd and Option on a Mac.
bool onKey(flecs::entity entity, TextField& field, const KeyEvent& key) {
  if (key.action == KeyAction::Release) {
    return false;
  }
  TextEditor& e = field.editor;
  const ShortcutStyle style = shortcutStyleOf(entity.world());
  const bool mac = style == ShortcutStyle::Mac;
  const bool command = primaryModifier(key.modifiers, style);  // Ctrl, or Cmd
  const bool word = wordModifier(key.modifiers, style);        // Ctrl, or Option
  const bool lineJump = mac && key.modifiers.super;            // Cmd+arrows, Cmd+Backspace
  const bool extend = key.modifiers.shift;
  // A letter key without the command modifier is typing (TextInput follows), except
  // Ctrl+letter on a Mac, which is no text and (but for A, E and K) bubbles on.
  const bool typing = !command && !(mac && key.modifiers.control);
  bool changed = false;
  if (mac && key.modifiers.control && !key.modifiers.super && !key.modifiers.alt &&
      (key.key == Key::A || key.key == Key::E || key.key == Key::K)) {
    // A Mac's Ctrl+A/E/K: line start, line end, erase to the line's end.
    if (key.key == Key::K) {
      changed = eraseToLineEdge(field, false);
    } else {
      moveToLineEdge(field, key.key == Key::A, false, extend);
    }
    touch(field);
    if (changed) {
      entity.emit<TextChanged>();
    }
    return true;
  }
  switch (key.key) {
    case Key::Left:
    case Key::Right:
      if (lineJump) {
        moveToLineEdge(field, key.key == Key::Left, false, extend);
      } else if (key.key == Key::Left) {
        e.moveLeft(word, extend);
      } else {
        e.moveRight(word, extend);
      }
      break;
    case Key::Up:
    case Key::Down:
      if (lineJump) {  // Cmd+Up/Down: start or end of the text
        moveToLineEdge(field, key.key == Key::Up, true, extend);
        break;
      }
      if (!field.multiline) {
        return false;
      }
      moveVertically(field, key.key == Key::Up ? -1 : 1, extend);
      return true;
    case Key::Home:
    case Key::End:
      moveToLineEdge(field, key.key == Key::Home, mac ? key.modifiers.super : key.modifiers.control,
                     extend);
      break;
    case Key::Backspace:
    case Key::Delete: {
      const bool backward = key.key == Key::Backspace;
      if (lineJump) {  // Cmd+Backspace/Delete: to the line's start/end
        changed = eraseToLineEdge(field, backward);
      } else {
        changed = backward ? e.backspace(word) : e.deleteForward(word);
      }
      break;
    }
    case Key::Escape:
      if (!e.hasSelection()) {
        return false;  // nothing to cancel here: let it clear focus
      }
      e.moveTo(e.caret(), false);
      break;
    case Key::Enter:
      if (field.multiline && !command) {
        changed = e.insert(U'\n');
        break;
      }
      if (key.action == KeyAction::Press) {
        entity.emit<TextSubmitted>();
      }
      return true;
    case Key::A:
      if (!command) {
        return typing;
      }
      e.selectAll();
      break;
    case Key::Z:
    case Key::Y:
      if (!command) {
        return typing;
      }
      // Ctrl+Z undoes, Ctrl+Y or Ctrl+Shift+Z redoes (Cmd on a Mac).
      changed = key.key == Key::Z && !extend ? e.undo() : e.redo();
      break;
    case Key::C:
    case Key::X:
    case Key::V: {
      if (!command) {
        return typing;
      }
      const TextFieldServices* services = entity.world().try_get<TextFieldServices>();
      IClipboard* clipboard = services != nullptr ? services->clipboard : nullptr;
      if (clipboard == nullptr) {
        return true;
      }
      if (key.key == Key::V) {
        changed = e.insert(clipboard->clipboardText());
      } else if (e.hasSelection() && !field.password) {  // passwords are not copied out
        clipboard->setClipboardText(e.selectedText());
        if (key.key == Key::X) {
          changed = e.backspace();
        }
      }
      break;
    }
    default:
      // Other keys: typing (TextInput follows) is the field's; shortcuts it does not know
      // bubble on (e.g. Ctrl+S or Cmd+S to a global shortcut). On a Mac, Option+key types
      // characters, so only Cmd and Ctrl combinations bubble.
      if (mac) {
        return !(key.modifiers.super || key.modifiers.control);
      }
      return !(key.modifiers.control || key.modifiers.alt);
  }
  touch(field);
  if (changed) {
    entity.emit<TextChanged>();
  }
  return true;
}

// Byte offset under a point in the field's own coordinates.
std::size_t offsetAtPoint(const TextField& field, glm::vec2 rectSize, glm::vec2 local) {
  const float lineHeight = textFieldLineHeight(field, field.fontData->data());
  const float top = textFieldTextTop(field, field.fontData->data(), rectSize);
  const float row = std::floor((local.y - top) / lineHeight);
  const auto index = static_cast<std::size_t>(
      std::clamp(row, 0.0F, static_cast<float>(field.lines.size() - 1)));
  const float x = local.x - field.padding.x + field.scroll.x;
  return std::min(offsetInLine(field, field.lines[index], x), visualLineEnd(field, field.lines, index));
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
  return field.password ? std::string_view{field.masked} : std::string_view{field.text()};
}

std::size_t textFieldToDisplay(const TextField& field, std::size_t offset) {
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
  while (!line.empty() && line.back() == ' ') {
    line.remove_suffix(1);  // spaces a wrap broke after do not count for alignment
  }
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
      });
}

void updateTextFields(flecs::world& world, const PointerInteraction& interaction,
                      const PointerState& pointer, float seconds, const IRenderer& renderer,
                      flecs::entity root) {
  PLUM_ZONE_SCOPED;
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
    updateMask(field);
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
      const std::size_t offset = offsetAtPoint(field, rect.size, *pressLocal);
      if (pointer.modifiers.shift) {
        field.editor.moveTo(offset, /*extend=*/true);  // Shift+click extends the selection
        field.dragging = true;
      } else if (seconds - field.lastPressTime < kDoubleClickSeconds) {
        field.editor.selectWordAt(offset);
        field.dragging = false;
      } else {
        field.editor.moveTo(offset, false);
        field.dragging = true;
      }
      field.lastPressTime = seconds;
      touch(field);
    } else if (field.dragging && pointer.primaryDown && local) {
      const std::size_t offset = offsetAtPoint(field, rect.size, *local);
      if (offset != field.editor.caret()) {
        field.editor.moveTo(offset, true);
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
                         std::fmod(seconds - field.lastActivity, kBlinkPeriod) < kBlinkPeriod * 0.5F;
    if (entity.has<Focused>()) {
      // The next blink: when the caret turns on or off.
      const float half = kBlinkPeriod * 0.5F;
      requestFrame(world, half - std::fmod(seconds - field.lastActivity, half));
    }

    // After edits and caret moves, scroll so the caret is in view (multi-line fields can
    // also be scrolled away from it by wheel and scrollbar); never past the end.
    const std::size_t line = lineOf(field.lines, field.editor.caret());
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
      const float caret = caretXInLine(field, field.lines, field.editor.caret());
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
