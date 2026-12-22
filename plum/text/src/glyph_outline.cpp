// SPDX-License-Identifier: MPL-2.0
#include "plum/text/glyph_outline.hpp"

#include <algorithm>
#include <cmath>

namespace plum {
namespace {

glm::vec2 cubicPoint(glm::vec2 p0, glm::vec2 c1, glm::vec2 c2, glm::vec2 p3, float t) {
  const float u = 1.0F - t;
  return (u * u * u * p0) + (3.0F * u * u * t * c1) + (3.0F * u * t * t * c2) + (t * t * t * p3);
}

glm::vec2 cubicDerivative(glm::vec2 p0, glm::vec2 c1, glm::vec2 c2, glm::vec2 p3, float t) {
  const float u = 1.0F - t;
  return (3.0F * u * u * (c1 - p0)) + (6.0F * u * t * (c2 - c1)) + (3.0F * t * t * (p3 - c2));
}

}  // namespace

void appendCubicAsQuadratics(glm::vec2 p0, glm::vec2 c1, glm::vec2 c2, glm::vec2 p3,
                             float tolerance, std::vector<QuadCurve>& out) {
  // Replacing a cubic by the quadratic with control point (3 (c1 + c2) - (p0 + p3)) / 4
  // deviates by at most sqrt(3) / 36 * |p3 - 3 c2 + 3 c1 - p0|. Splitting the cubic into
  // n equal parameter ranges divides that bound by n^3.
  constexpr int kMaxPieces = 64;
  const float bound = std::sqrt(3.0F) / 36.0F * glm::length(p3 - (3.0F * c2) + (3.0F * c1) - p0);
  const int pieces =
      std::clamp(static_cast<int>(std::ceil(std::cbrt(bound / tolerance))), 1, kMaxPieces);

  glm::vec2 start = p0;
  for (int i = 0; i < pieces; ++i) {
    const float t0 = static_cast<float>(i) / static_cast<float>(pieces);
    const float t1 = static_cast<float>(i + 1) / static_cast<float>(pieces);
    const glm::vec2 end = (i + 1 == pieces) ? p3 : cubicPoint(p0, c1, c2, p3, t1);

    // Control points of the cubic restricted to [t0, t1], from the end tangents.
    const float scale = (t1 - t0) / 3.0F;
    const glm::vec2 q1 = start + (scale * cubicDerivative(p0, c1, c2, p3, t0));
    const glm::vec2 q2 = end - (scale * cubicDerivative(p0, c1, c2, p3, t1));

    out.push_back({start, ((3.0F * (q1 + q2)) - (start + end)) * 0.25F, end});
    start = end;
  }
}

}  // namespace plum
