#pragma once

#include <glm/glm.hpp>

namespace engine {

/// An axis-aligned rectangle in window pixels (origin top-left, y down). Drawing with one
/// keeps pixels outside it untouched (a GPU scissor). Clip changes break batches.
struct ClipRect {
  glm::vec2 min{0.0F};
  glm::vec2 max{0.0F};

  [[nodiscard]] bool empty() const { return max.x <= min.x || max.y <= min.y; }
  friend bool operator==(const ClipRect&, const ClipRect&) = default;
};

/// The part both rectangles cover (empty if they do not overlap).
[[nodiscard]] inline ClipRect intersect(const ClipRect& a, const ClipRect& b) {
  return {glm::max(a.min, b.min), glm::min(a.max, b.max)};
}

}  // namespace engine
