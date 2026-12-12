#include <cstdio>
#include <cstdlib>
#include <exception>

#include <fruit/fruit.h>

#include "engine/app/application.hpp"
#include "engine/platform/window_component.hpp"
#include "engine/render/renderer_component.hpp"

namespace {

// The composition root: the only place that knows which implementations are used.
fruit::Component<engine::Application> getRootComponent() {
  return fruit::createComponent()
      .registerProvider([] {
        return engine::WindowConfig{.title = "Engine sandbox", .width = 1280, .height = 720};
      })
      .install(engine::getWindowComponent)
      .install(engine::getRendererComponent);
}

}  // namespace

int main() {
  try {
    fruit::Injector<engine::Application> injector(getRootComponent);
    injector.get<engine::Application*>()->run();
  } catch (const std::exception& error) {
    std::fprintf(stderr, "fatal: %s\n", error.what());
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}
