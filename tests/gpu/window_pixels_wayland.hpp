// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <optional>

#include <glm/glm.hpp>

#include "plum/platform/window.hpp"
#include "plum/render/renderer.hpp"

namespace plum::testing_support {

/// What the compositor shows there, asked with grim (PLUM_TEST_GRIM; tools/wayland-test.sh).
/// The place is the compositor's: windows do not know theirs. Scale 1.
std::optional<Screenshot> waylandPixels(glm::ivec2 place, FramebufferSize size);

}  // namespace plum::testing_support
