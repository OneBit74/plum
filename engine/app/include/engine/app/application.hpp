#pragma once

#include <fruit/fruit.h>

#include "engine/platform/window.hpp"
#include "engine/render/renderer.hpp"

namespace engine {

/// The main loop. Everything it needs is injected, so tests can swap in mocks.
class Application {
 public:
  INJECT(Application(IWindow* window, IRenderer* renderer))
      : window_(window), renderer_(renderer) {}

  void run();

 private:
  IWindow* window_;
  IRenderer* renderer_;
};

}  // namespace engine
