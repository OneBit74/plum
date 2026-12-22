// SPDX-License-Identifier: MPL-2.0
// Internal: what the path files share.
#pragma once

#include <glm/glm.hpp>

namespace plum {

/// `v` with length 1, or `fallback` when it has none (to speak of).
[[nodiscard]] inline glm::vec2 normalizeOr(glm::vec2 v, glm::vec2 fallback) {
  const float length = glm::length(v);
  return length > 1e-12F ? v / length : fallback;
}

}  // namespace plum
