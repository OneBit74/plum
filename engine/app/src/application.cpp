#include "engine/app/application.hpp"

#include "engine/core/profiling.hpp"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#endif

namespace engine {

void Application::runFrame(const FrameCallback& onFrame) {
  ENGINE_ZONE_SCOPED;
  window_->pollEvents();
  renderer_->beginFrame(window_->framebufferSize(), window_->contentScale());
  if (onFrame) {
    onFrame(*renderer_);
  }
  renderer_->endFrame();
  ENGINE_FRAME_MARK;
}

void Application::run(const FrameCallback& onFrame) {
#if defined(__EMSCRIPTEN__)
  // A web page cannot block in a loop: the browser calls us once per animation frame.
  // With simulate_infinite_loop the call never returns, so the caller's stack (and the
  // objects on it) stay alive while the page runs.
  struct Loop {
    Application* app;
    const FrameCallback* onFrame;
  };
  static Loop loop;
  loop = {this, &onFrame};
  emscripten_set_main_loop_arg(
      [](void* arg) {
        auto* l = static_cast<Loop*>(arg);
        l->app->runFrame(*l->onFrame);
      },
      &loop, 0, true);
#else
  while (!window_->shouldClose()) {
    runFrame(onFrame);
  }
#endif
}

}  // namespace engine
