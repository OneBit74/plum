#pragma once

#include "engine/platform/window.hpp"

namespace engine {

class IRenderer {
 public:
  virtual ~IRenderer() = default;

  virtual void beginFrame(FramebufferSize size) = 0;
  virtual void endFrame() = 0;
};

}  // namespace engine
