// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "plum/platform/input.hpp"

namespace plum::detail {

/// GLFW_KEY_* to Key; Key::Unknown for keys the engine does not name.
[[nodiscard]] Key keyFromGlfw(int glfwKey);
/// GLFW_MOD_* bits to KeyModifiers.
[[nodiscard]] KeyModifiers modifiersFromGlfw(int glfwMods);

}  // namespace plum::detail
