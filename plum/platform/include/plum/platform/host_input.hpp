// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "plum/platform/gamepad.hpp"
#include "plum/platform/input.hpp"
#include "plum/platform/window.hpp"

namespace plum {

/// Collects a frame's input in a program that has windows and events of its own (a game the
/// UI is embedded in), where there is no IWindow to do it: call these from its event handlers,
/// in the order things happen, pass the result to the UI (`uiInput(input, seconds)`) and end
/// the frame with nextFrame(). Positions are logical pixels from the top left of the surface
/// the UI is drawn into.
class HostInput {
 public:
  void movePointer(glm::vec2 position) {
    pointer_.position = position;
    pointer_.inside = true;
  }
  void leavePointer() { pointer_.inside = false; }

  /// A button at the place of the last movePointer(). A click shorter than a frame counts.
  void primaryButton(bool down) {
    if (down == pointer_.primaryDown) {
      return;
    }
    pointer_.primaryDown = down;
    pointer_.buttonEvents.push_back({down, pointer_.position, pointer_.modifiers});
    if (down) {
      pointer_.pressPosition = pointer_.position;
    }
  }
  /// Whether the pointer is a finger from now on (PointerState::touch), for the UI to scroll by
  /// it: movePointer() and primaryButton(true) where it comes down.
  void setTouch(bool touch) { pointer_.touch = touch; }
  /// Where a second finger is while the first is down, and unset once it lifts: the two zoom and pan.
  void setSecondFinger(std::optional<glm::vec2> position) { pointer_.secondFinger = position; }
  /// Zooming by a gesture that the program's windows report as such, see PointerState::pinch.
  void pinch(float steps) { pointer_.pinch += steps; }
  /// The system took the finger away: its press ends without a click.
  void cancelPrimary() {
    if (pointer_.primaryDown) {
      primaryButton(false);
      pointer_.buttonEvents.back().cancelled = true;
    }
    pointer_.secondFinger.reset();
  }
  void middleButton(bool down) {
    if (down != pointer_.middleDown) {
      pointer_.middleDown = down;
      pointer_.middleEvents.push_back({down, pointer_.position, pointer_.modifiers});
    }
  }
  void secondaryPress() { pointer_.secondaryPresses.push_back(pointer_.position); }
  /// In wheel steps; y > 0: up, x > 0: right.
  void wheel(glm::vec2 steps) { pointer_.wheel += steps; }
  void dropFiles(FileDrop files) { pointer_.fileDrops.push_back(std::move(files)); }

  /// The modifier keys held from now on, for the buttons and keys that follow.
  void setModifiers(KeyModifiers modifiers) { pointer_.modifiers = modifiers; }
  /// `key`: by what it types, for shortcuts; `place`: where it is on the keyboard, if the
  /// program tells the two apart (KeyLayout makes one of the other), see KeyEvent.
  void key(Key key, KeyAction action, Key place = Key::Unknown) {
    events_.emplace_back(KeyEvent{key, action, pointer_.modifiers, place != Key::Unknown ? place : key});
  }
  void text(char32_t codepoint) { events_.emplace_back(TextEvent{codepoint}); }
  /// What an input method composes, if the program has one (see CompositionEvent).
  void composition(CompositionEvent event) { events_.emplace_back(std::move(event)); }

  /// The connected gamepads as they are now, without dead zones (this applies them): once per
  /// frame, also with none. The events of their buttons are made from the changes. `active`:
  /// whether they are for the UI, false while the window has no focus.
  void updateGamepads(std::span<const Gamepad> pads, bool active = true) {
    gamepads_.update(pads, active);
    for (const GamepadEvent& event : gamepads_.takeEvents()) {
      events_.emplace_back(event);
    }
  }

  /// The program's window lost the focus: releases what is held, as no event will say so.
  void releaseAll() {
    primaryButton(false);
    middleButton(false);
    pointer_.secondFinger.reset();
    pointer_.modifiers = {};
  }

  [[nodiscard]] const PointerState& pointer() const { return pointer_; }
  [[nodiscard]] std::span<const InputEvent> events() const { return events_; }
  [[nodiscard]] std::span<const Gamepad> gamepads() const { return gamepads_.gamepads(); }

  /// Forgets what happened, after the UI had it; what is held and where the pointer is stay.
  void nextFrame() {
    events_.clear();
    pointer_.wheel = {};
    pointer_.pinch = 0.0F;
    pointer_.pressPosition.reset();
    pointer_.buttonEvents.clear();
    pointer_.secondaryPresses.clear();
    pointer_.middleEvents.clear();
    pointer_.fileDrops.clear();
  }

 private:
  PointerState pointer_;
  std::vector<InputEvent> events_;
  GamepadTracker gamepads_;
};

}  // namespace plum
