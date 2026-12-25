// SPDX-License-Identifier: MIT-0
// The code of lesson 15 (see lessons.hpp). What it changes in the app is in examples/tasks.
#include <string>

#include "plum/core/state.hpp"
#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/widgets.hpp"

#include "lessons.hpp"

namespace tutorial {
namespace {

// clang-format off
void anImage(flecs::entity page) {
  // guide:begin an-image
  plum::spawn(page, plum::ImageVisual{.path = "images/plum.png", .size = {96, 96}});
  // guide:end
}

void squashed(flecs::entity page) {
  // guide:begin squashed
  plum::spawn(page, plum::ImageVisual{.path = "images/plum.png", .size = {160, 60}});
  // guide:end
}

void missingImage(flecs::entity page) {
  // guide:begin missing-image
  plum::spawn(page, plum::ImageVisual{.path = "images/plumm.png", .size = {96, 96}});
  // guide:end
}

void paleImage(flecs::entity page) {
  // guide:begin pale-image
  plum::spawn(page, plum::ImageVisual{.path = "images/plum.png", .size = {96, 96},
                                      .tint = {1, 1, 1, 0.3F}});
  // guide:end
}

void imageButton(flecs::entity page) {
  // guide:begin image-button
  const flecs::entity picture = plum::spawn(
      page, plum::ImageVisual{.path = "images/plum.png", .size = {64, 64}},
      plum::Interactive{}, plum::Focusable{}, plum::Accessible{.name = "Eat a plum"});

  const plum::State<int> eaten{0};
  picture.observe<plum::Click>([eaten](plum::Click&) { eaten.set(eaten.get() + 1); });
  plum::bindText(plum::makeLabel(page, ""), [eaten] {
    return "Eaten: " + std::to_string(eaten.get());
  });
  // guide:end
}
// clang-format on

}  // namespace

std::vector<Example> images() {
  return {
      {"an-image", "A plum", anImage},
      {"squashed", "The same plum, wide and flat", squashed},
      {"missing-image", "A checkerboard in magenta and black", missingImage},
      {"pale-image", "A pale plum", paleImage},
      {"image-button", "A plum that can be pressed, and how often it was", imageButton},
  };
}

}  // namespace tutorial
