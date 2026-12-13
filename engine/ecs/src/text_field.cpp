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

// Marks the field as just used: the caret stays solid for a moment.
void touch(TextField& field) { field.lastActivity = -1.0F; }

void onKey(flecs::entity entity, TextField& field, const KeyEvent& key) {
  if (key.action == KeyAction::Release) {
    return;
  }
  TextEditor& e = field.editor;
  const bool word = key.modifiers.control;
  const bool extend = key.modifiers.shift;
  bool changed = false;
  switch (key.key) {
    case Key::Left: e.moveLeft(word, extend); break;
    case Key::Right: e.moveRight(word, extend); break;
    case Key::Home: e.moveHome(extend); break;
    case Key::End: e.moveEnd(extend); break;
    case Key::Backspace: changed = e.backspace(word); break;
    case Key::Delete: changed = e.deleteForward(word); break;
    case Key::Escape: e.moveTo(e.caret(), false); break;
    case Key::Enter:
      if (key.action == KeyAction::Press) {
        entity.emit<TextSubmitted>();
      }
      return;
    case Key::A:
      if (key.modifiers.control) {
        e.selectAll();
      }
      break;
    case Key::C:
    case Key::X:
    case Key::V: {
      if (!key.modifiers.control) {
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

// Local x inside the text (pixels from the text start) for a window-space point.
float textX(const TextField& field, const glm::mat3& world, glm::vec2 point) {
  const glm::vec2 local{glm::inverse(world) * glm::vec3{point, 1.0F}};
  return local.x - field.padding.x + field.scroll;
}

}  // namespace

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
    const auto font = renderer.fontData(field.font);
    if (font == nullptr) {
      return;
    }
    const std::string& text = field.editor.text();

    // Mouse: a press places the caret (a quick second press selects a word), dragging
    // extends the selection from there.
    if (interaction.pressedThisFrame() && interaction.pressTarget() == entity) {
      const std::size_t offset = offsetAtX(*font, text, field.size, textX(field, placement.matrix, pointer.position));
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
      const std::size_t offset = offsetAtX(*font, text, field.size, textX(field, placement.matrix, pointer.position));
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

    // Scroll so the caret stays inside the field, and never past the end of the text.
    const float inner = std::max(rect.size.x - (2.0F * field.padding.x), 1.0F);
    const float caret = caretX(*font, text, field.size, field.editor.caret());
    const float end = caretX(*font, text, field.size, text.size());
    if (caret - field.scroll > inner - 1.0F) {
      field.scroll = caret - inner + 1.0F;
    }
    if (caret - field.scroll < 0.0F) {
      field.scroll = caret;
    }
    field.scroll = std::clamp(field.scroll, 0.0F, std::max(0.0F, end - inner + 1.0F));
  });
}

}  // namespace engine
