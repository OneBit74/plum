// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal: what is built on the core of plum/ecs (menu bars) looks at the keys of a window
// after what has the focus and everything around it had them. Without this it would need
// observers on the application's root.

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

}  // namespace plum::detail
