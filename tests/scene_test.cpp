#include <gtest/gtest.h>

#include <numbers>
#include <string>
#include <vector>

#include "engine/ecs/components.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/render/affine2d.hpp"
#include "mocks.hpp"
#include "test_image_cache.hpp"

namespace {

using engine::BoxVisual;
using engine::TextVisual;
using engine::Transform2D;
using ::testing::_;
using ::testing::NiceMock;

// Records what the scene submits, in order. Box size.x identifies boxes in the tests.
struct Recorder {
  struct Draw {
    std::string what;  // "box <width>" or the text
    glm::mat3 transform;
    std::uint8_t layer;
    float z;
  };
  std::vector<Draw> draws;

  void attach(NiceMock<engine::testing_support::MockRenderer>& renderer) {
    ON_CALL(renderer, drawBox(_)).WillByDefault([this](const engine::Box& box) {
      draws.push_back({"box " + std::to_string(static_cast<int>(box.size.x)), box.transform,
                       box.layer, box.z});
    });
    ON_CALL(renderer, drawText(_)).WillByDefault([this](const engine::Text& text) {
      draws.push_back({std::string(text.utf8), text.transform, text.layer, text.z});
    });
  }

  [[nodiscard]] std::vector<std::string> order() const {
    std::vector<std::string> out;
    for (const Draw& d : draws) {
      out.push_back(d.what);
    }
    return out;
  }
};

class SceneTest : public ::testing::Test {
 protected:
  void SetUp() override {
    engine::registerSceneComponents(world);
    recorder.attach(renderer);
    root = world.entity().set<Transform2D>({});
  }

  flecs::entity child(flecs::entity parent, Transform2D transform = {}) {
    return world.entity().child_of(parent).set<Transform2D>(transform);
  }

  flecs::world world;
  NiceMock<engine::testing_support::MockRenderer> renderer;
  Recorder recorder;
  flecs::entity root;
};

void expectPoint(const glm::mat3& m, glm::vec2 local, glm::vec2 expected) {
  const glm::vec2 p = engine::transformPoint(m, local);
  EXPECT_NEAR(p.x, expected.x, 1e-4F);
  EXPECT_NEAR(p.y, expected.y, 1e-4F);
}

TEST_F(SceneTest, ComposesParentAndChildTransforms) {
  const flecs::entity parent =
      child(root, {.position = {100.0F, 50.0F}, .rotation = std::numbers::pi_v<float> / 2.0F,
                   .scale = {2.0F, 2.0F}});
  const flecs::entity leaf = child(parent, {.position = {10.0F, 0.0F}});
  engine::updateWorldTransforms(root);

  // The child's origin: 10 px right in the parent, scaled to 20, turned to point down.
  expectPoint(leaf.get<engine::WorldTransform2D>().matrix, {0.0F, 0.0F}, {100.0F, 70.0F});
  // One child pixel to the right is two screen pixels down.
  expectPoint(leaf.get<engine::WorldTransform2D>().matrix, {1.0F, 0.0F}, {100.0F, 72.0F});
}

TEST_F(SceneTest, EntitiesWithoutTransformPassTheParentTransformThrough) {
  const flecs::entity parent = child(root, {.position = {30.0F, 40.0F}});
  const flecs::entity group = world.entity().child_of(parent);  // no Transform2D
  const flecs::entity leaf = child(group, {.position = {1.0F, 2.0F}});
  engine::updateWorldTransforms(root);

  expectPoint(leaf.get<engine::WorldTransform2D>().matrix, {0.0F, 0.0F}, {31.0F, 42.0F});
}

TEST_F(SceneTest, SubmitsDepthFirstWithSiblingsInCreationOrder) {
  // Different component sets put siblings in different flecs tables; without
  // OrderedChildren they would come back grouped by table, not in creation order.
  const flecs::entity a = child(root).set<BoxVisual>({.size = {1.0F, 1.0F}});
  child(root).set<TextVisual>({.text = "b"});
  child(root).set<BoxVisual>({.size = {3.0F, 1.0F}});
  child(a).set<TextVisual>({.text = "a-child"});

  engine::renderScene(root, renderer);
  EXPECT_EQ(recorder.order(), (std::vector<std::string>{"box 1", "a-child", "b", "box 3"}));
}

TEST_F(SceneTest, PassesWorldTransformAndDrawOrderToTheRenderer) {
  const flecs::entity label = child(root, {.position = {5.0F, 6.0F}})
                                  .set<TextVisual>({.text = "label"})
                                  .set<engine::DrawOrder>({.layer = 2, .z = 1.5F});
  (void)label;
  engine::renderScene(root, renderer);

  ASSERT_EQ(recorder.draws.size(), 1U);
  EXPECT_EQ(recorder.draws[0].layer, 2);
  EXPECT_FLOAT_EQ(recorder.draws[0].z, 1.5F);
  expectPoint(recorder.draws[0].transform, {0.0F, 0.0F}, {5.0F, 6.0F});
}

TEST_F(SceneTest, AtlasPagesDrawAtTheWorldPositionOfTheirEntity) {
  const flecs::entity group = child(root, {.position = {100.0F, 50.0F}});
  child(group, {.position = {40.0F, 10.0F}})
      .set<engine::AtlasPageVisual>({.page = 2, .size = 256.0F})
      .set<engine::DrawOrder>({.layer = 4});
  EXPECT_CALL(renderer, debugDrawAtlasPage(2U, glm::vec2(140.0F, 60.0F), 256.0F, 4));
  engine::renderScene(root, renderer);
}

TEST_F(SceneTest, BoxPivotOffsetsTheBoxFromTheOrigin) {
  child(root, {.position = {100.0F, 100.0F}})
      .set<BoxVisual>({.size = {40.0F, 20.0F}, .pivot = {0.0F, 0.0F}});
  engine::Box drawn;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const engine::Box& box) { drawn = box; });
  engine::renderScene(root, renderer);

  // Top-left pivot: the box's center sits half its size right of and below the origin.
  EXPECT_EQ(drawn.center, glm::vec2(20.0F, 10.0F));
  expectPoint(drawn.transform, drawn.center - (drawn.size * 0.5F), {100.0F, 100.0F});
}

TEST_F(SceneTest, SubmitsImagesWithPivotAndTint) {
  ON_CALL(renderer, addImage(_)).WillByDefault([](const engine::ImageData&) { return 4U; });
  engine::IRenderer* rendererInterface = &renderer;
  engine::AssetConfig config{ENGINE_TEST_ASSETS_DIR};
  fruit::Injector<engine::IImageCache> injector(
      engine::testing_support::getTestImageCacheComponent, rendererInterface, &config);
  const engine::ImageHandle handle = injector.get<engine::IImageCache*>()->load("images/pixels-4x2.png");
  child(root, {.position = {50.0F, 60.0F}})
      .set<engine::ImageVisual>({.image = handle, .size = {32.0F, 16.0F},
                                 .tint = {1.0F, 0.0F, 0.0F, 1.0F}, .pivot = {1.0F, 1.0F}});
  engine::Image drawn;
  EXPECT_CALL(renderer, drawImage(_)).WillOnce([&](const engine::Image& image) { drawn = image; });
  engine::renderScene(root, renderer);

  EXPECT_EQ(drawn.image, 4U);
  EXPECT_EQ(drawn.center, glm::vec2(-16.0F, -8.0F));  // bottom-right corner on the origin
  EXPECT_EQ(drawn.tint, glm::vec4(1.0F, 0.0F, 0.0F, 1.0F));
  expectPoint(drawn.transform, {0.0F, 0.0F}, {50.0F, 60.0F});
}

TEST_F(SceneTest, PathVisualsDrawTheirPathInTheEntitysCoordinates) {
  engine::Path path;
  path.moveTo({0, 0}).lineTo({40, 0});
  const flecs::entity entity = child(root, {.position = {10.0F, 20.0F}})
      .set<engine::PathVisual>({.path = path, .fill = glm::vec4{1, 0, 0, 1}, .stroke = engine::Stroke{.width = 3}})
      .set<engine::DrawOrder>({.layer = 2, .z = 5});
  engine::PathDraw drawn;
  engine::Path seen;
  EXPECT_CALL(renderer, drawPath(_)).WillOnce([&](const engine::PathDraw& draw) {
    drawn = draw;
    seen = *draw.path;  // read during the call only
  });
  engine::renderScene(root, renderer);
  EXPECT_EQ(seen, path);
  EXPECT_EQ(drawn.fill, glm::vec4(1, 0, 0, 1));
  ASSERT_TRUE(drawn.stroke);
  EXPECT_EQ(drawn.stroke->width, 3.0F);
  EXPECT_EQ(drawn.layer, 2);
  EXPECT_EQ(drawn.z, 5.0F);
  expectPoint(drawn.transform, {0.0F, 0.0F}, {10.0F, 20.0F});

  // A path with neither fill nor stroke draws nothing itself.
  entity.set<engine::PathVisual>({.path = path});
  EXPECT_CALL(renderer, drawPath(_)).Times(0);
  engine::renderScene(root, renderer);
}

TEST_F(SceneTest, ChainsAndBentImagesFollowTheEntitysPath) {
  int nextImage = 1;
  ON_CALL(renderer, addImage(_)).WillByDefault([&](const engine::ImageData&) { return static_cast<engine::ImageId>(nextImage++); });
  engine::IRenderer* rendererInterface = &renderer;
  engine::AssetConfig config{ENGINE_TEST_ASSETS_DIR};
  fruit::Injector<engine::IImageCache> injector(
      engine::testing_support::getTestImageCacheComponent, rendererInterface, &config);
  engine::registerImageAssets(world, *injector.get<engine::IImageCache*>());
  const engine::ImageHandle face = injector.get<engine::IImageCache*>()->load("images/pixels-4x2.png");
  engine::Path path;
  path.moveTo({0, 0}).lineTo({0, 30});  // downwards: turned a quarter clockwise
  child(root, {.position = {100.0F, 0.0F}})
      .set<engine::PathVisual>({.path = path})
      .set<engine::PathImageVisual>({.image = face, .width = 6})
      .set<engine::ChainVisual>({.image = face, .alternatePath = "images/pixels-4x2.png", .size = {10, 4},
                                 .along = {.spacing = 10, .chord = true}});
  std::vector<engine::Image> links;
  engine::PathImage bent;
  EXPECT_CALL(renderer, drawImage(_)).WillRepeatedly([&](const engine::Image& image) { links.push_back(image); });
  EXPECT_CALL(renderer, drawPathImage(_)).WillOnce([&](const engine::PathImage& image) { bent = image; });
  engine::renderScene(root, renderer);

  EXPECT_EQ(bent.image, face.id());
  EXPECT_EQ(bent.width, 6.0F);
  ASSERT_EQ(links.size(), 3U);  // links at 0-10, 10-20, 20-30
  EXPECT_EQ(links[0].image, face.id());
  EXPECT_EQ(links[1].image, links[0].image);  // the alternate is the same file: the same image
  EXPECT_EQ(links[1].center, glm::vec2(0.0F, 15.0F));
  EXPECT_NEAR(links[1].rotation, std::numbers::pi_v<float> / 2.0F, 1e-5F);
  expectPoint(links[1].transform, {0.0F, 0.0F}, {100.0F, 0.0F});
}

TEST_F(SceneTest, HiddenSkipsTheWholeSubtree) {
  const flecs::entity panel = child(root).set<BoxVisual>({.size = {7.0F, 1.0F}}).add<engine::Hidden>();
  child(panel).set<BoxVisual>({.size = {8.0F, 1.0F}});
  child(root).set<BoxVisual>({.size = {9.0F, 1.0F}});

  engine::renderScene(root, renderer);
  EXPECT_EQ(recorder.order(), (std::vector<std::string>{"box 9"}));
}

TEST_F(SceneTest, MovingAParentMovesItsChildrenOnTheNextUpdate) {
  const flecs::entity parent = child(root, {.position = {0.0F, 0.0F}});
  const flecs::entity leaf = child(parent, {.position = {1.0F, 1.0F}});
  engine::updateWorldTransforms(root);
  parent.set<Transform2D>({.position = {100.0F, 0.0F}});
  engine::updateWorldTransforms(root);

  expectPoint(leaf.get<engine::WorldTransform2D>().matrix, {0.0F, 0.0F}, {101.0F, 1.0F});
}

}  // namespace
