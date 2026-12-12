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

  void run(const FrameCallback& onFrame = {});

 private:
  IWindow* window_;
  IRenderer* renderer_;
};

}  // namespace engine
