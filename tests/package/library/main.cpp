// SPDX-License-Identifier: MPL-2.0
#include <cstdio>

#include "my_widgets/rating.hpp"
#include "plum/assets/font_cache.hpp"
#include "plum/assets/program_directory.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/testing/ui_test.hpp"

int main() {
  plum::testing::UiTest test{{.assets = plum::programDirectory() / PLUM_APP_ASSETS_DIR, .font = "fonts/Inter-Regular.ttf"}};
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
  // A word list of PLUM's package comes the same way.
  plum::IFontCache* const fonts = plum::fontCache(test.world());
  const bool words = fonts != nullptr && fonts->loadWords("words-thai/thai.words");
  std::printf("library check: %s\n", !ok ? "an image of a library is missing" : words ? "ok"
                                                                                      : "the word list is missing");
  return ok && words ? 0 : 1;
}
