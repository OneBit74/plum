// SPDX-License-Identifier: MPL-2.0
// Makes the UiSystem and links plum_ui_core and a library that uses widgets, but not
// plum_widgets: the UiSystem knows them all the same (plum/ecs/linked.hpp).
#include <cstdio>

#include <flecs.h>

#include "counting_renderer.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/ui.hpp"
#include "private_widgets.hpp"

int main() {
  flecs::world world;
  plum::UiSystem ui{world};
  CountingRenderer renderer;
  const flecs::entity root = world.entity().set<plum::Transform2D>({});
  const flecs::entity control = addControl(root);
  ui.update(root, {}, renderer);
  int parts = 0;
  control.children([&](flecs::entity) { ++parts; });
  if (parts == 0) {
    std::fprintf(stderr, "private program: the UiSystem does not know the widgets\n");
    return 1;
  }
  std::printf("private program: ok\n");
  return 0;
}
