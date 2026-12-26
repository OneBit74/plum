// Drives the widget as a user does, without a window or a GPU (plum/testing/ui_test.hpp).
#include <cstdio>
#include <vector>

#include <flecs.h>

#include "my_widgets/rating.hpp"
#include "plum/assets/program_directory.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/testing/ui_test.hpp"

namespace {

int failures = 0;

void check(bool ok, const char* what) {
  if (!ok) {
    std::fprintf(stderr, "failed: %s\n", what);
    ++failures;
  }
}

std::vector<flecs::entity> starsOf(flecs::entity rating) {
  std::vector<flecs::entity> stars;
  rating.children([&](flecs::entity child) {
    if (child.has<plum::ImageVisual>()) {  // its event handlers are children too
      stars.push_back(child);
    }
  });
  return stars;
}

}  // namespace

int main() {
  using my_widgets::Rating;
  plum::testing::UiTest test{{.assets = plum::programDirectory() / PLUM_APP_ASSETS_DIR}};  // plum_add_assets sets it
  check(my_widgets::install(test.world()).empty(), "the template files are right");
  check(my_widgets::install(test.world()).empty(), "installing again");

  // Turned, to see that clicks and keys go by what is drawn.
  const flecs::entity panel =
      plum::spawn(test.root(), plum::Transform2D{.position = {300, 200}, .rotation = 0.5F}, plum::LayoutContainer{});
  const flecs::entity rating = my_widgets::makeRating(panel, {.value = 2, .max = 4});
  std::vector<double> changes;
  rating.observe<plum::ValueChanged>([&](plum::ValueChanged& e) { changes.push_back(e.value); });
  const auto value = [&] { return rating.get<Rating>().value; };
  test.frame();

  check(starsOf(rating).size() == 4, "a star for each step");
  check(test.renderer().images.size() == 4, "the stars are drawn");
  check(!starsOf(rating)[0].get<plum::ImageVisual>().image.isMissing(), "the library's image is found");

  test.click(starsOf(rating)[2]);
  check(value() == 3, "a click on the third star");
  check(test.focused() == rating, "the click focuses the rating");
  test.press(plum::Key::Right);
  check(value() == 4, "the right arrow adds a star");
  test.press(plum::Key::Home);
  check(value() == 0, "Home takes all away");
  test.request(rating, plum::AccessAction::Increment);
  check(value() == 1, "a screen reader adds a star");
  test.request(rating, plum::AccessAction::SetValue, 9.0);
  check(value() == 4, "a value too large is the largest");
  check(test.accessNode(rating)->number == 4.0, "a screen reader is told the value");
  check(changes == std::vector<double>{3, 4, 0, 1, 4}, "ValueChanged for each change of the user's");

  rating.set<Rating>({.value = 1, .max = 6});
  test.frame();
  check(starsOf(rating).size() == 6, "the program changes the number of stars");
  check(changes.size() == 5, "no ValueChanged for what the program sets");

  std::printf(failures == 0 ? "rating: ok\n" : "rating: %d failed\n", failures);
  return failures == 0 ? 0 : 1;
}
