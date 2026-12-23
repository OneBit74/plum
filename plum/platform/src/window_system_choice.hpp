// SPDX-License-Identifier: MPL-2.0
// Internal: which of Linux's window systems the program uses.
#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

namespace plum::detail {

enum class WindowSystemChoice : std::uint8_t { X11,
                                               Wayland };

/// From PLUM_WINDOW_SYSTEM (null or empty: X11, on a Wayland desktop through XWayland). Throws
/// std::runtime_error for a value that is none.
[[nodiscard]] inline WindowSystemChoice windowSystemChoice(const char* value) {
  const std::string_view name{value != nullptr ? value : ""};
  if (name.empty() || name == "x11") {
    return WindowSystemChoice::X11;
  }
  if (name == "wayland") {
    return WindowSystemChoice::Wayland;
  }
  throw std::runtime_error("PLUM_WINDOW_SYSTEM: \"" + std::string{name} + "\" is no window system (x11 or wayland)");
}

/// Why the chosen one did not start. `supported`: GLFW was built with it; `display`: what
/// names the display (WAYLAND_DISPLAY), may be null.
[[nodiscard]] inline std::string windowSystemFailure(WindowSystemChoice choice, bool supported, const char* display) {
  if (choice == WindowSystemChoice::X11) {
    return "glfwInit failed";
  }
  if (!supported) {
    return "PLUM_WINDOW_SYSTEM=wayland: this program was built without Wayland; unset it to use X11";
  }
  return "PLUM_WINDOW_SYSTEM=wayland: no Wayland compositor answers (WAYLAND_DISPLAY is " +
         (display != nullptr ? "\"" + std::string{display} + "\"" : std::string{"not set"}) + "); unset it to use X11";
}

}  // namespace plum::detail
