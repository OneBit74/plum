// SPDX-License-Identifier: MPL-2.0
// Internal: drawing into other surfaces in the middle of a frame.
#pragma once

#include <glm/glm.hpp>

#include "plum/render/renderer.hpp"

namespace plum::detail {

/// Makes the surface that was current current again, with the size and scale it had.
class SurfaceScope {
 public:
  explicit SurfaceScope(IRenderer& renderer)
      : renderer_(renderer), surface_(renderer.currentSurface()), scale_(renderer.contentScale()), size_(glm::round(renderer.viewportSize() * scale_)) {}
  ~SurfaceScope() { renderer_.beginSurface(surface_, {static_cast<int>(size_.x), static_cast<int>(size_.y)}, scale_); }
  SurfaceScope(const SurfaceScope&) = delete;
  SurfaceScope& operator=(const SurfaceScope&) = delete;

 private:
  IRenderer& renderer_;
  SurfaceId surface_;
  float scale_;
  glm::vec2 size_;
};

}  // namespace plum::detail
