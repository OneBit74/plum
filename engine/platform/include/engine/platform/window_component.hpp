#pragma once

#include <fruit/fruit.h>

#include "engine/platform/clipboard.hpp"
#include "engine/platform/window.hpp"

namespace engine {

/// Binds IWindow and IClipboard to one GLFW window (the main window) and IWindowSystem to
/// the GLFW window system that made it (more windows, polling all of them). The caller
/// must provide a WindowConfig.
fruit::Component<fruit::Required<WindowConfig>, IWindow, IClipboard, IWindowSystem> getWindowComponent();

}  // namespace engine
