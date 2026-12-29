// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <algorithm>
#include <numbers>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/render/affine2d.hpp"
#include "mocks.hpp"
#include "test_image_cache.hpp"
#include "test_paths.hpp"

namespace {

using plum::BoxVisual;
using plum::TextVisual;
using plum::Transform2D;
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

  void attach(NiceMock<plum::testing_support::MockRenderer>& renderer) {
    ON_CALL(renderer, drawBox(_)).WillByDefault([this](const plum::Box& box) {
      draws.push_back({"box " + std::to_string(static_cast<int>(box.size.x)), box.transform,
                       box.layer, box.z});
    });
    ON_CALL(renderer, drawText(_)).WillByDefault([this](const plum::Text& text) {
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
    plum::registerSceneComponents(world);
    recorder.attach(renderer);
    root = world.entity().set<Transform2D>({});
  }

  flecs::entity child(flecs::entity parent, Transform2D transform = {}) {
    return world.entity().child_of(parent).set<Transform2D>(transform);
  }

  flecs::world world;
  NiceMock<plum::testing_support::MockRenderer> renderer;
  Recorder recorder;
  flecs::entity root;
};

void expectPoint(const glm::mat3& m, glm::vec2 local, glm::vec2 expected) {
  const glm::vec2 p = plum::transformPoint(m, local);
  EXPECT_NEAR(p.x, expected.x, 1e-4F);
  EXPECT_NEAR(p.y, expected.y, 1e-4F);
}

TEST_F(SceneTest, ComposesParentAndChildTransforms) {
  const flecs::entity parent =
      child(root, {.position = {100.0F, 50.0F}, .rotation = std::numbers::pi_v<float> / 2.0F,
                   .scale = {2.0F, 2.0F}});
  const flecs::entity leaf = child(parent, {.position = {10.0F, 0.0F}});
  plum::updateWorldTransforms(root);

  // The child's origin: 10 px right in the parent, scaled to 20, turned to point down.
  expectPoint(leaf.get<plum::WorldTransform2D>().matrix, {0.0F, 0.0F}, {100.0F, 70.0F});
  // One child pixel to the right is two screen pixels down.
  expectPoint(leaf.get<plum::WorldTransform2D>().matrix, {1.0F, 0.0F}, {100.0F, 72.0F});
}

TEST_F(SceneTest, EntitiesWithoutTransformPassTheParentTransformThrough) {
  const flecs::entity parent = child(root, {.position = {30.0F, 40.0F}});
  const flecs::entity group = world.entity().child_of(parent);  // no Transform2D
  const flecs::entity leaf = child(group, {.position = {1.0F, 2.0F}});
  plum::updateWorldTransforms(root);

  expectPoint(leaf.get<plum::WorldTransform2D>().matrix, {0.0F, 0.0F}, {31.0F, 42.0F});
}

TEST_F(SceneTest, SubmitsDepthFirstWithSiblingsInCreationOrder) {
  // Different component sets put siblings in different flecs tables; without
  // OrderedChildren they would come back grouped by table, not in creation order.
  const flecs::entity a = child(root).set<BoxVisual>({.size = {1.0F, 1.0F}});
  child(root).set<TextVisual>({.text = "b"});
  child(root).set<BoxVisual>({.size = {3.0F, 1.0F}});
  child(a).set<TextVisual>({.text = "a-child"});

  plum::renderScene(root, renderer);
  EXPECT_EQ(recorder.order(), (std::vector<std::string>{"box 1", "a-child", "b", "box 3"}));
}

TEST_F(SceneTest, PassesWorldTransformAndDrawOrderToTheRenderer) {
  const flecs::entity label = child(root, {.position = {5.0F, 6.0F}})
                                  .set<TextVisual>({.text = "label"})
                                  .set<plum::DrawOrder>({.layer = 2, .z = 1.5F});
  (void)label;
  plum::renderScene(root, renderer);

  ASSERT_EQ(recorder.draws.size(), 1U);
  EXPECT_EQ(recorder.draws[0].layer, 2);
  EXPECT_FLOAT_EQ(recorder.draws[0].z, 1.5F);
  expectPoint(recorder.draws[0].transform, {0.0F, 0.0F}, {5.0F, 6.0F});
}

TEST_F(SceneTest, AtlasPagesDrawAtTheWorldPositionOfTheirEntity) {
  const flecs::entity group = child(root, {.position = {100.0F, 50.0F}});
  child(group, {.position = {40.0F, 10.0F}})
      .set<plum::AtlasPageVisual>({.page = 2, .size = 256.0F})
      .set<plum::DrawOrder>({.layer = 4});
  EXPECT_CALL(renderer, debugDrawAtlasPage(2U, glm::vec2(140.0F, 60.0F), 256.0F, 4));
  plum::renderScene(root, renderer);
}

TEST_F(SceneTest, BoxPivotOffsetsTheBoxFromTheOrigin) {
  child(root, {.position = {100.0F, 100.0F}})
      .set<BoxVisual>({.size = {40.0F, 20.0F}, .pivot = {0.0F, 0.0F}});
  plum::Box drawn;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const plum::Box& box) { drawn = box; });
  plum::renderScene(root, renderer);

  // Top-left pivot: the box's center sits half its size right of and below the origin.
  EXPECT_EQ(drawn.center, glm::vec2(20.0F, 10.0F));
  expectPoint(drawn.transform, drawn.center - (drawn.size * 0.5F), {100.0F, 100.0F});
}

TEST_F(SceneTest, SubmitsImagesWithPivotAndTint) {
  ON_CALL(renderer, addImage(_)).WillByDefault([](const plum::ImageData&) { return plum::ImageId{4}; });
  plum::IRenderer* rendererInterface = &renderer;
  plum::AssetConfig config{.root = plum::testing_support::testAssets(), .imagesInBackground = false};
  fruit::Injector<plum::IImageCache> injector(
      plum::testing_support::getTestImageCacheComponent, rendererInterface, &config);
  const plum::ImageHandle handle = injector.get<plum::IImageCache*>()->load("images/pixels-4x2.png");
  child(root, {.position = {50.0F, 60.0F}})
      .set<plum::ImageVisual>({.image = handle, .size = {32.0F, 16.0F},
                                 .tint = {1.0F, 0.0F, 0.0F, 1.0F}, .pivot = {1.0F, 1.0F}});
  plum::Image drawn;
  EXPECT_CALL(renderer, drawImage(_)).WillOnce([&](const plum::Image& image) { drawn = image; });
  plum::renderScene(root, renderer);

  EXPECT_EQ(drawn.image, plum::ImageId{4});
  EXPECT_EQ(drawn.center, glm::vec2(-16.0F, -8.0F));  // bottom-right corner on the origin
  EXPECT_EQ(drawn.tint, glm::vec4(1.0F, 0.0F, 0.0F, 1.0F));
  expectPoint(drawn.transform, {0.0F, 0.0F}, {50.0F, 60.0F});
}

TEST_F(SceneTest, RoundedImagesAreCutByAClipOfTheirOwn) {
  std::vector<plum::Clip> clips;
  ON_CALL(renderer, addClip(_)).WillByDefault([&](const plum::Clip& clip) {
    clips.push_back(clip);
    return static_cast<plum::ClipId>(clips.size());
  });
  std::vector<plum::Image> drawn;
  ON_CALL(renderer, drawImage(_)).WillByDefault([&](const plum::Image& image) { drawn.push_back(image); });
  const plum::ImageHandle picture = plum::ImageHandle::borrowed(plum::ImageId{4}, {8, 8});
  const flecs::entity list = child(root, {.position = {100.0F, 100.0F}})
                                 .set<plum::ClipsChildren>({.size = {60.0F, 60.0F}})
                                 .set<BoxVisual>({.size = {60.0F, 60.0F}, .pivot = {0, 0}, .cornerRadii = glm::vec4{5}});
  const flecs::entity square = child(list).set<plum::ImageVisual>({.image = picture, .size = {20, 20}});
  plum::renderScene(root, renderer);
  ASSERT_EQ(clips.size(), 1U) << "the list's; none for an image that is not rounded";
  EXPECT_EQ(drawn.back().clipId, plum::ClipId{1});

  // A turned one with too large radii: a circle around its center, inside the list's clip.
  clips.clear();
  square.set<Transform2D>({.position = {30, 30}, .rotation = 0.5F});
  square.ensure<plum::ImageVisual>().cornerRadii = glm::vec4{100};
  plum::renderScene(root, renderer);
  ASSERT_EQ(clips.size(), 2U);
  ASSERT_TRUE(clips[1].shape);
  EXPECT_EQ(clips[1].parent, plum::ClipId{1});
  EXPECT_EQ(clips[1].shape->halfSize, glm::vec2(10, 10));
  EXPECT_EQ(clips[1].shape->radii, glm::vec4(10));
  expectPoint(clips[1].shape->toLocal, {130, 130}, {0, 0});
  EXPECT_EQ(drawn.back().clipId, plum::ClipId{2});

  // Laid out, it is the rectangle that is rounded. Its border and children follow, as there is no box.
  clips.clear();
  square.set<Transform2D>({}).set<plum::LayoutRect>({.size = {40, 20}}).set<plum::BorderVisual>({});
  std::optional<plum::Box> border;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const plum::Box& box) { border = box; });
  plum::renderScene(root, renderer);
  ASSERT_EQ(clips.size(), 2U);
  EXPECT_EQ(clips[1].shape->halfSize, glm::vec2(20, 10));
  ASSERT_TRUE(border);
  EXPECT_EQ(border->cornerRadii, glm::vec4(100));

  // Scrolled out of view: neither a clip nor a draw.
  clips.clear();
  drawn.clear();
  square.set<Transform2D>({.position = {0, 200}});
  plum::renderScene(root, renderer);
  EXPECT_EQ(clips.size(), 1U);
  EXPECT_TRUE(drawn.empty());
}

TEST_F(SceneTest, PathVisualsDrawTheirPathInTheEntitysCoordinates) {
  plum::Path path;
  path.moveTo({0, 0}).lineTo({40, 0});
  const flecs::entity entity = child(root, {.position = {10.0F, 20.0F}})
      .set<plum::PathVisual>({.path = path, .fill = glm::vec4{1, 0, 0, 1}, .stroke = plum::Stroke{.width = 3}})
      .set<plum::DrawOrder>({.layer = 2, .z = 5});
  plum::PathDraw drawn;
  plum::Path seen;
  EXPECT_CALL(renderer, drawPath(_)).WillOnce([&](const plum::PathDraw& draw) {
    drawn = draw;
    seen = *draw.path;  // read during the call only
  });
  plum::renderScene(root, renderer);
  EXPECT_EQ(seen, path);
  EXPECT_EQ(drawn.fill, glm::vec4(1, 0, 0, 1));
  ASSERT_TRUE(drawn.stroke);
  EXPECT_EQ(drawn.stroke->width, 3.0F);
  EXPECT_EQ(drawn.layer, 2);
  EXPECT_EQ(drawn.z, 5.0F);
  expectPoint(drawn.transform, {0.0F, 0.0F}, {10.0F, 20.0F});

  // A path with neither fill nor stroke draws nothing itself.
  entity.set<plum::PathVisual>({.path = path});
  EXPECT_CALL(renderer, drawPath(_)).Times(0);
  plum::renderScene(root, renderer);
}

TEST_F(SceneTest, ChainsAndBentImagesFollowTheEntitysPath) {
  int nextImage = 1;
  ON_CALL(renderer, addImage(_)).WillByDefault([&](const plum::ImageData&) { return static_cast<plum::ImageId>(nextImage++); });
  plum::IRenderer* rendererInterface = &renderer;
  plum::AssetConfig config{.root = plum::testing_support::testAssets(), .imagesInBackground = false};
  fruit::Injector<plum::IImageCache> injector(
      plum::testing_support::getTestImageCacheComponent, rendererInterface, &config);
  plum::registerImageAssets(world, *injector.get<plum::IImageCache*>());
  const plum::ImageHandle face = injector.get<plum::IImageCache*>()->load("images/pixels-4x2.png");
  plum::Path path;
  path.moveTo({0, 0}).lineTo({0, 30});  // downwards: turned a quarter clockwise
  child(root, {.position = {100.0F, 0.0F}})
      .set<plum::PathVisual>({.path = path})
      .set<plum::PathImageVisual>({.image = face, .width = 6})
      .set<plum::ChainVisual>({.image = face, .alternatePath = "images/pixels-4x2.png", .size = {10, 4},
                                 .along = {.spacing = 10, .chord = true}});
  std::vector<plum::Image> links;
  plum::PathImage bent;
  EXPECT_CALL(renderer, drawImage(_)).WillRepeatedly([&](const plum::Image& image) { links.push_back(image); });
  EXPECT_CALL(renderer, drawPathImage(_)).WillOnce([&](const plum::PathImage& image) { bent = image; });
  plum::renderScene(root, renderer);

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
  const flecs::entity panel = child(root).set<BoxVisual>({.size = {7.0F, 1.0F}}).add<plum::Hidden>();
  child(panel).set<BoxVisual>({.size = {8.0F, 1.0F}});
  child(root).set<BoxVisual>({.size = {9.0F, 1.0F}});

  plum::renderScene(root, renderer);
  EXPECT_EQ(recorder.order(), (std::vector<std::string>{"box 9"}));
}

// drawSubtree (the Inspector's render view): the subtree alone, through the view's
// transform, cut to its clip, every visual on the view's layer and stack, its own order
// (layer, stacking context, z) as steps of z; a modal's backdrop and what is outside the
// subtree are left out.
TEST_F(SceneTest, DrawSubtreeDrawsTheSubtreeAloneThroughTheView) {
  const flecs::entity turned = child(root, {.position = {50.0F, 20.0F}, .rotation = 0.5F});
  const flecs::entity panel = child(turned, {.position = {10.0F, 0.0F}}).set<BoxVisual>({.size = {7.0F, 1.0F}});
  child(panel, {.position = {1.0F, 2.0F}})
      .set<BoxVisual>({.size = {8.0F, 1.0F}})
      .set<plum::DrawOrder>({.layer = 9, .z = 3.0F})
      .set<plum::StackingContext>({})
      .set<plum::Modal>({.dim = 0.5F});
  // No transform of its own: drawn where its parent is.
  world.entity().child_of(panel).set<BoxVisual>({.size = {6.0F, 1.0F}});
  child(panel).set<BoxVisual>({.size = {5.0F, 1.0F}}).add<plum::Hidden>();
  child(root).set<BoxVisual>({.size = {9.0F, 1.0F}});  // not in the subtree
  plum::updateWorldTransforms(root);

  struct Drawn {
    int width;
    glm::mat3 transform;
    std::uint8_t layer;
    std::uint16_t stack;
    float z;
    std::optional<plum::ClipRect> clip;
  };
  std::vector<Drawn> drawn;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&drawn](const plum::Box& box) {
    drawn.push_back({static_cast<int>(box.size.x), box.transform, box.layer, box.stack, box.z, box.clip});
  });
  glm::mat3 view{2.0F};
  view[2] = glm::vec3{300.0F, 400.0F, 1.0F};
  const plum::ClipRect clip{{300.0F, 400.0F}, {500.0F, 600.0F}};
  plum::drawSubtree(panel, renderer, {.transform = view, .clip = clip, .order = {.layer = 4, .stack = 7, .z = 100.0F}});

  ASSERT_EQ(drawn.size(), 3U);  // no backdrop, nothing hidden, nothing outside the subtree
  EXPECT_EQ(drawn[0].width, 7);
  EXPECT_EQ(drawn[1].width, 8);
  EXPECT_EQ(drawn[2].width, 6);
  for (const Drawn& d : drawn) {
    EXPECT_EQ(d.layer, 4);
    EXPECT_EQ(d.stack, 7);
    EXPECT_EQ(d.clip, clip);
  }
  EXPECT_EQ(drawn[0].z, 101.0F);
  EXPECT_EQ(drawn[1].z, 102.0F);  // in front, by its layer
  EXPECT_EQ(drawn[2].z, 101.0F);
  expectPoint(drawn[0].transform, {0.0F, 0.0F},
              plum::transformPoint(view, plum::transformPoint(panel.get<plum::WorldTransform2D>().matrix, {0.0F, 0.0F})));
  expectPoint(drawn[2].transform, {1.0F, 0.0F},
              plum::transformPoint(view, plum::transformPoint(panel.get<plum::WorldTransform2D>().matrix, {1.0F, 0.0F})));

  // A hidden entity draws nothing.
  drawn.clear();
  panel.add<plum::Hidden>();
  plum::drawSubtree(panel, renderer, {.transform = view});
  EXPECT_TRUE(drawn.empty());
}

// What is in front in the scene is in front in drawSubtree() too, whatever decides it there:
// layers, stacking contexts (nested ones too), z, a scroll container's bars.
TEST_F(SceneTest, DrawSubtreeKeepsTheOrderOfTheScene) {
  // Widths tell them apart; the scrollbar (4 px) is one of them.
  const auto box = [&](flecs::entity parent, float width, plum::DrawOrder order) {
    return child(parent).set<BoxVisual>({.size = {width, 1.0F}}).set<plum::DrawOrder>(order);
  };
  const flecs::entity all = box(root, 21.0F, {.layer = 2});
  box(all, 22.0F, {.layer = 5, .z = -50.0F});  // a high layer with a low z
  const flecs::entity front = box(all, 23.0F, {.layer = 3}).set<plum::StackingContext>({});
  const flecs::entity back = box(all, 24.0F, {.layer = 3}).set<plum::StackingContext>({});
  box(back, 25.0F, {.z = 1.0e6F});  // high, but in the window behind
  const flecs::entity nested = box(front, 26.0F, {.layer = 0, .z = -3.0F}).set<plum::StackingContext>({});
  box(nested, 27.0F, {.z = 0.25F});
  box(front, 28.0F, {.layer = 9, .z = 7.0F});  // inside a context the layer does not count
  box(all, 29.0F, {.layer = 0, .z = 9.0F});
  const flecs::entity scroll = box(front, 30.0F, {.z = 2.0F})
                                   .set<plum::LayoutRect>({.size = {10.0F, 20.0F}})
                                   .set<plum::ScrollContainer>({})
                                   .set<plum::ScrollState>({.content = {10.0F, 80.0F}, .viewport = {10.0F, 20.0F}});
  box(scroll, 31.0F, {.z = 900.0F});
  plum::bringToFront(front);
  plum::updateWorldTransforms(root);

  using Key = std::tuple<int, int, float>;
  std::vector<std::pair<float, Key>> drawn;  // width, order; in submission order
  ON_CALL(renderer, drawBox(_)).WillByDefault([&drawn](const plum::Box& b) {
    drawn.emplace_back(b.size.x, Key{b.layer, b.stack, b.z});
  });
  for (const flecs::entity entity : {all, front, nested, scroll}) {
    drawn.clear();
    plum::submitDrawables(root, renderer);
    const auto scene = drawn;
    drawn.clear();
    plum::drawSubtree(entity, renderer, {.order = {.layer = 4, .stack = 7, .z = 1.0e4F}});
    ASSERT_FALSE(drawn.empty());
    for (const auto& [width, order] : drawn) {
      EXPECT_EQ(std::get<0>(order), 4);
      EXPECT_EQ(std::get<1>(order), 7);
      EXPECT_GT(std::get<2>(order), 1.0e4F);
      EXPECT_LT(std::get<2>(order), 1.0e4F + plum::kSubtreeDepth);
    }
    const auto inScene = [&](float width) {
      return std::ranges::find(scene, width, [](const auto& d) { return d.first; })->second;
    };
    for (const auto& [a, orderA] : drawn) {
      for (const auto& [b, orderB] : drawn) {
        EXPECT_EQ(orderA < orderB, inScene(a) < inScene(b)) << "boxes " << a << " and " << b;
      }
    }
  }
}

TEST_F(SceneTest, MovingAParentMovesItsChildrenOnTheNextUpdate) {
  const flecs::entity parent = child(root, {.position = {0.0F, 0.0F}});
  const flecs::entity leaf = child(parent, {.position = {1.0F, 1.0F}});
  plum::updateWorldTransforms(root);
  parent.set<Transform2D>({.position = {100.0F, 0.0F}});
  plum::updateWorldTransforms(root);

  expectPoint(leaf.get<plum::WorldTransform2D>().matrix, {0.0F, 0.0F}, {101.0F, 1.0F});
}

}  // namespace
