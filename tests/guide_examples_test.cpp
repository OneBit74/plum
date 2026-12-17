// docs/GUIDE.md shows the code of docs/examples/guide_examples.cpp next to pictures rendered
// from it (by guide_images, which needs a GPU and runs by hand). These tests keep them in
// step without a GPU: the guide's code is the examples' code, every example has its block
// and picture, and every example builds and lays out.

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "engine/ecs/animation.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/text_field.hpp"
#include "engine/ecs/theme.hpp"
#include "engine/ecs/widgets.hpp"
#include "guide_examples.hpp"
#include "guide_snippets.hpp"
#include "mocks.hpp"

namespace {

const std::filesystem::path kGuide = ENGINE_GUIDE_PATH;

std::string readFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream text;
  text << in.rdbuf();
  return text.str();
}

TEST(GuideExamplesTest, TheGuideShowsTheExamplesCode) {
  const auto snippets = engine::guide::extractSnippets(readFile(ENGINE_GUIDE_EXAMPLES_SOURCE));
  const auto blocks = engine::guide::guideBlocks(readFile(kGuide));
  for (const engine::guide::Example& example : engine::guide::examples()) {
    SCOPED_TRACE(example.name);
    ASSERT_TRUE(snippets.contains(example.name)) << "no guide:begin marker in guide_examples.cpp";
    ASSERT_TRUE(blocks.contains(example.name)) << "no <!-- guide-example --> block in the guide";
    EXPECT_EQ(blocks.at(example.name), snippets.at(example.name))
        << "the guide's code differs from the example: run guide_images (see docs/examples)";
    EXPECT_TRUE(std::filesystem::exists(kGuide.parent_path() / "images" / (example.name + ".png")));
  }
  EXPECT_EQ(blocks.size(), engine::guide::examples().size()) << "a guide block without an example";
}

TEST(GuideExamplesTest, UpdatingTheGuideRewritesOnlyTheBlocks) {
  const std::string guide =
      "intro\n<!-- guide-example: a -->\nold\n<!-- /guide-example -->\noutro\n";
  const std::string updated = engine::guide::updateGuide(guide, {{"a", {.code = "x();\ny();", .title = "T", .width = 120}}});
  EXPECT_EQ(updated,
            "intro\n<!-- guide-example: a -->\n```cpp\nx();\ny();\n```\n\n"
            "<img src=\"images/a.png\" width=\"120\" alt=\"T\">\n<!-- /guide-example -->\noutro\n");
  EXPECT_EQ(engine::guide::guideBlocks(updated).at("a"), "x();\ny();");
  EXPECT_EQ(engine::guide::extractSnippets("int f() {\n    // guide:begin s\n    a();\n\n      b();\n    // guide:end\n}\n").at("s"),
            "a();\n\n  b();");
}

TEST(GuideExamplesTest, EveryExampleBuildsAndLaysOut) {
  for (const engine::guide::Example& example : engine::guide::examples()) {
    SCOPED_TRACE(example.name);
    flecs::world world;
    engine::registerSceneComponents(world);
    engine::registerInteractionComponents(world);
    engine::registerLayoutComponents(world);
    engine::registerFocusComponents(world);
    engine::registerTextFieldComponents(world, nullptr);
    engine::registerScrollComponents(world);
    engine::registerWidgetComponents(world);
    engine::registerAnimationComponents(world);
    ::testing::NiceMock<engine::testing_support::MockRenderer> renderer;
    const flecs::entity root = world.entity().set<engine::Transform2D>({});
    const flecs::entity layoutRoot = example.build(root);
    ASSERT_TRUE(layoutRoot.is_alive());
    for (int frame = 0; frame < 3; ++frame) {
      engine::updateLayout(layoutRoot, glm::vec2{0.0F}, renderer);
      engine::updateWidgets(world, renderer);
      engine::updateWorldTransforms(root);
      engine::submitDrawables(root, renderer);
    }
    EXPECT_GT(layoutRoot.get<engine::LayoutRect>().size.x, 0.0F);
  }
}

}  // namespace
