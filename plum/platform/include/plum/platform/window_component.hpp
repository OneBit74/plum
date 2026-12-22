// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <fruit/fruit.h>

#include "plum/platform/clipboard.hpp"
#include "plum/platform/window.hpp"

namespace plum {

/// Binds IWindow and IClipboard to one GLFW window (the main window) and IWindowSystem to
/// the GLFW window system that made it (more windows, polling all of them). The caller
/// must provide a WindowConfig.
fruit::Component<fruit::Required<WindowConfig>, IWindow, IClipboard, IWindowSystem> getWindowComponent();

}  // namespace plum
