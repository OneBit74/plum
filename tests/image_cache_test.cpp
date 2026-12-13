#include <gtest/gtest.h>

#include <array>
#include <optional>
#include <stdexcept>
#include <vector>

#include "engine/ecs/components.hpp"
#include "engine/ecs/scene.hpp"
#include "mocks.hpp"
#include "test_image_cache.hpp"

namespace {

using engine::ImageHandle;
using ::testing::_;
using ::testing::NiceMock;

class ImageCacheTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ON_CALL(renderer, addImage(_)).WillByDefault([this](const engine::ImageData&) {
      ++added;
      return nextId++;
    });
    ON_CALL(renderer, removeImage(_)).WillByDefault([this](engine::ImageId id) {
      removed.push_back(id);
      return true;
    });
    injector.emplace(engine::testing_support::getTestImageCacheComponent, rendererInterface,
                     &config);
    cache = injector->get<engine::IImageCache*>();
  }

  engine::ImageData tinyImage() {
    const std::array<std::uint8_t, 4> pixel{255, 255, 255, 255};
    return engine::makeImage(1, 1, pixel);
  }

  NiceMock<engine::testing_support::MockRenderer> renderer;
  engine::IRenderer* rendererInterface = &renderer;
  engine::AssetConfig config{ENGINE_TEST_ASSETS_DIR};
  std::optional<fruit::Injector<engine::IImageCache>> injector;
  engine::IImageCache* cache{};
  engine::ImageId nextId{100};
  int added{0};
  std::vector<engine::ImageId> removed;
};

TEST_F(ImageCacheTest, LoadsAFileOnceAndSharesIt) {
  const ImageHandle a = cache->load("images/pixels-4x2.png");
  const ImageHandle b = cache->load("images/../images/pixels-4x2.png");
  EXPECT_EQ(added, 1);
  EXPECT_EQ(a, b);
  EXPECT_EQ(a.id(), 100U);
  EXPECT_EQ(a.size(), glm::uvec2(4, 2));
  EXPECT_EQ(cache->loadedCount(), 1U);
}

TEST_F(ImageCacheTest, RemovesTheImageWhenTheLastHandleGoes) {
  std::optional<ImageHandle> first = cache->load("images/pixels-4x2.png");
  std::optional<ImageHandle> second = first;
  first.reset();
  EXPECT_TRUE(removed.empty());
  second.reset();
  EXPECT_EQ(removed, std::vector<engine::ImageId>{100});
  EXPECT_EQ(cache->loadedCount(), 0U);

  // Loading again uploads again.
  const ImageHandle again = cache->load("images/pixels-4x2.png");
  EXPECT_EQ(added, 2);
  EXPECT_EQ(again.id(), 101U);
}

TEST_F(ImageCacheTest, AddedImagesAreNotShared) {
  std::optional<ImageHandle> a = cache->add(tinyImage());
  const ImageHandle b = cache->add(tinyImage());
  EXPECT_NE(a->id(), b.id());
  EXPECT_EQ(cache->loadedCount(), 0U);
  a.reset();
  EXPECT_EQ(removed, std::vector<engine::ImageId>{100});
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
  EXPECT_EQ(removed, std::vector<engine::ImageId>{100});
  EXPECT_FALSE(cache->load("images/pixels-4x2.png").isMissing());
}

TEST_F(ImageCacheTest, ImagesTheRendererRejectsGetThePlaceholder) {
  bool reject = true;
  ON_CALL(renderer, addImage(_)).WillByDefault([&](const engine::ImageData& image) {
    if (reject && image.width != 16) {  // let the 16x16 placeholder through
      throw std::invalid_argument("too large for the GPU");
    }
    ++added;
    return nextId++;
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
  engine::ImageData uploaded;
  ON_CALL(renderer, addImage(_)).WillByDefault([&](const engine::ImageData& image) {
    uploaded = image;
    return 7U;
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

TEST_F(ImageCacheTest, HandlesOutlivingTheCacheDoNotTouchTheRenderer) {
  std::optional<ImageHandle> handle = cache->load("images/pixels-4x2.png");
  injector.reset();  // destroys the cache
  handle.reset();
  EXPECT_TRUE(removed.empty());
}

TEST_F(ImageCacheTest, DestroyingEntitiesReleasesTheirImages) {
  flecs::world world;
  engine::registerSceneComponents(world);
  const ImageHandle icon = cache->load("images/pixels-4x2.png");
  const flecs::entity a = world.entity().set<engine::ImageVisual>({.image = icon});
  const flecs::entity b = world.entity().set<engine::ImageVisual>({.image = icon});
  EXPECT_EQ(icon.useCount(), 3);

  a.destruct();
  EXPECT_EQ(icon.useCount(), 2);
  b.remove<engine::ImageVisual>();
  EXPECT_EQ(icon.useCount(), 1);
  EXPECT_TRUE(removed.empty());  // `icon` still holds it
}

TEST_F(ImageCacheTest, LastEntityGoingAwayRemovesTheImage) {
  flecs::world world;
  engine::registerSceneComponents(world);
  const flecs::entity e =
      world.entity().set<engine::ImageVisual>({.image = cache->add(tinyImage())});
  EXPECT_TRUE(removed.empty());
  e.destruct();
  EXPECT_EQ(removed, std::vector<engine::ImageId>{100});
}

}  // namespace

namespace {

class ImageVisualPathTest : public ImageCacheTest {
 protected:
  void SetUp() override {
    ImageCacheTest::SetUp();
    engine::registerSceneComponents(world);
    engine::registerImageAssets(world, *cache);
  }
  flecs::world world;
};

TEST_F(ImageVisualPathTest, LoadsThePathAndDefaultsTheSize) {
  const flecs::entity e = world.entity().set<engine::ImageVisual>({.path = "images/pixels-4x2.png"});
  const engine::ImageVisual& visual = e.get<engine::ImageVisual>();
  EXPECT_EQ(visual.image.id(), 100U);
  EXPECT_EQ(visual.size, glm::vec2(4.0F, 2.0F));
}

TEST_F(ImageVisualPathTest, KeepsAnExplicitSize) {
  const flecs::entity e = world.entity().set<engine::ImageVisual>(
      {.path = "images/pixels-4x2.png", .size = {40.0F, 40.0F}});
  EXPECT_EQ(e.get<engine::ImageVisual>().size, glm::vec2(40.0F, 40.0F));
}

TEST_F(ImageVisualPathTest, EntitiesWithTheSamePathShareOneImage) {
  const flecs::entity a = world.entity().set<engine::ImageVisual>({.path = "images/pixels-4x2.png"});
  const flecs::entity b = world.entity().set<engine::ImageVisual>({.path = "images/pixels-4x2.png"});
  EXPECT_EQ(added, 1);
  EXPECT_EQ(a.get<engine::ImageVisual>().image, b.get<engine::ImageVisual>().image);
  a.destruct();
  EXPECT_TRUE(removed.empty());
  b.destruct();
  EXPECT_EQ(removed, std::vector<engine::ImageId>{100});
}

TEST_F(ImageVisualPathTest, ChangingThePathReleasesTheOldImage) {
  const flecs::entity e = world.entity().set<engine::ImageVisual>({.path = "images/pixels-4x2.png"});
  e.set<engine::ImageVisual>({.path = "images/icon-128.png"});
  EXPECT_EQ(removed, std::vector<engine::ImageId>{100});
  EXPECT_EQ(e.get<engine::ImageVisual>().image.id(), 101U);
  EXPECT_EQ(e.get<engine::ImageVisual>().size, glm::vec2(128.0F, 128.0F));
}

TEST_F(ImageVisualPathTest, MissingFilesShowThePlaceholder) {
  const flecs::entity e = world.entity().set<engine::ImageVisual>({.path = "images/missing.png"});
  EXPECT_TRUE(e.get<engine::ImageVisual>().image.isMissing());
  EXPECT_EQ(e.get<engine::ImageVisual>().size, glm::vec2(16.0F, 16.0F));
}

TEST_F(ImageVisualPathTest, HandlesStillWorkWithoutAPath) {
  const ImageHandle generated = cache->add(tinyImage());
  const flecs::entity e = world.entity().set<engine::ImageVisual>({.image = generated});
  EXPECT_EQ(e.get<engine::ImageVisual>().image, generated);
  EXPECT_EQ(e.get<engine::ImageVisual>().size, glm::vec2(1.0F, 1.0F));
}

}  // namespace
