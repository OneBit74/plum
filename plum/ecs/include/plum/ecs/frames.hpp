// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <limits>

#include <flecs.h>

namespace plum {

/// What the UI needs next, for on-demand frames (Application::setOnDemand): the soonest
/// frame anything asked for, in seconds from now (0: as soon as possible; infinity:
/// nothing until input). A world singleton, set at registration.
struct FrameDemand {
  float in{std::numeric_limits<float>::infinity()};
};

/// Asks for a frame within `inSeconds` (0: the next one). The engine calls it for what
/// moves on its own: Animated callbacks that are not paused or hidden, smooth scrolling and
/// auto-scroll, indeterminate progress bars, a sliding switch knob, the caret blink, a
/// tooltip's or a submenu's delay. Call it
/// from your own code when something changes without input (a timer, a network reply).
/// Safe inside event handlers.
void requestFrame(const flecs::world& world, float inSeconds = 0.0F);

/// The soonest requested frame since the last call, and forgets the requests.
/// UiSystem::nextFrameIn() calls it.
[[nodiscard]] float takeFrameDemand(const flecs::world& world);

}  // namespace plum
