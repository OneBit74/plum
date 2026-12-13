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

TEST_F(ImageCacheTest, MissingFilesThrowAndLeaveNothingBehind) {
  EXPECT_THROW((void)cache->load("images/missing.png"), std::runtime_error);
  EXPECT_EQ(added, 0);
  EXPECT_EQ(cache->loadedCount(), 0U);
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
