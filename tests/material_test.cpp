// SPDX-License-Identifier: MPL-2.0
// MaterialVisual in the scene, without a GPU: what reaches the renderer, names that are missing,
// and the frames a material that uses the time asks for. The shaders themselves:
// tests/gpu/material_test.cpp.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <fruit/fruit.h>

#include "plum/ecs/frames.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/template_file.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/render/material.hpp"
#include "test_image_cache.hpp"
#include "ui_fixture.hpp"

namespace plum {
namespace {

using ::testing::_;
using ::testing::HasSubstr;
using ::testing::Not;

class MaterialTest : public testing_support::UiFixture {
 protected:
  MaterialTest() {
    ON_CALL(renderer, contentScale()).WillByDefault(::testing::Return(1.0F));
    ON_CALL(renderer, addMaterial(_)).WillByDefault([this](const MaterialShader& shader) {
      if (shader.name == "refused") {
        throw std::runtime_error("material \"refused\" was not compiled for Testing");
      }
      added.emplace_back(shader.name);
      return MaterialHandle{static_cast<std::uint32_t>(added.size())};
    });
    ON_CALL(renderer, drawMaterial(_)).WillByDefault([this](const MaterialBox& box) {
      drawn.push_back(box);
      order.emplace_back("material");
    });
    ON_CALL(renderer, drawBox(_)).WillByDefault([this](const Box&) { order.emplace_back("box"); });
    registerMaterials(world, renderer, kShaders);
  }

  // A frame that is drawn, at `time`; whether another was asked for right away.
  bool draws(float time = 0.0F) {
    frame({.position = {700, 500}}, {}, time);
    (void)takeFrameDemand(world);  // what the update asked for
    drawn.clear();
    order.clear();
    ui.draw(root, renderer);
    return std::isfinite(takeFrameDemand(world));
  }

  static constexpr std::array<MaterialShader, 2> kShaders{{{.name = "still"}, {.name = "moving", .usesTime = true}}};
  std::vector<std::string> added;
  std::vector<MaterialBox> drawn;
  std::vector<std::string> order;
};

TEST_F(MaterialTest, FillsTheEntitysBox) {
  const flecs::entity box = spawn(root,
                                  Transform2D{.position = {100, 50}},
                                  MaterialVisual{.material = "still", .p0 = {1, 2, 3, 4}, .p3 = {5, 6, 7, 8}},
                                  BoxVisual{.size = {40, 20}, .color = {1, 0, 0, 0.5F}, .pivot = {0, 0}, .cornerRadii = glm::vec4{4}},
                                  BorderVisual{.width = 2, .color = {1, 1, 1, 1}},
                                  DrawOrder{.layer = 2, .z = 3});
  EXPECT_FALSE(draws(1.0F));  // no time, no frames
  ASSERT_EQ(drawn.size(), 1U);
  const MaterialBox& shown = drawn[0];
  EXPECT_EQ(shown.material.id, 1U);
  EXPECT_EQ(shown.center, glm::vec2(20, 10));
  EXPECT_EQ(shown.size, glm::vec2(40, 20));
  EXPECT_EQ(shown.color, glm::vec4(1, 0, 0, 0.5F));
  EXPECT_EQ(shown.cornerRadii, glm::vec4(4));
  EXPECT_EQ(shown.parameters[0], glm::vec4(1, 2, 3, 4));
  EXPECT_EQ(shown.parameters[3], glm::vec4(5, 6, 7, 8));
  EXPECT_FALSE(shown.image);
  EXPECT_EQ(shown.time, 0.0F);
  EXPECT_EQ(shown.layer, 2);
  EXPECT_EQ(shown.transform, box.get<WorldTransform2D>().matrix);
  EXPECT_EQ(order, (std::vector<std::string>{"material", "box"}));  // the border over it

  // Transparent boxes draw nothing; what a shader makes of the color is its own business.
  box.ensure<BoxVisual>().color.a = 0.0F;
  draws();
  EXPECT_EQ(drawn.size(), 1U);
  box.ensure<MaterialVisual>().material.clear();  // a plain box again
  draws();
  EXPECT_TRUE(drawn.empty());
}

TEST_F(MaterialTest, BringsItsBoxAndFillsTheLayout) {
  const flecs::entity panel = spawn(root,
                                    LayoutContainer{},
                                    LayoutItem{SizeRule::fixed(120), SizeRule::fixed(30)},
                                    MaterialVisual{.material = "still"});
  EXPECT_TRUE(panel.has<BoxVisual>());
  spawn(panel, BoxVisual{.size = {10, 10}});  // over the material, as over a box
  draws();
  ASSERT_EQ(drawn.size(), 1U);
  EXPECT_EQ(drawn[0].size, glm::vec2(120, 30));
  EXPECT_EQ(order, (std::vector<std::string>{"material", "box"}));
}

TEST_F(MaterialTest, UsingTheTimeAsksForFramesOnlyWhileSomeOfItShows) {
  const flecs::entity box = spawn(root,
                                  Transform2D{.position = {100, 100}},
                                  MaterialVisual{.material = "moving"},
                                  BoxVisual{.size = {40, 40}});
  draws(1.0F);
  EXPECT_TRUE(draws(2.5F));
  ASSERT_EQ(drawn.size(), 1U);
  EXPECT_EQ(drawn[0].time, 2.5F);

  const auto place = [&](glm::vec2 at) { box.set<Transform2D>({.position = at}); };
  place({819, 100});  // its left edge is still in the window (800 wide)
  EXPECT_TRUE(draws(3.0F));
  place({830, 100});
  EXPECT_FALSE(draws(3.5F));
  place({100, 100});
  EXPECT_TRUE(draws(4.0F));
  box.add<Hidden>();
  EXPECT_FALSE(draws(4.5F));
  EXPECT_TRUE(drawn.empty());
}

TEST_F(MaterialTest, UsingTheTimeInsideAClipAsksForNoFramesWhereItIsCutAway) {
  const flecs::entity frame = spawn(root,
                                    Transform2D{.position = {100, 100}, .rotation = 0.4F},
                                    BoxVisual{.size = {60, 60}, .pivot = {0, 0}},
                                    ClipsChildren{.size = {60, 60}});
  const flecs::entity box = spawn(frame, Transform2D{.position = {20, 20}}, MaterialVisual{.material = "moving"},
                                  BoxVisual{.size = {20, 20}});
  EXPECT_TRUE(draws());
  box.set<Transform2D>({.position = {300, 20}});
  EXPECT_FALSE(draws());
}

TEST_F(MaterialTest, AMissingOneIsReportedOnceAndDrawnWithTheEmptyHandle) {
  spawn(root, MaterialVisual{.material = "typo"}, BoxVisual{.size = {10, 10}});
  spawn(root, MaterialVisual{.material = "typo"}, BoxVisual{.size = {10, 10}});
  ::testing::internal::CaptureStderr();
  draws();
  draws();
  const std::string log = ::testing::internal::GetCapturedStderr();
  EXPECT_THAT(log, HasSubstr("typo"));
  EXPECT_EQ(log.find("typo"), log.rfind("typo"));
  ASSERT_EQ(drawn.size(), 2U);
  EXPECT_FALSE(drawn[0].material);

  // Registered later, it is there.
  const std::array<MaterialShader, 1> late{{{.name = "typo"}}};
  registerMaterials(world, renderer, late);
  draws();
  EXPECT_TRUE(drawn[0].material);
}

TEST_F(MaterialTest, ANameUsedAgainReplacesTheMaterialAndARefusedOneIsReported) {
  spawn(root, MaterialVisual{.material = "still"}, BoxVisual{.size = {10, 10}});
  EXPECT_CALL(renderer, removeMaterial(MaterialHandle{1}));
  const std::array<MaterialShader, 2> next{{{.name = "refused"}, {.name = "still"}}};
  ::testing::internal::CaptureStderr();
  registerMaterials(world, renderer, next);
  EXPECT_THAT(::testing::internal::GetCapturedStderr(), HasSubstr("\"refused\" was not compiled"));
  draws();
  EXPECT_EQ(drawn.at(0).material.id, 3U);
}

TEST_F(MaterialTest, AnotherShaderUnderATakenNameIsReportedTheSameOneAgainIsNot) {
  const std::array<std::uint8_t, 2> code{1, 2};
  const std::array<MaterialShader, 1> mine{{{.name = "mine", .glsl = code}}};
  ::testing::internal::CaptureStderr();
  registerMaterials(world, renderer, mine);
  registerMaterials(world, renderer, mine);  // a library installed again
  EXPECT_EQ(::testing::internal::GetCapturedStderr(), "");
  const std::array<std::uint8_t, 2> others{1, 2};
  const std::array<MaterialShader, 1> another{{{.name = "mine", .glsl = others}}};
  ::testing::internal::CaptureStderr();
  registerMaterials(world, renderer, another);
  EXPECT_THAT(::testing::internal::GetCapturedStderr(), HasSubstr("another material \"mine\""));
}

TEST_F(MaterialTest, ImagesComeByPathAndAreSharedWithOtherWorlds) {
  AssetConfig config{PLUM_TEST_ASSETS_DIR};
  ON_CALL(renderer, addImage(_)).WillByDefault(::testing::Return(ImageId{9}));
  fruit::Injector<IImageCache> images(testing_support::getTestImageCacheComponent, static_cast<IRenderer*>(&renderer), &config);
  {
    flecs::world other;
    registerSceneComponents(other);
    registerImageAssets(world, *images.get<IImageCache*>());
    shareAssets(world, other);
    for (flecs::world* made : {&world, &other}) {
      const flecs::entity top = made->entity().set<Transform2D>({});
      spawn(top, MaterialVisual{.material = "still", .imagePath = "images/icon-128.png"}, BoxVisual{.size = {10, 10}});
      updateWorldTransforms(top);
      drawn.clear();
      renderScene(top, renderer);
      ASSERT_EQ(drawn.size(), 1U);
      EXPECT_EQ(drawn[0].material.id, 1U);
      EXPECT_EQ(drawn[0].image, ImageId{9});
      top.destruct();
    }
  }
}

TEST_F(MaterialTest, TemplateFilesNameIt) {
  const auto made = readTemplate(world, R"(// PLUM template 1
node("Water",
  BoxVisual{.size = {40, 20}},
  MaterialVisual{.material = "moving", .p0 = {0.5, 1, 0, 0}})
)");
  ASSERT_TRUE(made) << made.error().message;
  const flecs::entity water = instantiate(root, findTemplate(world, "Water"));
  EXPECT_TRUE(draws());
  ASSERT_EQ(drawn.size(), 1U);
  EXPECT_EQ(drawn[0].material.id, 2U);
  EXPECT_EQ(drawn[0].parameters[0], glm::vec4(0.5F, 1, 0, 0));
  EXPECT_EQ(water.get<MaterialVisual>().material, "moving");
}

}  // namespace
}  // namespace plum
