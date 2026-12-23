// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <algorithm>
#include <cmath>
#include <limits>

#include <glm/glm.hpp>

#include "plum/render/clip_rect.hpp"

namespace plum {

// 2D affine transforms as glm::mat3 (column-major, points as (x, y, 1)), in window pixels
// with y down, so a positive rotation turns clockwise on screen.

/// translate * rotate * scale: scales first, then rotates (radians), then translates.
[[nodiscard]] inline glm::mat3 affine2D(glm::vec2 translation, float rotation = 0.0F,
                                        glm::vec2 scale = glm::vec2{1.0F}) {
  const float c = std::cos(rotation);
  const float s = std::sin(rotation);
  return {glm::vec3{c * scale.x, s * scale.x, 0.0F}, glm::vec3{-s * scale.y, c * scale.y, 0.0F},
          glm::vec3{translation, 1.0F}};
}

/// The translation, rotation (radians) and scale an affine2D() transform was made from
/// (also of products of them, as world transforms are). A mirror shows as a negative y
/// scale; a skew (a non-uniform scale under a turn) is lost.
struct Affine2DParts {
  glm::vec2 translation{0.0F};
  float rotation{0.0F};
  glm::vec2 scale{1.0F};
};
[[nodiscard]] inline Affine2DParts decomposeAffine2D(const glm::mat3& m) {
  const glm::vec2 x{m[0][0], m[0][1]};
  const float scaleX = glm::length(x);
  const float det = (m[0][0] * m[1][1]) - (m[1][0] * m[0][1]);
  return {.translation = {m[2][0], m[2][1]},
          .rotation = std::atan2(x.y, x.x),
          .scale = {scaleX, scaleX > 0.0F ? det / scaleX : 0.0F}};
}

/// Rotation (radians) around `pivot`.
[[nodiscard]] inline glm::mat3 rotationAround(glm::vec2 pivot, float rotation) {
  return affine2D(pivot) * affine2D(glm::vec2{0.0F}, rotation) * affine2D(-pivot);
}

[[nodiscard]] inline glm::vec2 transformPoint(const glm::mat3& m, glm::vec2 p) {
  return glm::vec2{m * glm::vec3{p, 1.0F}};
}

/// Whether the transform only moves (no turn, scale or skew, but for rounding errors).
[[nodiscard]] inline bool isTranslation(const glm::mat3& m) {
  constexpr float kTolerance = 1e-5F;
  return std::abs(m[0][0] - 1.0F) <= kTolerance && std::abs(m[1][1] - 1.0F) <= kTolerance &&
         std::abs(m[0][1]) <= kTolerance && std::abs(m[1][0]) <= kTolerance;
}

/// Window-space bounding box of the local rectangle [lo, hi] under `m` (exact when `m`
/// does not rotate).
[[nodiscard]] inline ClipRect transformedBounds(const glm::mat3& m, glm::vec2 lo, glm::vec2 hi) {
  glm::vec2 min{std::numeric_limits<float>::max()};
  glm::vec2 max{std::numeric_limits<float>::lowest()};
  for (const glm::vec2 corner : {lo, glm::vec2{hi.x, lo.y}, hi, glm::vec2{lo.x, hi.y}}) {
    const glm::vec2 p = transformPoint(m, corner);
    min = glm::min(min, p);
    max = glm::max(max, p);
  }
  return {min, max};
}

/// Smallest factor by which the transform shrinks any direction (the smaller singular
/// value of its linear part). Used to keep glyph dilation at least one pixel on screen.
[[nodiscard]] inline float minScale(const glm::mat3& m) {
  const float a = m[0][0];
  const float b = m[1][0];
  const float c = m[0][1];
  const float d = m[1][1];
  const float sumSquares = (a * a) + (b * b) + (c * c) + (d * d);
  const float det = (a * d) - (b * c);
  const float root = std::sqrt(std::max((sumSquares * sumSquares) - (4.0F * det * det), 0.0F));
  return std::sqrt(std::max((sumSquares - root) * 0.5F, 0.0F));
}

/// Largest factor by which the transform stretches any direction (the larger singular value
/// of its linear part): how finely curves are divided for the screen.
[[nodiscard]] inline float maxScale(const glm::mat3& m) {
  const float a = m[0][0];
  const float b = m[1][0];
  const float c = m[0][1];
  const float d = m[1][1];
  const float sumSquares = (a * a) + (b * b) + (c * c) + (d * d);
  const float det = (a * d) - (b * c);
  const float root = std::sqrt(std::max((sumSquares * sumSquares) - (4.0F * det * det), 0.0F));
  return std::sqrt(std::max((sumSquares + root) * 0.5F, 0.0F));
}

}  // namespace plum
