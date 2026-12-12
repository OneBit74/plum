#include "engine/app/application.hpp"

#include "engine/core/profiling.hpp"

namespace engine {

void Application::run(const FrameCallback& onFrame) {
  while (!window_->shouldClose()) {
    ENGINE_ZONE_SCOPED;
    window_->pollEvents();
    renderer_->beginFrame(window_->framebufferSize());
    if (onFrame) {
      onFrame(*renderer_);
    }
    renderer_->endFrame();
    ENGINE_FRAME_MARK;
  }
}

}  // namespace engine
