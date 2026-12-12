#pragma once

#include <cstdint>
#include <string>

#include <glm/glm.hpp>

#include "engine/render/box.hpp"
#include "engine/render/text.hpp"

namespace engine {

/// Placement relative to the parent entity (flecs ChildOf), in pixels, y down.
/// Applied as scale, then rotation (radians, clockwise on screen), then translation.
struct Transform2D {
  glm::vec2 position{0.0F};
  float rotation{0.0F};
  glm::vec2 scale{1.0F};
};

/// Parent world transform * local transform; written by updateWorldTransforms().
struct WorldTransform2D {
  glm::mat3 matrix{1.0F};
};

/// Draw order across the whole scene; without it an entity draws at layer 0, z 0 and
/// ties keep scene order (parents before children, siblings in creation order).
struct DrawOrder {
  std::uint8_t layer{0};
  float z{0.0F};
};

/// A filled rectangle centered on the entity's origin.
struct BoxVisual {
  glm::vec2 size{0.0F};
  glm::vec4 color{1.0F};  // straight alpha
};

/// Text whose pen starts on the baseline at the entity's origin.
struct TextVisual {
  FontId font{};
  std::string text;      // UTF-8
  float size{16.0F};     // pixels per em
  glm::vec4 color{1.0F};  // straight alpha
};

/// Tag: the entity and its whole subtree are not drawn.
struct Hidden {};

}  // namespace engine
