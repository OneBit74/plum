#pragma once

#include <span>

#include <flecs.h>

#include "engine/ecs/interaction.hpp"
#include "engine/platform/input.hpp"

namespace engine {

/// Tag: the entity can take keyboard focus (by Tab or by clicking it).
struct Focusable {};
/// Tag maintained by FocusManager: the entity has keyboard focus.
struct Focused {};
/// Tag: the entity edits text, so Enter and Space reach it as input instead of
/// activating it like a button.
struct AcceptsText {};

/// Events emitted on entities (subscribe with entity.observe<T>(...)).
struct FocusGained {};
struct FocusLost {};
/// A key event while the entity has focus (Tab presses are used for navigation). Bubbles
/// to the ancestors until an observer sets `handled`; with nothing focused it goes to the
/// scene root, so observers on the root act as global shortcuts.
struct KeyInput {
  KeyEvent event;
  bool handled{false};
};
/// A typed character while the entity has focus; bubbles like KeyInput.
struct TextInput {
  char32_t codepoint{};
  bool handled{false};
};

void registerFocusComponents(flecs::world& world);

/// Keyboard focus for one scene: Tab / Shift+Tab move through Focusable, visible entities
/// in scene order (wrapping), a press on a Focusable entity focuses it and a press
/// anywhere else clears focus. Key and text events go to the focused entity and bubble up
/// (see KeyInput); with nothing focused they go to `root`. Escape that nobody handled
/// clears focus. Enter or Space on a focused entity that is Interactive but not
/// AcceptsText emits Click (keyboard activation). Focus is dropped when the entity is
/// deleted or hidden.
class FocusManager {
 public:
  /// Call once per frame after PointerInteraction::update() (pass null to ignore the
  /// pointer), with the events from IWindow::inputEvents().
  void update(flecs::entity root, std::span<const InputEvent> events,
              const PointerInteraction* pointer);

  /// Moves focus to `entity` (or clears it for an invalid entity), emitting
  /// FocusLost/FocusGained.
  void focus(flecs::entity entity);
  [[nodiscard]] flecs::entity focused() const { return focused_; }

 private:
  void moveFocus(flecs::entity root, bool backwards);

  flecs::entity focused_;
};

}  // namespace engine
