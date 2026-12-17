#pragma once

#include <fruit/fruit.h>

#include "engine/accessibility/accessibility.hpp"
#include "engine/platform/window.hpp"

namespace engine {

/// IAccessibility for the window: AccessKit where the build has it (ENGINE_ACCESSKIT;
/// macOS for now), otherwise an implementation that is never active.
fruit::Component<fruit::Required<IWindow, WindowConfig>, IAccessibility> getAccessibilityComponent();

}  // namespace engine
