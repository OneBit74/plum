// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/scene.hpp"
#include "ids.hpp"
#include "mocks.hpp"
#include "test_image_cache.hpp"
#include "test_paths.hpp"

namespace {

using plum::ImageHandle;
using ::testing::_;
using ::testing::NiceMock;

class ImageCacheTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ON_CALL(renderer, addImage(_)).WillByDefault([this](const plum::ImageData&) {
      ++added;
      return plum::testing_support::take(nextId);
    });
    ON_CALL(renderer, removeImage(_)).WillByDefault([this](plum::ImageId id) {
      removed.push_back(id);
      return true;
    });
    injector.emplace(plum::testing_support::getTestImageCacheComponent, rendererInterface,
                     &config);
    cache = injector->get<plum::IImageCache*>();
  }

  plum::ImageData tinyImage() {
    const std::array<std::uint8_t, 4> pixel{255, 255, 255, 255};
    return plum::makeImage(1, 1, pixel);
  }

  NiceMock<plum::testing_support::MockRenderer> renderer;
  plum::IRenderer* rendererInterface = &renderer;
  plum::AssetConfig config{plum::testing_support::testAssets()};
  std::optional<fruit::Injector<plum::IImageCache>> injector;
  plum::IImageCache* cache{};
  plum::ImageId nextId{100};
  int added{0};
  std::vector<plum::ImageId> removed;
};

TEST_F(ImageCacheTest, LoadsAFileOnceAndSharesIt) {
  const ImageHandle a = cache->load("images/pixels-4x2.png");
  const ImageHandle b = cache->load("images/../images/pixels-4x2.png");
  EXPECT_EQ(added, 1);
  EXPECT_EQ(a, b);
  EXPECT_EQ(a.id(), plum::ImageId{100});
  EXPECT_EQ(a.size(), glm::uvec2(4, 2));
  EXPECT_EQ(cache->loadedCount(), 1U);
}

TEST_F(ImageCacheTest, RemovesTheImageWhenTheLastHandleGoes) {
  std::optional<ImageHandle> first = cache->load("images/pixels-4x2.png");
  std::optional<ImageHandle> second = first;
  first.reset();
  EXPECT_TRUE(removed.empty());
  second.reset();
  EXPECT_EQ(removed, std::vector<plum::ImageId>{plum::ImageId{100}});
  EXPECT_EQ(cache->loadedCount(), 0U);

  // Loading again uploads again.
  const ImageHandle again = cache->load("images/pixels-4x2.png");
  EXPECT_EQ(added, 2);
  EXPECT_EQ(again.id(), plum::ImageId{101});
}

TEST_F(ImageCacheTest, AddedImagesAreNotShared) {
  std::optional<ImageHandle> a = cache->add(tinyImage());
  const ImageHandle b = cache->add(tinyImage());
  EXPECT_NE(a->id(), b.id());
  EXPECT_EQ(cache->loadedCount(), 0U);
  a.reset();
  EXPECT_EQ(removed, std::vector<plum::ImageId>{plum::ImageId{100}});
}

TEST_F(ImageCacheTest, MissingFilesGetOneSharedPlaceholder) {
  std::optional<ImageHandle> a = cache->load("images/missing.png");
  std::optional<ImageHandle> b = cache->load("images/also-missing.png");
  EXPECT_TRUE(a->isMissing());
  EXPECT_EQ(*a, *b);
  EXPECT_EQ(a->size(), glm::uvec2(16, 16));
  EXPECT_EQ(added, 1);
  EXPECT_EQ(cache->loadedCount(), 0U);  // failures are not cached under their path

  a.reset();
  b.reset();
  EXPECT_EQ(removed, std::vector<plum::ImageId>{plum::ImageId{100}});
  EXPECT_FALSE(cache->load("images/pixels-4x2.png").isMissing());
}

TEST_F(ImageCacheTest, AnEmptyFileGetsThePlaceholder) {
  const std::filesystem::path file = std::filesystem::temp_directory_path() / ("plum-empty-image-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".png");
  {
    const std::ofstream empty{file};
  }
  EXPECT_TRUE(cache->load(file).isMissing());
  std::filesystem::remove(file);
}

TEST_F(ImageCacheTest, ImagesTheRendererRejectsGetThePlaceholder) {
  bool reject = true;
  ON_CALL(renderer, addImage(_)).WillByDefault([&](const plum::ImageData& image) {
    if (reject && image.width != 16) {  // let the 16x16 placeholder through
      throw std::invalid_argument("too large for the GPU");
    }
    ++added;
    return plum::testing_support::take(nextId);
  });
  const ImageHandle loaded = cache->load("images/pixels-4x2.png");
  const ImageHandle generated = cache->add(tinyImage());
  EXPECT_TRUE(loaded.isMissing());
  EXPECT_EQ(loaded, generated);
  EXPECT_EQ(cache->loadedCount(), 0U);

  reject = false;  // not cached: the next attempt uploads the real file
  EXPECT_FALSE(cache->load("images/pixels-4x2.png").isMissing());
}

TEST_F(ImageCacheTest, PlaceholderIsAMagentaAndBlackCheckerboard) {
  plum::ImageData uploaded;
  ON_CALL(renderer, addImage(_)).WillByDefault([&](const plum::ImageData& image) {
    uploaded = image;
    return plum::ImageId{7};
  });
  (void)cache->load("images/missing.png");
  auto at = [&](std::uint32_t x, std::uint32_t y) {
    const std::size_t i = (std::size_t{y} * uploaded.width + x) * 4;
    return std::array<int, 4>{uploaded.pixels[i], uploaded.pixels[i + 1], uploaded.pixels[i + 2],
                              uploaded.pixels[i + 3]};
  };
  EXPECT_EQ(at(0, 0), (std::array<int, 4>{255, 0, 255, 255}));
  EXPECT_EQ(at(4, 0), (std::array<int, 4>{0, 0, 0, 255}));
  EXPECT_EQ(at(4, 4), (std::array<int, 4>{255, 0, 255, 255}));
}

// density.png (48 x 48) and density@2x.png (96 x 96) are one image.
class DoubleScaleTest : public ImageCacheTest {
 protected:
  void SetUp() override {
    folder = std::filesystem::path{::testing::TempDir()} /
             (std::string{"plum-double-scale-"} + ::testing::UnitTest::GetInstance()->current_test_info()->name());
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    ImageCacheTest::SetUp();
    ON_CALL(renderer, addImage(_)).WillByDefault([this](const plum::ImageData& image) {
      widths.push_back(image.width);
      return plum::testing_support::take(nextId);
    });
  }
  void TearDown() override {
    injector.reset();
    std::filesystem::remove_all(folder);
  }
  void scaleIs(float scale) { ON_CALL(renderer, contentScale()).WillByDefault(::testing::Return(scale)); }
  std::filesystem::path put(const char* asset, const char* name) const {
    std::filesystem::copy_file(plum::testing_support::testAssets() / "images" / asset, folder / name);
    return folder / name;
  }
  std::filesystem::path putBroken(const char* name) const {
    std::ofstream{folder / name} << "no image";
    return folder / name;
  }

  std::filesystem::path folder;
  std::vector<std::uint32_t> widths;  // of the uploaded images
};

TEST_F(DoubleScaleTest, TheFileWithTwiceThePixelsIsLoadedWhenAWindowNeedsIt) {
  scaleIs(1.0F);
  std::optional<ImageHandle> handle = cache->load("images/density.png");
  EXPECT_EQ(handle->size(), glm::uvec2(48, 48));
  EXPECT_EQ(handle->id(1.0F), plum::ImageId{100});
  EXPECT_EQ(widths, std::vector<std::uint32_t>{48});

  EXPECT_EQ(handle->id(2.0F), plum::ImageId{101});
  EXPECT_EQ(handle->id(1.25F), plum::ImageId{101});  // rather shrunk than enlarged
  EXPECT_EQ(handle->id(1.0F), plum::ImageId{100});
  EXPECT_EQ(widths, (std::vector<std::uint32_t>{48, 96}));
  EXPECT_EQ(handle->size(), glm::uvec2(48, 48));
  EXPECT_EQ(cache->loadedCount(), 1U);
  EXPECT_EQ(*handle, cache->load("images/density.png"));
  handle.reset();
  EXPECT_EQ(removed, (std::vector{plum::ImageId{100}, plum::ImageId{101}}));
}

TEST_F(DoubleScaleTest, OnAFineScreenTheOrdinaryFileStaysUnread) {
  scaleIs(2.0F);
  const ImageHandle handle = cache->load("images/density.png");
  EXPECT_EQ(handle.size(), glm::uvec2(48, 48));
  EXPECT_EQ(handle.id(2.0F), plum::ImageId{100});
  EXPECT_EQ(widths, std::vector<std::uint32_t>{96});
  EXPECT_EQ(handle.id(1.0F), plum::ImageId{101});  // the window moved to an ordinary screen
  EXPECT_EQ(widths, (std::vector<std::uint32_t>{96, 48}));
}

TEST_F(DoubleScaleTest, AFileWithTwiceThePixelsAloneIsHalfItsPixelsLarge) {
  scaleIs(1.0F);
  put("density@2x.png", "tile@2x.png");
  const ImageHandle handle = cache->load(folder / "tile.png");
  EXPECT_FALSE(handle.isMissing());
  EXPECT_EQ(handle.size(), glm::uvec2(48, 48));
  EXPECT_EQ(handle.id(1.0F), handle.id(2.0F));
  EXPECT_EQ(widths, std::vector<std::uint32_t>{96});
  // By its own name too.
  EXPECT_EQ(cache->load(folder / "tile@2x.png").size(), glm::uvec2(48, 48));
}

TEST_F(DoubleScaleTest, WhereOneOfTheTwoCannotBeReadTheOtherIsShown) {
  scaleIs(1.0F);
  putBroken("a@2x.png");
  const ImageHandle a = cache->load(put("density.png", "a.png"));
  EXPECT_EQ(a.id(2.0F), a.id(1.0F));
  EXPECT_EQ(a.size(), glm::uvec2(48, 48));
  put("density@2x.png", "b@2x.png");
  const ImageHandle b = cache->load(putBroken("b.png"));
  EXPECT_FALSE(b.isMissing());
  EXPECT_EQ(b.size(), glm::uvec2(48, 48));
  EXPECT_EQ(widths, (std::vector<std::uint32_t>{48, 96}));
  putBroken("c@2x.png");
  EXPECT_TRUE(cache->load(putBroken("c.png")).isMissing());
}

TEST_F(DoubleScaleTest, EveryVisualDrawsTheOneForItsWindow) {
  scaleIs(1.0F);
  flecs::world world;
  plum::registerSceneComponents(world);
  plum::registerImageAssets(world, *cache);
  plum::Path path;
  path.moveTo({0, 0}).lineTo({0, 30});
  const flecs::entity root = world.entity().set<plum::Transform2D>({});
  const flecs::entity image = world.entity().child_of(root).set<plum::ImageVisual>({.path = "images/density.png"});
  world.entity()
      .child_of(root)
      .set<plum::PathVisual>({.path = path})
      .set<plum::PathImageVisual>({.imagePath = "images/density.png"})
      .set<plum::ChainVisual>({.imagePath = "images/density.png", .alternatePath = "images/density.png", .size = {10, 10}, .along = {.spacing = 10}});
  EXPECT_EQ(image.get<plum::ImageVisual>().size, glm::vec2(48.0F, 48.0F));
  std::set<plum::ImageId> drawn;
  ON_CALL(renderer, drawImage(_)).WillByDefault([&](const plum::Image& draw) { drawn.insert(draw.image); });
  ON_CALL(renderer, drawPathImage(_)).WillByDefault([&](const plum::PathImage& draw) { drawn.insert(draw.image); });
  plum::updateWorldTransforms(root);
  plum::renderScene(root, renderer);
  EXPECT_EQ(drawn, std::set<plum::ImageId>{plum::ImageId{100}});
  drawn.clear();
  scaleIs(2.0F);  // the same world in a window on another screen
  plum::renderScene(root, renderer);
  EXPECT_EQ(drawn, std::set<plum::ImageId>{plum::ImageId{101}});
}

TEST_F(DoubleScaleTest, SlicesAreInTheLogicalPixelsOfThePair) {
  scaleIs(2.0F);
  flecs::world world;
  plum::registerSceneComponents(world);
  plum::registerImageAssets(world, *cache);
  const flecs::entity root = world.entity().set<plum::Transform2D>({}).set<plum::ImageVisual>(
      {.path = "images/density.png", .size = {200, 100}, .slices = {1, 2, 3, 4}, .repeatX = plum::ImageRepeat::Round, .repeatY = plum::ImageRepeat::Repeat});
  plum::Image drawn;
  EXPECT_CALL(renderer, drawImage(_)).WillOnce([&](const plum::Image& draw) { drawn = draw; });
  plum::updateWorldTransforms(root);
  plum::renderScene(root, renderer);
  EXPECT_EQ(widths, std::vector<std::uint32_t>{96});
  EXPECT_EQ(drawn.slices, glm::vec4(1, 2, 3, 4));
  EXPECT_EQ(drawn.sourceSize, glm::vec2(48, 48));
  EXPECT_EQ(drawn.repeatX, plum::ImageRepeat::Round);
  EXPECT_EQ(drawn.repeatY, plum::ImageRepeat::Repeat);
}

TEST_F(ImageCacheTest, HandlesOutlivingTheCacheDoNotTouchTheRenderer) {
  std::optional<ImageHandle> handle = cache->load("images/pixels-4x2.png");
  injector.reset();  // destroys the cache
  handle.reset();
  EXPECT_TRUE(removed.empty());
}

TEST_F(ImageCacheTest, DestroyingEntitiesReleasesTheirImages) {
  flecs::world world;
  plum::registerSceneComponents(world);
  const ImageHandle icon = cache->load("images/pixels-4x2.png");
  const flecs::entity a = world.entity().set<plum::ImageVisual>({.image = icon});
  const flecs::entity b = world.entity().set<plum::ImageVisual>({.image = icon});
  EXPECT_EQ(icon.useCount(), 3);

  a.destruct();
  EXPECT_EQ(icon.useCount(), 2);
  b.remove<plum::ImageVisual>();
  EXPECT_EQ(icon.useCount(), 1);
  EXPECT_TRUE(removed.empty());  // `icon` still holds it
}

TEST_F(ImageCacheTest, LastEntityGoingAwayRemovesTheImage) {
  flecs::world world;
  plum::registerSceneComponents(world);
  const flecs::entity e =
      world.entity().set<plum::ImageVisual>({.image = cache->add(tinyImage())});
  EXPECT_TRUE(removed.empty());
  e.destruct();
  EXPECT_EQ(removed, std::vector<plum::ImageId>{plum::ImageId{100}});
}

}  // namespace

namespace {

class ImageVisualPathTest : public ImageCacheTest {
 protected:
  void SetUp() override {
    ImageCacheTest::SetUp();
    plum::registerSceneComponents(world);
    plum::registerImageAssets(world, *cache);
  }
  flecs::world world;
};

TEST_F(ImageVisualPathTest, LoadsThePathAndDefaultsTheSize) {
  const flecs::entity e = world.entity().set<plum::ImageVisual>({.path = "images/pixels-4x2.png"});
  const plum::ImageVisual& visual = e.get<plum::ImageVisual>();
  EXPECT_EQ(visual.image.id(), plum::ImageId{100});
  EXPECT_EQ(visual.size, glm::vec2(4.0F, 2.0F));
}

TEST_F(ImageVisualPathTest, KeepsAnExplicitSize) {
  const flecs::entity e = world.entity().set<plum::ImageVisual>(
      {.path = "images/pixels-4x2.png", .size = {40.0F, 40.0F}});
  EXPECT_EQ(e.get<plum::ImageVisual>().size, glm::vec2(40.0F, 40.0F));
}

TEST_F(ImageVisualPathTest, EntitiesWithTheSamePathShareOneImage) {
  const flecs::entity a = world.entity().set<plum::ImageVisual>({.path = "images/pixels-4x2.png"});
  const flecs::entity b = world.entity().set<plum::ImageVisual>({.path = "images/pixels-4x2.png"});
  EXPECT_EQ(added, 1);
  EXPECT_EQ(a.get<plum::ImageVisual>().image, b.get<plum::ImageVisual>().image);
  a.destruct();
  EXPECT_TRUE(removed.empty());
  b.destruct();
  EXPECT_EQ(removed, std::vector<plum::ImageId>{plum::ImageId{100}});
}

TEST_F(ImageVisualPathTest, ChangingThePathReleasesTheOldImage) {
  const flecs::entity e = world.entity().set<plum::ImageVisual>({.path = "images/pixels-4x2.png"});
  e.set<plum::ImageVisual>({.path = "images/icon-128.png"});
  EXPECT_EQ(removed, std::vector<plum::ImageId>{plum::ImageId{100}});
  EXPECT_EQ(e.get<plum::ImageVisual>().image.id(), plum::ImageId{101});
  EXPECT_EQ(e.get<plum::ImageVisual>().size, glm::vec2(128.0F, 128.0F));
}

TEST_F(ImageVisualPathTest, MissingFilesShowThePlaceholder) {
  const flecs::entity e = world.entity().set<plum::ImageVisual>({.path = "images/missing.png"});
  EXPECT_TRUE(e.get<plum::ImageVisual>().image.isMissing());
  EXPECT_EQ(e.get<plum::ImageVisual>().size, glm::vec2(16.0F, 16.0F));
}

TEST_F(ImageVisualPathTest, HandlesStillWorkWithoutAPath) {
  const ImageHandle generated = cache->add(tinyImage());
  const flecs::entity e = world.entity().set<plum::ImageVisual>({.image = generated});
  EXPECT_EQ(e.get<plum::ImageVisual>().image, generated);
  EXPECT_EQ(e.get<plum::ImageVisual>().size, glm::vec2(1.0F, 1.0F));
}

}  // namespace
