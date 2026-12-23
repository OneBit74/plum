// SPDX-License-Identifier: MPL-2.0
// A library of a program's that links plum_ui_core alone (split_program.cpp).
#include "split_host.hpp"

#include "counting_renderer.hpp"
#include "plum/ecs/ui.hpp"

void runFrame(flecs::world& world, flecs::entity root, void (*build)(flecs::entity root)) {
  plum::UiSystem ui{world};
  CountingRenderer renderer;
  build(root);
  ui.update(root, {}, renderer);
}
