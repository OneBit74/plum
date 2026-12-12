#pragma once

#include <glm/glm.hpp>

namespace engine {

struct Transform2D {
  glm::vec2 position{0.0F};
  float rotation{0.0F};  // radians
  glm::vec2 scale{1.0F};
};

}  // namespace engine
