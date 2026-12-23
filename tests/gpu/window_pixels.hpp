// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <optional>

#include "plum/platform/window.hpp"
#include "plum/render/renderer.hpp"

namespace plum::testing_support {

/// What the window system shows in the window, read from it rather than from the GPU; unset
/// where it cannot tell (the window is not shown). X11 only.
std::optional<Screenshot> windowPixels(const IWindow& window);

}  // namespace plum::testing_support
