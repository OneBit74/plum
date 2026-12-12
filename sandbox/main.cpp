#include <chrono>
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

// Overlapping translucent boxes on two layers, one of them rotating, to exercise
// premultiplied blending and (layer, z) ordering.
void drawDemo(engine::IRenderer& renderer, float seconds) {
  renderer.drawBox({.center = {640.0F, 360.0F}, .size = {900.0F, 500.0F},
                    .color = {0.20F, 0.22F, 0.30F, 1.0F}});
  renderer.drawBox({.center = {480.0F, 330.0F}, .size = {320.0F, 220.0F},
                    .color = {0.95F, 0.35F, 0.35F, 0.6F}, .z = 1.0F});
  renderer.drawBox({.center = {640.0F, 380.0F}, .size = {320.0F, 220.0F},
                    .color = {0.35F, 0.85F, 0.45F, 0.6F}, .z = 2.0F});
  renderer.drawBox({.center = {800.0F, 330.0F}, .size = {320.0F, 220.0F},
                    .color = {0.35F, 0.55F, 0.95F, 0.6F}, .z = 3.0F});
  // Submitted first but on layer 1, so it still draws on top of everything above.
  renderer.drawBox({.center = {640.0F, 360.0F}, .size = {180.0F, 180.0F}, .rotation = seconds,
                    .color = {1.0F, 1.0F, 1.0F, 0.35F}, .layer = 1});
}

}  // namespace

int main() {
  try {
    fruit::Injector<engine::Application> injector(getRootComponent);
    const auto start = std::chrono::steady_clock::now();
    injector.get<engine::Application*>()->run([start](engine::IRenderer& renderer) {
      const std::chrono::duration<float> elapsed = std::chrono::steady_clock::now() - start;
      drawDemo(renderer, elapsed.count());
    });
  } catch (const std::exception& error) {
    std::fprintf(stderr, "fatal: %s\n", error.what());
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}
