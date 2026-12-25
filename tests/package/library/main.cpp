// SPDX-License-Identifier: MPL-2.0
#include <cstdio>

#include "my_widgets/rating.hpp"
#include "plum/assets/program_directory.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/testing/test_ui.hpp"

int main() {
  plum::testing::TestUi test{{.assets = plum::programDirectory() / PLUM_APP_ASSETS_DIR, .font = "fonts/Inter-Regular.ttf"}};
  if (!my_widgets::install(test.world()).empty()) {
    return 1;
  }
  const flecs::entity rating = my_widgets::makeRating(test.root(), {.value = 1});
  const flecs::entity icon = plum::spawn(test.root(), plum::ImageVisual{.path = "test-notes/icons/note.png"});
  test.frame();
  bool ok = !icon.get<plum::ImageVisual>().image.isMissing();
  rating.children([&](flecs::entity child) {
    if (const auto* star = child.try_get<plum::ImageVisual>()) {
      ok = ok && !star->image.isMissing();
    }
  });
  std::printf("library check: %s\n", ok ? "ok" : "an image of a library is missing");
  return ok ? 0 : 1;
}
