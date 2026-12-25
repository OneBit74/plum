// SPDX-License-Identifier: MPL-2.0
#pragma once

// What scrolling by the wheel and by a finger share (internal to scroll.cpp and touch.cpp).

#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

namespace plum::detail {

/// The scroll containers that the wheel or a finger at `point` may scroll, innermost first:
/// those under it in the window (stacking context) in front there and those it sits in;
/// none behind a modal.
[[nodiscard]] std::vector<flecs::entity> scrollersAt(flecs::entity root, glm::vec2 point);

/// The TakesWheel entity that takes the wheel at `point`: the innermost one around the topmost
/// Interactive entity there, unless a ScrollContainer comes first.
[[nodiscard]] flecs::entity takesWheelAt(flecs::entity root, glm::vec2 point);

/// Whether a container has anything to scroll along `axis`.
[[nodiscard]] bool scrollsAlong(flecs::entity container, int axis);

/// Moves a container's offset by `delta` at once, as far as it goes. Whether it moved.
bool scrollNow(flecs::entity container, glm::vec2 delta);

}  // namespace plum::detail
