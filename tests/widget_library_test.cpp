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
#include "plum/assets/font_cache.hpp"
#include "plum/assets/image_cache.hpp"
#include "plum/assets/library_assets.hpp"
#include "plum/core/state.hpp"
#include "plum/dev/asset_files.hpp"
#include "plum/dev/template_files.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/testing/ui_test.hpp"

namespace {

namespace fs = std::filesystem;
using my_widgets::Rating;
using plum::ImageVisual;
using plum::testing::UiTest;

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
  UiTest test;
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

  // Of this process: ctest runs each test in one of its own, several at a time. The same for all
  // tests in one: the library is linked once.
  static inline const fs::path directory = fs::weakly_canonical(fs::temp_directory_path()) /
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

// A path leads to what is live for it without another look at the disk, until something is
// reloaded or nothing uses it any more. `other`: a file for the program's own of that path.
template <typename Cache>
void checkPathsAreRemembered(Cache& cache, const std::string& name, const fs::path& own, const fs::path& other) {
  const std::string path = "test-library/" + name;
  const std::string spelled = "test-library/deep/../" + name;
  const std::size_t before = cache.loadedCount();
  auto librarys = cache.load(path);
  EXPECT_EQ(cache.load(spelled), librarys);

  fs::create_directories(own.parent_path());
  fs::copy_file(other, own);
  EXPECT_EQ(cache.load(path), librarys);
  EXPECT_EQ(cache.load(spelled), librarys);
  EXPECT_FALSE(cache.reload(own));  // what a watcher does; nothing uses the new file yet
  auto programs = cache.load(path);
  EXPECT_NE(programs, librarys);
  EXPECT_EQ(cache.load(spelled), programs);

  librarys = {};  // the path leads to the other one by now, and still does
  EXPECT_EQ(cache.loadedCount(), before + 1);
  EXPECT_EQ(cache.load(path), programs);

  fs::remove(own);
  EXPECT_EQ(cache.load(path), programs);
  programs = {};
  EXPECT_EQ(cache.loadedCount(), before);
  librarys = cache.load(path);  // looked up again, without a reload
  fs::copy_file(other, own);
  EXPECT_FALSE(cache.reload(own));
  EXPECT_NE(cache.load(path), librarys);
}

TEST_F(LibraryAssetsTest, ImagePathsAreLookedUpOnceWhileTheImageIsUsed) {
  const fs::path images = fs::path{PLUM_TEST_ASSETS_DIR} / "images";
  fs::copy_file(images / "pixels-4x2.png", library / "star.png", fs::copy_options::overwrite_existing);
  UiTest test{{.assets = root}};
  plum::IImageCache* cache = plum::imageCache(test.world());
  ASSERT_NE(cache, nullptr);
  checkPathsAreRemembered(*cache, "star.png", root / "test-library/star.png", images / "icon-128.png");
}

TEST_F(LibraryAssetsTest, FontPathsAreLookedUpOnceWhileTheFontIsUsed) {
  const fs::path fonts = fs::path{PLUM_TEST_ASSETS_DIR} / "fonts";
  fs::copy_file(fonts / "Inter-Regular.ttf", library / "text.ttf");
  UiTest test{{.assets = root}};
  plum::IFontCache* cache = plum::fontCache(test.world());
  ASSERT_NE(cache, nullptr);
  checkPathsAreRemembered(*cache, "text.ttf", root / "test-library/text.ttf", fonts / "NotoSansHebrew-Regular.ttf");
}

#if PLUM_DEV_TOOLS
TEST_F(LibraryAssetsTest, AreWatchedLikeTheProgramsOwn) {
  fs::copy_file(fs::path{PLUM_TEST_ASSETS_DIR} / "images/pixels-4x2.png", library / "star.png", fs::copy_options::overwrite_existing);
  UiTest test{{.assets = root}};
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
  UiTest test;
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

}  // namespace
