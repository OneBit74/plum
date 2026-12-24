// SPDX-License-Identifier: MIT-0
// The code of lesson 2 (see lessons.hpp).
#include "plum/ecs/widgets.hpp"

#include "lessons.hpp"

namespace tutorial {
namespace {

void threeLabels(flecs::entity page) {
  // clang-format off
  // guide:begin three-labels
  plum::makeLabel(page, "My tasks", 28.0F);
  plum::makeLabel(page, "Everything you see here is made in buildScene().");
  plum::makeLabel(page, "This is the third label.");
  // guide:end
  // clang-format on
}

}  // namespace

std::vector<Example> firstWindow() {
  return {
      {"three-labels", "Three lines of text, the first one large", threeLabels},
  };
}

}  // namespace tutorial
