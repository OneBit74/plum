// SPDX-License-Identifier: MPL-2.0
// Uses widgets with a UiSystem from a library that links plum_ui_core alone: including a
// widget's header is enough for that UiSystem to know them (plum/ecs/linked.hpp).
#include <cstdio>

#include <flecs.h>

#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/widgets.hpp"
#include "split_host.hpp"

int main() {
  flecs::world world;
  const flecs::entity root = world.entity().set<plum::Transform2D>({});
  static flecs::entity slider;
  runFrame(world, root, [](flecs::entity parent) { slider = plum::spawn(parent, plum::Slider{.value = 0.5F}); });
  int parts = 0;
  slider.children([&](flecs::entity) { ++parts; });
  if (parts == 0) {
    std::fprintf(stderr, "split program: the UiSystem does not know the widgets\n");
    return 1;
  }
  std::printf("split program: ok\n");
  return 0;
}
