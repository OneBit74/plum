#pragma once

#include <cstdint>
#include <functional>

#include <fruit/fruit.h>

#include "engine/platform/window.hpp"
#include "engine/render/renderer.hpp"

namespace engine {

/// The main loop. Everything it needs is injected, so tests can swap in mocks.
class Application {
 public:
  /// Called once per frame between beginFrame() and endFrame(), to submit draws.
  using FrameCallback = std::function<void(IRenderer&)>;

  INJECT(Application(IWindow* window, IRenderer* renderer))
      : window_(window), renderer_(renderer) {}

  /// Runs until the window closes. In a browser (Emscripten) the browser drives the frames
  /// and this call does not return. While the window is not visible (minimized; in a
  /// browser: the page is hidden) it pauses: no frames, the desktop loop sleeps in
  /// IWindow::waitEvents() instead of spinning. Time keeps passing meanwhile, so callbacks
  /// that use wall-clock time see a jump after a pause.
  void run(const FrameCallback& onFrame = {});

  /// One iteration of the loop: poll events, begin the frame, onFrame, end the frame.
  /// Skipped (after polling) while the window is not visible.
  void runFrame(const FrameCallback& onFrame);

  /// Frames skipped so far because the window was not visible.
  [[nodiscard]] std::uint64_t skippedFrames() const { return skippedFrames_; }

  /// How long the paused desktop loop sleeps at most before checking again.
  static constexpr double kPausedWaitSeconds = 0.25;

 private:
  IWindow* window_;
  IRenderer* renderer_;
  std::uint64_t skippedFrames_{0};
};

}  // namespace engine
