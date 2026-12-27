// SPDX-License-Identifier: MPL-2.0
// Internal: pointer shapes on turned entities. Also used by plum/dev.
#pragma once

#include <glm/glm.hpp>

#include "plum/platform/window.hpp"

namespace plum::detail {

/// A Resize shape as it looks on an entity placed by `world`: the nearest of the four. Other
/// shapes stay as they are.
[[nodiscard]] PointerShape turnedShape(PointerShape shape, const glm::mat3& world);

}  // namespace plum::detail
