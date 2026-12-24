// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal: windows stay inside the viewport (keep_in_view.cpp).

#include <flecs.h>
#include <glm/glm.hpp>

namespace plum::detail {

/// Shifts outermost windows back inside the viewport (see StackingContext::keepInView).
/// `fallback`: the size of a window that is not known. updateWidgets() does it before it
/// places what hangs on the windows; UiSystem where there are no widgets.
void keepWindowsInView(const flecs::world& world, glm::vec2 fallback);

}  // namespace plum::detail
