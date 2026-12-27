// SPDX-License-Identifier: MPL-2.0
// Internal: what the path files share.
#pragma once

#include <glm/glm.hpp>

#include "plum/text/glyph_outline.hpp"

namespace plum {

/// `v` with length 1, or `fallback` when it has none (to speak of).
[[nodiscard]] inline glm::vec2 normalizeOr(glm::vec2 v, glm::vec2 fallback) {
  const float length = glm::length(v);
  return length > 1e-12F ? v / length : fallback;
}

[[nodiscard]] inline float cross(glm::vec2 a, glm::vec2 b) { return (a.x * b.y) - (a.y * b.x); }

/// The direction a quadratic leaves p0 (at = 0) or arrives at p2 (at = 1), robust to a
/// control point on an end.
[[nodiscard]] inline glm::vec2 endTangent(const QuadCurve& q, int at) {
  const glm::vec2 chord = normalizeOr(q.p2 - q.p0, {1.0F, 0.0F});
  return at == 0 ? normalizeOr(q.p1 - q.p0, chord) : normalizeOr(q.p2 - q.p1, chord);
}

}  // namespace plum
