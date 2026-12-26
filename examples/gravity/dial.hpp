// SPDX-License-Identifier: MIT-0
// A control of the program's own: a round dial with an arrow, to choose a direction and a strength
// at once.
#pragma once

#include <string>

#include <flecs.h>
#include <glm/glm.hpp>

namespace gravity {

/// The arrow points along `value` as seen on the screen, however the dial itself is turned.
struct VectorDial {
  glm::vec2 value{0.0F};  // x to the right, y down
  float max{1.0F};        // its greatest length: an arrow up to the rim
};

/// Emitted on the dial when the user changed its value.
struct VectorChanged {
  glm::vec2 value{0.0F};
};

/// Registers the dial's system. Call it once, after making the UiSystem.
void registerDials(flecs::world& world);

/// Drag the arrow, or move it with the arrow keys; Home, or letting go near the middle, makes it
/// zero. `name` is for screen readers.
flecs::entity makeVectorDial(flecs::entity parent, const VectorDial& dial, std::string name);

/// Sets the value, no longer than `max`, and tells of it if it is a new one.
void changeDial(flecs::entity dial, glm::vec2 value);

}  // namespace gravity
