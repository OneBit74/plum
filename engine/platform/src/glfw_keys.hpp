#pragma once

#include "engine/platform/input.hpp"

namespace engine::detail {

/// GLFW_KEY_* to Key; Key::Unknown for keys the engine does not name.
[[nodiscard]] Key keyFromGlfw(int glfwKey);
/// GLFW_MOD_* bits to KeyModifiers.
[[nodiscard]] KeyModifiers modifiersFromGlfw(int glfwMods);

}  // namespace engine::detail
