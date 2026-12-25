// SPDX-License-Identifier: MPL-2.0
// What widget libraries stand on: their assets (plum/assets/library_assets.hpp), the UI for
// their tests (plum/testing), and the widget of widget-template/, beside that one's own test.
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#include "my_widgets/rating.hpp"
#include "plum/assets/library_assets.hpp"
#include "plum/core/state.hpp"
#include "plum/dev/asset_files.hpp"
#include "plum/dev/template_files.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/testing/test_ui.hpp"

namespace {

namespace fs = std::filesystem;
using my_widgets::Rating;
using plum::ImageVisual;
using plum::testing::TestUi;

int stars(flecs::entity rating, bool litOnly = false) {
  int count = 0;
  rating.children([&](flecs::entity child) {
    if (child.has<ImageVisual>()) {
      count += !litOnly || child.get<plum::Themed>().image == plum::ThemeColor::Accent ? 1 : 0;
    }
  });
  return count;
}

TEST(WidgetTemplate, FollowsStatesAndTheInspectorInTheSameFrame) {
  TestUi test;
  ASSERT_TRUE(my_widgets::install(test.world()).empty());
  const flecs::entity panel = plum::spawn(test.root(), plum::Transform2D{}, plum::LayoutContainer{});
  const flecs::entity rating = my_widgets::makeRating(panel, {.value = 2});
  test.frame();
  EXPECT_EQ(stars(rating), 5);
  EXPECT_EQ(stars(rating, true), 2);
  EXPECT_EQ(rating.get<plum::LayoutRect>().size, glm::vec2(128, 32));

  EXPECT_TRUE(plum::writeField<Rating>(rating, "max", "6"));
  const plum::State<int> state{5};
  plum::bind(rating, &Rating::value, state);
  test.frame();
  EXPECT_EQ(stars(rating), 6);
  EXPECT_EQ(stars(rating, true), 5);
  test.click({20, 20});
  EXPECT_EQ(state.peek(), 1);
}

// Directories of a program and of a library, which this program then links.
class LibraryAssetsTest : public ::testing::Test {
 protected:
  static void write(const fs::path& file, const std::string& text = "x") {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
  }
  void SetUp() override {
    fs::remove_all(directory);
    fs::create_directories(root);
    write(library / "star.png");
    write(library / "deep/moon@2x.png");
    if (std::ranges::none_of(plum::libraryAssets(), [](const plum::LibraryAssets& l) { return l.name == "test-library"; })) {
      plum::detail::addLibraryAssets("test-library", library);
    }
  }
  void TearDown() override { fs::remove_all(directory); }

  // Of this process: ctest runs each test in one of its own, several at a time.
  fs::path directory = fs::weakly_canonical(fs::temp_directory_path()) /
                       ("plum-library-assets-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::path root = directory / "program";
  fs::path library = directory / "library";
};

TEST_F(LibraryAssetsTest, AreFoundBelowTheLibrarysNameUnlessTheProgramHasItsOwn) {
  const auto file = [&](const char* path) { return plum::detail::assetFile(root, path); };
  EXPECT_EQ(file("test-library/star.png"), library / "star.png");
  EXPECT_EQ(file("test-library/deep/../star.png"), library / "star.png");
  EXPECT_EQ(file("test-library/deep/moon.png"), library / "deep/moon.png");
  EXPECT_EQ(file("star.png"), root / "star.png");
  EXPECT_EQ(file("test-library-2/star.png"), root / "test-library-2/star.png");
  EXPECT_EQ(plum::detail::assetFile(root, library / "star.png"), library / "star.png");

  write(root / "test-library/star.png");
  EXPECT_EQ(file("test-library/star.png"), root / "test-library/star.png");
  write(root / "test-library/deep/moon@2x.png");
  EXPECT_EQ(file("test-library/deep/moon.png"), root / "test-library/deep/moon.png");
}

#if PLUM_DEV_TOOLS
TEST_F(LibraryAssetsTest, AreWatchedLikeTheProgramsOwn) {
  fs::copy_file(fs::path{PLUM_TEST_ASSETS_DIR} / "images/pixels-4x2.png", library / "star.png", fs::copy_options::overwrite_existing);
  TestUi test{{.assets = root}};
  const flecs::entity icon = plum::spawn(test.root(), plum::Transform2D{}, ImageVisual{.path = "test-library/star.png"});
  std::vector<std::string> reloaded;
  plum::dev::watchAssets(test.world(), {.interval = std::chrono::milliseconds(5), .reloaded = [&](const plum::dev::AssetReload& r) { reloaded.push_back(r.file); }});
  test.frame();
  ASSERT_EQ(icon.get<ImageVisual>().image.size(), glm::uvec2(4, 2));
  fs::copy_file(fs::path{PLUM_TEST_ASSETS_DIR} / "images/icon-128.png", library / "star.png", fs::copy_options::overwrite_existing);
  for (int i = 0; i < 1000 && reloaded.empty(); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    test.frame();
  }
  EXPECT_EQ(reloaded, std::vector<std::string>{"test-library/star.png"});
  EXPECT_NE(icon.get<ImageVisual>().image.size(), glm::uvec2(4, 2));
}
#endif

#if PLUM_DEV_TOOLS
TEST_F(LibraryAssetsTest, ALibrarysTemplatesAreNotSavedIntoTheProgramsFolder) {
  write(root / "own.plum", "node(\"Own\")\n");
  TestUi test;
  my_widgets::install(test.world());
  plum::dev::watchTemplates(test.world(), {.directory = root.generic_string(), .files = {}});
  const flecs::entity own = plum::findTemplate(test.world(), "Own");
  const flecs::entity rating = plum::findTemplate(test.world(), "my-widgets/Rating");
  ASSERT_TRUE(own.is_valid() && rating.is_valid());
  EXPECT_FALSE(plum::dev::hasUnsavedChanges(rating));
  ASSERT_TRUE(plum::writeField<Rating>(rating, "max", "7"));
  plum::templateChanged(rating);
  EXPECT_FALSE(plum::dev::hasUnsavedChanges(rating));
  const plum::dev::TemplateSave saved = plum::dev::saveTemplate(rating, {.force = true});
  EXPECT_EQ(saved.status, plum::dev::SaveStatus::Failed);
  ASSERT_EQ(saved.reasons.size(), 1U);
  EXPECT_TRUE(saved.reasons[0].starts_with("its folder is not watched: "));
  EXPECT_EQ(std::distance(fs::directory_iterator(root), {}), 1);
}
#endif

TEST(TestUi, DrivesControlsAsAUserDoes) {
  TestUi test{{.assets = PLUM_TEST_ASSETS_DIR, .font = "fonts/Inter-Regular.ttf"}};
  const flecs::entity panel = plum::spawn(test.root(), plum::Transform2D{.position = {200, 100}, .rotation = 0.4F}, plum::LayoutContainer{.gap = 10});
  const flecs::entity box = plum::spawn(panel, plum::Checkbox{.label = "Sound"});
  const flecs::entity field = plum::spawn(panel, plum::TextField{}, plum::LayoutItem{plum::SizeRule::fixed(200), plum::SizeRule::fixed(30)});
  const flecs::entity slider = plum::spawn(panel, plum::Slider{.value = 0.0F}, plum::LayoutItem{plum::SizeRule::fixed(200), plum::SizeRule::fixed(6)});
  test.frame(2);
  EXPECT_TRUE(std::ranges::contains(test.renderer().texts, std::string{"Sound"}));
  EXPECT_GT(box.get<plum::LayoutRect>().size.x, 40.0F);  // the font is a real one

  test.click(box);
  EXPECT_TRUE(box.get<plum::Checkbox>().checked);
  EXPECT_EQ(test.accessNode(box)->checked, true);
  test.click(field);
  EXPECT_EQ(test.focused(), field);
  test.type("gr\u00fcn");
  test.press(plum::Key::Backspace);
  EXPECT_EQ(field.get<plum::TextField>().text, "gr\u00fc");
  test.click(slider);
  EXPECT_NEAR(slider.get<plum::Slider>().value, 0.5F, 0.01F);
  test.request(slider, plum::AccessAction::SetValue, 0.25);
  EXPECT_EQ(slider.get<plum::Slider>().value, 0.25F);
  EXPECT_EQ(test.accessNode(panel), std::nullopt);
}

}  // namespace
