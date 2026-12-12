#pragma once

#include <fruit/fruit.h>

#include "engine/platform/window.hpp"

namespace engine {

/// Binds IWindow to the GLFW implementation. The caller must provide a WindowConfig.
fruit::Component<fruit::Required<WindowConfig>, IWindow> getWindowComponent();

}  // namespace engine
