#pragma once

#include <string>

#include <flecs.h>
#include <glm/glm.hpp>

#include "engine/ecs/interaction.hpp"
#include "engine/platform/clipboard.hpp"
#include "engine/platform/window.hpp"
#include "engine/render/renderer.hpp"
#include "engine/text/text_editor.hpp"

namespace engine {

/// A single-line editable text field. The entity must be laid out (LayoutItem) so it has a
/// LayoutRect; give it a BoxVisual for a background. Its fit size comes from the
/// placeholder (plus padding), never from the typed text, which scrolls inside instead. Adding the component also adds
/// Interactive, Focusable and AcceptsText.
///
/// Keys while focused: Left/Right (Ctrl: by word, Shift: select), Home/End, Backspace /
/// Delete (Ctrl: by word), Ctrl+A, Ctrl+C / Ctrl+X / Ctrl+V, Enter (emits TextSubmitted),
/// Escape (clears the selection). Mouse: click places the caret, drag selects, double
/// click selects a word. Every edit emits TextChanged on the entity.
struct TextField {
  FontId font{};
  float size{16.0F};  // pixels per em
  std::string placeholder{};
  glm::vec2 padding{8.0F, 5.0F};
  glm::vec4 color{0.92F, 0.92F, 0.95F, 1.0F};
  glm::vec4 placeholderColor{0.45F, 0.47F, 0.55F, 1.0F};
  glm::vec4 selectionColor{0.30F, 0.45F, 0.90F, 0.55F};
  glm::vec4 caretColor{1.0F, 1.0F, 1.0F, 1.0F};

  // Editing state, maintained by the text field system.
  TextEditor editor{};
  float scroll{0.0F};          // pixels the text is shifted left to keep the caret visible
  float lastActivity{0.0F};    // seconds of the last edit or caret move (caret blink)
  bool caretVisible{false};
  bool dragging{false};
  float lastPressTime{-1.0F};  // for double clicks

  [[nodiscard]] const std::string& text() const { return editor.text(); }
};

/// Events emitted on the text field's entity.
struct TextChanged {};
struct TextSubmitted {};

/// Registers TextField and its events, and the observers that apply KeyInput/TextInput to
/// focused fields. `clipboard` may be null (copy and paste then do nothing); it must
/// outlive the world.
void registerTextFieldComponents(flecs::world& world, IClipboard* clipboard);

/// Per frame, after FocusManager::update(): mouse caret placement and selection, caret
/// blink, and horizontal scrolling to keep the caret in view.
void updateTextFields(flecs::world& world, const PointerInteraction& interaction,
                      const PointerState& pointer, float seconds, const IRenderer& renderer);

}  // namespace engine
