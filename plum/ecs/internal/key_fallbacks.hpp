// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal: what is built on the core of plum/ecs (menus, widgets) looks at the keys of a window
// before what has the focus gets them (previews), or after it and everything around it had them
// (fallbacks). Without this it would need observers on the application's root, and could not take
// Tab at all.

#include <vector>

#include <flecs.h>

#include "plum/platform/input.hpp"

namespace plum::detail {

/// A key a FocusManager has delivered.
struct DeliveredKey {
  flecs::entity root;   // the window's scene
  flecs::entity modal;  // its active modal (invalid: none), past which no key goes
  KeyEvent event;
  bool handled{false};  // somebody used it
  /// A release of the left Alt key that nothing came between since its press: no other key,
  /// no button. Opens menu bars on Windows and Linux.
  bool altTapped{false};
};

/// Adds a function that is called with every key delivered; true: it used the key. Not Tab,
/// which moves the focus. Adding a function again changes nothing.
void addKeyFallback(const flecs::world& world, bool (*fallback)(const DeliveredKey& key));

/// The functions added (a world singleton, registered with the focus components).
struct KeyFallbacks {
  std::vector<bool (*)(const DeliveredKey& key)> functions;
};

/// A key or a character a FocusManager is about to deliver.
struct ComingInput {
  flecs::entity root;     // the window's scene
  flecs::entity modal;    // its active modal (invalid: none), past which no key goes
  flecs::entity focused;  // what has the focus (invalid: nothing)
  const KeyEvent* key{nullptr};  // exactly one of these is set
  const TextEvent* text{nullptr};
  /// A preview that does not use a key may set where it goes instead of `focused`: it bubbles from
  /// there and then comes to the fallbacks, but does nothing else (no click, no focus moved).
  flecs::entity instead{};
};

/// Adds a function that sees every key press, repeat, release (Tab too) and character before it is
/// delivered; true: it used it, nobody else gets it and Tab does not move the focus. For a widget that
/// - has the keyboard already but not yet the focus: a menu opened in this frame, whose popup is
///   made after the input (context_menu.cpp);
/// - does something with Tab itself: look whether `focused` is a part of the widget.
/// A function is called per key, not per frame, and has to find out cheaply that it is not meant
/// (from `focused`, or a world singleton). A press that is a user action of its own calls
/// emitUserAction() before it acts. Adding a function again changes nothing.
void addInputPreview(const flecs::world& world, bool (*preview)(ComingInput& input));

/// The functions added (a world singleton, registered with the focus components).
struct InputPreviews {
  std::vector<bool (*)(ComingInput& input)> functions;
};

}  // namespace plum::detail
