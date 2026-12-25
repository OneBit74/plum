// SPDX-License-Identifier: MPL-2.0
// The widget library in tests/package/rating, which uses nothing but PLUM's public headers: does
// a widget from outside behave like the engine's own?
#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

#include "acme/rating/rating.hpp"
#include "plum/core/state.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"
#include "accessibility_fixture.hpp"
#include "test_image_cache.hpp"

namespace {

using acme::rating::Rating;
using plum::ImageVisual;
using plum::Key;

class WidgetLibraryTest : public plum::testing_support::UiFixture {
 protected:
  void SetUp() override { ASSERT_TRUE(acme::rating::install(world).empty()); }

  flecs::entity makeRating(Rating rating, plum::Transform2D place = {.position = {100, 100}}) {
    const flecs::entity panel = plum::spawn(root, place, plum::LayoutContainer{});
    const flecs::entity made = acme::rating::makeRating(panel, rating);
    made.observe<plum::ValueChanged>([this](plum::ValueChanged& e) { changes.push_back(e.value); });
    frame();
    return made;
  }
  static std::vector<flecs::entity> stars(flecs::entity rating) {
    std::vector<flecs::entity> found;
    rating.children([&](flecs::entity child) {
      if (child.has<ImageVisual>()) {
        found.push_back(child);
      }
    });
    return found;
  }
  int lit(flecs::entity rating) {
    int count = 0;
    for (const flecs::entity star : stars(rating)) {
      count += star.get<ImageVisual>().tint == plum::themeOf(world)[plum::ThemeColor::Accent] ? 1 : 0;
    }
    return count;
  }

  std::vector<double> changes;
};

TEST_F(WidgetLibraryTest, ShowsItsValueInTheFirstFrame) {
  const flecs::entity rating = makeRating({.value = 2, .max = 4});
  EXPECT_EQ(stars(rating).size(), 4U);
  EXPECT_EQ(lit(rating), 2);
  EXPECT_EQ(rating.get<plum::LayoutRect>().size, glm::vec2(104, 32));
  EXPECT_TRUE(changes.empty());
}

TEST_F(WidgetLibraryTest, InstallingAgainChangesNothing) {
  EXPECT_TRUE(acme::rating::install(world).empty());
  EXPECT_EQ(stars(makeRating({})).size(), 5U);
}

TEST_F(WidgetLibraryTest, AClickShowsInTheSameFrameAndKeysGoOnFromThere) {
  const flecs::entity rating = makeRating({});
  click(center(stars(rating)[2]));
  EXPECT_EQ(rating.get<Rating>().value, 3);
  EXPECT_EQ(lit(rating), 3);
  frame();  // the focus arrives
  press(Key::Right);
  EXPECT_EQ(lit(rating), 4);
  press(Key::Home);
  press(Key::Left);  // no further
  press(Key::End);
  EXPECT_EQ(changes, (std::vector<double>{3, 4, 0, 5}));
}

TEST_F(WidgetLibraryTest, TurnedAndScaledItsStarsAreHitWhereTheyAreDrawn) {
  const flecs::entity rating = makeRating({}, {.position = {300, 300}, .rotation = 0.7F, .scale = {2, 2}});
  click(center(stars(rating)[3]));
  EXPECT_EQ(rating.get<Rating>().value, 4);
}

TEST_F(WidgetLibraryTest, FollowsCodeStatesAndTheInspector) {
  const flecs::entity rating = makeRating({});
  rating.set<Rating>({.value = 1, .max = 3});
  frame();
  EXPECT_EQ(stars(rating).size(), 3U);
  EXPECT_EQ(lit(rating), 1);
  EXPECT_TRUE(plum::writeField<Rating>(rating, "max", "6"));
  const plum::State<int> state{5};
  plum::bind(rating, &Rating::value, state);
  frame();
  EXPECT_EQ(stars(rating).size(), 6U);
  EXPECT_EQ(lit(rating), 5);
  click(center(stars(rating)[1]));
  EXPECT_EQ(state.peek(), 2);
}

TEST_F(WidgetLibraryTest, FollowsTheTheme) {
  const flecs::entity rating = makeRating({.value = 2});
  world.set<plum::Theme>(plum::Theme::light());
  frame();
  EXPECT_EQ(lit(rating), 2);
}

TEST_F(WidgetLibraryTest, BringsItsIcon) {
  ON_CALL(renderer, addImage(testing::_)).WillByDefault(testing::Return(plum::ImageId{7}));
  plum::IRenderer* rendererInterface = &renderer;
  plum::AssetConfig config{PLUM_TEST_ASSETS_DIR};  // the program's, without a star in it
  fruit::Injector<plum::IImageCache> injector(plum::testing_support::getTestImageCacheComponent, rendererInterface, &config);
  plum::registerImageAssets(world, *injector.get<plum::IImageCache*>());
  const flecs::entity rating = makeRating({});
  const plum::ImageHandle& star = stars(rating)[0].get<ImageVisual>().image;
  EXPECT_FALSE(star.isMissing());
  EXPECT_EQ(star.size(), glm::uvec2(24, 24));
}

TEST_F(WidgetLibraryTest, AScreenReaderHearsTheValueInTheName) {
  const flecs::entity rating = makeRating({.value = 2});
  const std::vector<plum::AccessNode> nodes = plum::buildAccessTree(root, 1.0F, {});
  const auto node = std::ranges::find(nodes, rating.id(), &plum::AccessNode::id);
  ASSERT_NE(node, nodes.end());
  EXPECT_EQ(node->role, plum::AccessRole::Slider);
  EXPECT_EQ(node->name, "Rating, 2 of 5");
}

}  // namespace
