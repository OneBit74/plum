#include "engine/ecs/text_field.hpp"

#include <algorithm>
#include <cmath>

#include "engine/core/profiling.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/layout.hpp"

namespace engine {
namespace {

constexpr float kDoubleClickSeconds = 0.4F;
constexpr float kBlinkPeriod = 1.0F;

// World singleton: services the text field observers need.
struct TextFieldServices {
  IClipboard* clipboard{};
};

// Marks the field as just used: the caret stays solid for a moment. Anything but Up/Down
// also forgets the column Up/Down keep.
void touch(TextField& field, bool keepGoal = false) {
  field.lastActivity = -1.0F;
  if (!keepGoal) {
    field.goalX = -1.0F;
  }
}

// Visual lines for the current text (re-wrapped, since edits in this frame may have
// changed it since the last update).
std::vector<TextLine> currentLines(const TextField& field) {
  if (field.fontData == nullptr) {
    return {TextLine{0, field.text().size(), 0.0F}};
  }
  return wrapLines(field.fontData->data(), field.text(), field.size,
                   field.multiline ? field.wrapWidth : 0.0F);
}

std::string_view lineText(const TextField& field, const TextLine& line) {
  return std::string_view{field.text()}.substr(line.start, line.end - line.start);
}

// Caret x within its visual line.
float caretXInLine(const TextField& field, const std::vector<TextLine>& lines, std::size_t offset) {
  const TextLine& line = lines[lineOf(lines, offset)];
  return caretX(field.fontData->data(), lineText(field, line), field.size, offset - line.start);
}

std::size_t offsetInLine(const TextField& field, const TextLine& line, float x) {
  return line.start + offsetAtX(field.fontData->data(), lineText(field, line), field.size, x);
}

// End of a visual line for End: before the space a soft wrap broke after, so the caret
// stays on this line.
std::size_t visualLineEnd(const TextField& field, const std::vector<TextLine>& lines, std::size_t index) {
  const TextLine& line = lines[index];
  const bool softWrap = index + 1 < lines.size() && lines[index + 1].start == line.end;
  if (softWrap && line.end > line.start && field.text()[line.end - 1] == ' ') {
    return line.end - 1;
  }
  return line.end;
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

void onKey(flecs::entity entity, TextField& field, const KeyEvent& key) {
  if (key.action == KeyAction::Release) {
    return;
  }
  TextEditor& e = field.editor;
  const bool control = key.modifiers.control;
  const bool extend = key.modifiers.shift;
  bool changed = false;
  switch (key.key) {
    case Key::Left: e.moveLeft(control, extend); break;
    case Key::Right: e.moveRight(control, extend); break;
    case Key::Up:
    case Key::Down:
      if (field.multiline) {
        moveVertically(field, key.key == Key::Up ? -1 : 1, extend);
      }
      return;
    case Key::Home:
    case Key::End: {
      const bool home = key.key == Key::Home;
      if (!field.multiline || control || field.fontData == nullptr) {
        home ? e.moveHome(extend) : e.moveEnd(extend);
      } else {
        const std::vector<TextLine> lines = currentLines(field);
        const std::size_t line = lineOf(lines, e.caret());
        e.moveTo(home ? lines[line].start : visualLineEnd(field, lines, line), extend);
      }
      break;
    }
    case Key::Backspace: changed = e.backspace(control); break;
    case Key::Delete: changed = e.deleteForward(control); break;
    case Key::Escape: e.moveTo(e.caret(), false); break;
    case Key::Enter:
      if (field.multiline && !control) {
        changed = e.insert(U'\n');
        break;
      }
      if (key.action == KeyAction::Press) {
        entity.emit<TextSubmitted>();
      }
      return;
    case Key::A:
      if (control) {
        e.selectAll();
      }
      break;
    case Key::C:
    case Key::X:
    case Key::V: {
      if (!control) {
        return;
      }
      const TextFieldServices* services = entity.world().try_get<TextFieldServices>();
      IClipboard* clipboard = services != nullptr ? services->clipboard : nullptr;
      if (clipboard == nullptr) {
        return;
      }
      if (key.key == Key::V) {
        changed = e.insert(clipboard->clipboardText());
      } else if (e.hasSelection()) {
        clipboard->setClipboardText(e.selectedText());
        if (key.key == Key::X) {
          changed = e.backspace();
        }
      }
      break;
    }
    default:
      return;
  }
  touch(field);
  if (changed) {
    entity.emit<TextChanged>();
  }
}

// Byte offset under a window-space point.
std::size_t offsetAtPoint(const TextField& field, glm::vec2 rectSize, const glm::mat3& world,
                          glm::vec2 point) {
  const glm::vec2 local{glm::inverse(world) * glm::vec3{point, 1.0F}};
  const float lineHeight = textFieldLineHeight(field, field.fontData->data());
  const float top = textFieldTextTop(field, field.fontData->data(), rectSize);
  const float row = std::floor((local.y - top) / lineHeight);
  const auto index = static_cast<std::size_t>(
      std::clamp(row, 0.0F, static_cast<float>(field.lines.size() - 1)));
  const float x = local.x - field.padding.x + field.scroll.x;
  return std::min(offsetInLine(field, field.lines[index], x), visualLineEnd(field, field.lines, index));
}

}  // namespace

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
        entity.observe<KeyInput>([entity](KeyInput& input) {
          if (TextField* field = entity.try_get_mut<TextField>()) {
            onKey(entity, *field, input.event);
          }
        });
        entity.observe<TextInput>([entity](TextInput& input) {
          TextField* field = entity.try_get_mut<TextField>();
          if (field != nullptr && field->editor.insert(input.codepoint)) {
            touch(*field);
            entity.emit<TextChanged>();
          }
        });
      });
}

void updateTextFields(flecs::world& world, const PointerInteraction& interaction,
                      const PointerState& pointer, float seconds, const IRenderer& renderer) {
  ENGINE_ZONE_SCOPED;
  world.each([&](flecs::entity entity, TextField& field, const LayoutRect& rect,
                 const WorldTransform2D& placement) {
    field.fontData = renderer.font(field.font.id());
    if (field.fontData == nullptr) {
      return;
    }
    // Glyphs for typed or pasted characters the font has not built yet.
    field.fontData->ensureGlyphs(std::string_view{field.text()});
    field.fontData->ensureGlyphs(std::string_view{field.placeholder});
    field.editor.setMultiline(field.multiline);
    const glm::vec2 inner = glm::max(rect.size - (2.0F * field.padding), glm::vec2{1.0F});
    field.wrapWidth = inner.x;
    field.lines = currentLines(field);

    // Mouse: a press places the caret (a quick second press selects a word), dragging
    // extends the selection from there.
    if (interaction.pressedThisFrame() && interaction.pressTarget() == entity) {
      const std::size_t offset = offsetAtPoint(field, rect.size, placement.matrix, pointer.pressPoint());
      if (seconds - field.lastPressTime < kDoubleClickSeconds) {
        field.editor.selectWordAt(offset);
        field.dragging = false;
      } else {
        field.editor.moveTo(offset, false);
        field.dragging = true;
      }
      field.lastPressTime = seconds;
      touch(field);
    } else if (field.dragging && pointer.primaryDown) {
      const std::size_t offset = offsetAtPoint(field, rect.size, placement.matrix, pointer.position);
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

    // Scroll so the caret stays in view, and never past the end of the text.
    const std::size_t line = lineOf(field.lines, field.editor.caret());
    if (field.multiline) {
      const float lineHeight = textFieldLineHeight(field, field.fontData->data());
      const float caretTop = static_cast<float>(line) * lineHeight;
      if (caretTop + lineHeight - field.scroll.y > inner.y) {
        field.scroll.y = caretTop + lineHeight - inner.y;
      }
      if (caretTop - field.scroll.y < 0.0F) {
        field.scroll.y = caretTop;
      }
      const float content = static_cast<float>(field.lines.size()) * lineHeight;
      field.scroll.y = std::clamp(field.scroll.y, 0.0F, std::max(0.0F, content - inner.y));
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
  });
}

}  // namespace engine
