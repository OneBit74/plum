// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <vector>

#include "plum/platform/gamepad.hpp"

struct GLFWgamepadstate;

namespace plum::detail {

#if !defined(__EMSCRIPTEN__)
/// GLFW's state as a Gamepad (triggers from 0 on, no dead zones yet). Without id and name.
[[nodiscard]] Gamepad gamepadOf(const GLFWgamepadstate& state);
#endif

/// The connected gamepads as they are now, without dead zones: those whose layout GLFW's
/// mapping database, or the browser, knows.
[[nodiscard]] std::vector<Gamepad> readGamepads();

}  // namespace plum::detail
