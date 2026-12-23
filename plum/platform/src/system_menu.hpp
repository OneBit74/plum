// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <functional>
#include <memory>

#include "plum/platform/menu.hpp"

namespace plum::detail {

/// The platform's ISystemMenu (system_menu_<platform>.cpp), made after glfwInit(). `chosen` is
/// called when a choice arrives, so that a sleeping loop draws a frame.
[[nodiscard]] std::unique_ptr<ISystemMenu> makeSystemMenu(std::function<void()> chosen);

}  // namespace plum::detail
