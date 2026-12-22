// SPDX-License-Identifier: MPL-2.0
// Internal: NativeWindow entities where no OS windows can be made (a browser page, no window
// system): each becomes a window inside the main one (InCanvasWindow).
#pragma once

#include <flecs.h>
#include <glm/glm.hpp>

namespace plum::detail {

/// Makes in-page windows of new NativeWindow entities under `root` (the main window's scene),
/// placed inside `viewport` (its size), so a saved place can be reached; for the others the
/// title, size and position follow the component, and `position` a drag.
void syncInPageWindows(flecs::entity root, glm::vec2 viewport);

}  // namespace plum::detail
