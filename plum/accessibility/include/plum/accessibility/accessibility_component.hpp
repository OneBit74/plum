// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <fruit/fruit.h>

#include "plum/accessibility/accessibility.hpp"
#include "plum/platform/window.hpp"

namespace plum {

/// IAccessibility for the window: AccessKit where the build has it (PLUM_ACCESSKIT;
/// macOS, Windows, Linux), the page's copy of the tree on the web, otherwise an implementation
/// that is never active.
fruit::Component<fruit::Required<IWindow, WindowConfig>, IAccessibility> getAccessibilityComponent();

}  // namespace plum
