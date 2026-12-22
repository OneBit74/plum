// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <vector>

#include <glm/glm.hpp>

namespace plum {

/// Quadratic Bezier curve. Straight lines are stored as {p0, p2, p2}, as Slug expects.
struct QuadCurve {
  glm::vec2 p0{};
  glm::vec2 p1{};
  glm::vec2 p2{};
};

/// A glyph's outline in em space (font units / unitsPerEm), y up, origin on the baseline.
struct GlyphOutline {
  /// Closed contours; within one, each curve starts exactly where the previous one ends.
  std::vector<std::vector<QuadCurve>> contours;
  float advance{};  // em
};

/// Maximum deviation allowed when CFF cubics are converted to quadratics, in em.
inline constexpr float kCubicToQuadraticTolerance = 1.0F / 4096.0F;

/// Appends quadratic curves approximating the cubic (p0, c1, c2, p3) within `tolerance`.
/// The first piece starts exactly at p0 and the last ends exactly at p3.
void appendCubicAsQuadratics(glm::vec2 p0, glm::vec2 c1, glm::vec2 c2, glm::vec2 p3,
                             float tolerance, std::vector<QuadCurve>& out);

}  // namespace plum
