#pragma once

#include <fruit/fruit.h>

#include "engine/platform/clipboard.hpp"
#include "engine/platform/window.hpp"

namespace engine {

/// Binds IWindow and IClipboard to one GLFW window. The caller must provide a WindowConfig.
fruit::Component<fruit::Required<WindowConfig>, IWindow, IClipboard> getWindowComponent();

}  // namespace engine
