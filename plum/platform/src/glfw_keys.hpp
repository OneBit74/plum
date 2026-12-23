// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "plum/platform/input.hpp"

namespace plum::detail {

/// GLFW_KEY_* to Key: a place on the keyboard; Key::Unknown for keys the engine does not name.
[[nodiscard]] Key keyFromGlfw(int glfwKey);
/// The KeyEvent::key of the key at `place`, in the keyboard layout that is active now (GLFW
/// follows changes, but does not report them). `glfwKey` and `scancode` as in GLFW's callback.
[[nodiscard]] Key keyTyped(Key place, int glfwKey, int scancode);
/// GLFW_MOD_* bits to KeyModifiers.
[[nodiscard]] KeyModifiers modifiersFromGlfw(int glfwMods);

}  // namespace plum::detail
