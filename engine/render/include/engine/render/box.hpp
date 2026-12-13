#pragma once

#include <array>
#include <cstdint>

#include <optional>

#include <glm/glm.hpp>

#include "engine/render/clip_rect.hpp"

namespace engine {

/// Selects shader program, blend state and uniforms. Batches break when it changes.
using MaterialId = std::uint16_t;
inline constexpr MaterialId kSolidColorMaterial = 0;

/// A filled rectangle in window pixels (origin top-left, y down).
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
  std::optional<ClipRect> clip{};  // window-pixel scissor; none draws everywhere
  /// Per-corner colors (straight alpha; top-left, top-right, bottom-right, bottom-left)
  /// instead of `color`: gradients. Interpolated across the quad's two triangles, which is
  /// exact for gradients along one axis.
  std::optional<std::array<glm::vec4, 4>> cornerColors{};
};

}  // namespace engine
