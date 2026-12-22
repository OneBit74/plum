// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

#include <glm/glm.hpp>

#include "plum/render/clip_rect.hpp"

namespace plum {

/// Selects shader program, blend state and uniforms. Batches break when it changes.
using MaterialId = std::uint16_t;
inline constexpr MaterialId kSolidColorMaterial = 0;

/// Corner radii in pixels, in the order top-left, top-right, bottom-right, bottom-left
/// (on screen, before rotation), like Box::cornerColors. glm::vec4{r} rounds all four.
using CornerRadii = glm::vec4;

/// A filled rectangle in window pixels (origin top-left, y down), optionally with rounded
/// corners and a border. Edges are antialiased (the quad is drawn one pixel larger and the
/// shader computes coverage from the distance to the shape).
struct Box {
  glm::vec2 center{0.0F};
  glm::vec2 size{0.0F};
  float rotation{0.0F};      // radians around the center; positive turns clockwise on screen
  glm::vec4 color{1.0F};     // straight (not premultiplied) RGBA in [0, 1]
  std::uint8_t layer{0};     // layers draw in increasing order
  float z{0.0F};             // order within a layer, lower draws first
  /// Groups draws between layer and z: within a layer, everything with a lower stack draws
  /// before anything with a higher one, whatever their z (stacking contexts, see the ECS).
  std::uint16_t stack{0};
  MaterialId material{kSolidColorMaterial};
  glm::mat3 transform{1.0F};  // applied after center/size/rotation (see affine2d.hpp)
  std::optional<ClipRect> clip{};  // window pixels drawn into; none draws everywhere
  /// A clip registered this frame (IRenderer::addClip): the draw is also cut to it and
  /// its parents (rounded, rotated, nested clips). kNoClipId: `clip` alone.
  ClipId clipId{kNoClipId};
  /// Per-corner colors (straight alpha; top-left, top-right, bottom-right, bottom-left)
  /// instead of `color`: gradients. Interpolated across the quad's two triangles, which is
  /// exact for gradients along one axis.
  std::optional<std::array<glm::vec4, 4>> cornerColors{};
  /// Rounded corners (see CornerRadii). Radii that do not fit are scaled down together
  /// as in CSS: adjacent radii never add up to more than their side.
  CornerRadii cornerRadii{0.0F};
  /// A border of this width inside the edge, following the corners, in `borderColor`
  /// (straight alpha); the inside keeps `color`. Give `color` alpha 0 for an outline only.
  float borderWidth{0.0F};
  glm::vec4 borderColor{0.0F};
  /// Blurs the edges, for shadows: the blur radius in pixels, as in CSS box-shadow (a
  /// Gaussian of standard deviation blur / 2 across the edge, following the corners). The
  /// quad grows by 1.5 x blur so the fade fits. Borders are not drawn on blurred boxes.
  float blur{0.0F};
};

/// `radii` made to fit `size` (CSS rules): negative radii become 0, and when two radii on
/// one side add up to more than the side, all four shrink by the same factor.
[[nodiscard]] inline CornerRadii fitCornerRadii(glm::vec2 size, CornerRadii radii) {
  radii = glm::max(radii, CornerRadii{0.0F});
  const glm::vec2 extent = glm::abs(size);
  float factor = 1.0F;
  const auto limit = [&](float side, float a, float b) {
    if (a + b > side) {
      factor = std::min(factor, side / (a + b));
    }
  };
  limit(extent.x, radii.x, radii.y);  // top
  limit(extent.x, radii.w, radii.z);  // bottom
  limit(extent.y, radii.x, radii.w);  // left
  limit(extent.y, radii.y, radii.z);  // right
  return radii * factor;
}

/// Coverage of a blurred edge at signed distance `d` (negative inside) for blur radius
/// `blur`: 0.5 at the edge, a Gaussian falloff (standard deviation blur / 2) across it. Uses
/// the same erf approximation as the box shader.
[[nodiscard]] inline float blurredCoverage(float d, float blur) {
  const float x = d / (blur * 0.5F * 1.41421356F);  // d / (sigma * sqrt(2))
  // erf(x) ~ sign(x) sqrt(1 - exp(-x^2 (4/pi + a x^2) / (1 + a x^2))), a = 0.147 (max error 1.3e-4)
  const float x2 = x * x;
  const float e = std::sqrt(1.0F - std::exp(-x2 * (1.27323954F + (0.147F * x2)) / (1.0F + (0.147F * x2))));
  return 0.5F - (0.5F * (x < 0.0F ? -e : e));
}

/// Signed distance from `p` (relative to the box center, y down) to a rounded rectangle
/// with half size `halfSize` and corner radii `radii` (fitted): negative inside. The box
/// shader computes the same.
[[nodiscard]] inline float roundedBoxDistance(glm::vec2 p, glm::vec2 halfSize, CornerRadii radii) {
  const float r = p.x > 0.0F ? (p.y > 0.0F ? radii.z : radii.y) : (p.y > 0.0F ? radii.w : radii.x);
  const glm::vec2 q = glm::abs(p) - halfSize + r;
  return std::min(std::max(q.x, q.y), 0.0F) + glm::length(glm::max(q, glm::vec2{0.0F})) - r;
}

/// Whether a window point lies inside a clip shape (the same test the shaders make).
[[nodiscard]] inline bool insideClipShape(const ClipShape& shape, glm::vec2 point) {
  const glm::vec3 local = shape.toLocal * glm::vec3{point, 1.0F};
  return roundedBoxDistance({local.x, local.y}, shape.halfSize, shape.radii) < 0.0F;
}

}  // namespace plum
