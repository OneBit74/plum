#include "engine/app/application.hpp"

#include "engine/core/profiling.hpp"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#endif

namespace engine {

void Application::runFrame(const FrameCallback& onFrame) {
  ENGINE_ZONE_SCOPED;
  window_->pollEvents();
  // Nothing to show (minimized window, hidden page): no update, no rendering.
  if (!window_->isVisible()) {
    ++skippedFrames_;
    return;
  }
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
    if (!window_->isVisible()) {
      // Paused: sleep until something happens (restoring the window is an event) instead
      // of spinning; the timeout keeps shouldClose() and visibility checks going.
      window_->waitEvents(kPausedWaitSeconds);
      window_->pollEvents();
      ++skippedFrames_;
      continue;
    }
    runFrame(onFrame);
  }
#endif
}

}  // namespace engine
