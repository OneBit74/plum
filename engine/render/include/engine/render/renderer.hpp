#pragma once

#include "engine/platform/window.hpp"
#include "engine/render/box.hpp"

namespace engine {

class IRenderer {
 public:
  virtual ~IRenderer() = default;

  virtual void beginFrame(FramebufferSize size) = 0;
  /// Queues a box for this frame; drawn at endFrame() in (layer, z, material) order.
  virtual void drawBox(const Box& box) = 0;
  virtual void endFrame() = 0;
};

}  // namespace engine
