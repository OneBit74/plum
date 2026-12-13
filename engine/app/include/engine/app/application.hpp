#pragma once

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
  /// and this call does not return.
  void run(const FrameCallback& onFrame = {});

  /// One iteration of the loop: poll events, begin the frame, onFrame, end the frame.
  void runFrame(const FrameCallback& onFrame);

 private:
  IWindow* window_;
  IRenderer* renderer_;
};

}  // namespace engine
