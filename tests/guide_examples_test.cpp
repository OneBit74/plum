// SPDX-License-Identifier: MPL-2.0
// docs/GUIDE.md shows the code of docs/examples/guide_examples.cpp next to pictures rendered
// from it (by guide_images, which needs a GPU and runs by hand). These tests keep them in
// step without a GPU: the guide's code is the examples' code, every example has its block
// and picture, and every example builds and lays out.

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "plum/ecs/animation.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"
#include "guide_examples.hpp"
#include "guide_snippets.hpp"
#include "mocks.hpp"

namespace {

const std::filesystem::path kGuide = PLUM_GUIDE_PATH;

std::string readFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream text;
  text << in.rdbuf();
  return text.str();
}

TEST(GuideExamplesTest, TheGuideShowsTheExamplesCode) {
  const auto snippets = plum::guide::extractSnippets(readFile(PLUM_GUIDE_EXAMPLES_SOURCE));
  const auto blocks = plum::guide::guideBlocks(readFile(kGuide));
  for (const plum::guide::Example& example : plum::guide::examples()) {
    SCOPED_TRACE(example.name);
    ASSERT_TRUE(snippets.contains(example.name)) << "no guide:begin marker in guide_examples.cpp";
    ASSERT_TRUE(blocks.contains(example.name)) << "no <!-- guide-example --> block in the guide";
    EXPECT_EQ(blocks.at(example.name), snippets.at(example.name))
        << "the guide's code differs from the example: run guide_images (see docs/examples)";
    EXPECT_NE(std::filesystem::exists(kGuide.parent_path() / "images" / (example.name + ".png")), example.pictureToCome)
        << "no picture: run guide_images; there is one now: take pictureToCome out of the example";
  }
  EXPECT_EQ(blocks.size(), plum::guide::examples().size()) << "a guide block without an example";
}

// The shader the recipe with materials shows is the one it is built with.
TEST(GuideExamplesTest, TheGuideShowsTheExamplesShader) {
  const std::filesystem::path file = std::filesystem::path{PLUM_GUIDE_EXAMPLES_SOURCE}.parent_path() / "shaders/charge.sc";
  std::string shader = readFile(file);
  ASSERT_TRUE(shader.starts_with("// SPDX"));
  shader.erase(0, shader.find('\n') + 1);
  EXPECT_NE(readFile(kGuide).find("```glsl\n" + shader + "```\n"), std::string::npos) << "the guide's shader differs from charge.sc";
  ASSERT_EQ(plum::guide::shaders().size(), 1U);
  EXPECT_TRUE(plum::guide::shaders()[0].usesTime);
}

TEST(GuideExamplesTest, UpdatingTheGuideRewritesOnlyTheBlocks) {
  const std::string guide =
      "intro\n<!-- guide-example: a -->\nold\n<!-- /guide-example -->\noutro\n";
  const std::string updated = plum::guide::updateGuide(guide, {{"a", {.code = "x();\ny();", .title = "T", .width = 120}}});
  EXPECT_EQ(updated,
            "intro\n<!-- guide-example: a -->\n```cpp\nx();\ny();\n```\n\n"
            "<img src=\"images/a.png\" width=\"120\" alt=\"T\">\n<!-- /guide-example -->\noutro\n");
  EXPECT_EQ(plum::guide::guideBlocks(updated).at("a"), "x();\ny();");
  EXPECT_EQ(plum::guide::extractSnippets("int f() {\n    // guide:begin s\n    a();\n\n      b();\n    // guide:end\n}\n").at("s"),
            "a();\n\n  b();");
}

TEST(GuideExamplesTest, EveryExampleBuildsAndLaysOut) {
  for (const plum::guide::Example& example : plum::guide::examples()) {
    SCOPED_TRACE(example.name);
    flecs::world world;
    plum::registerSceneComponents(world);
    plum::registerInteractionComponents(world);
    plum::registerLayoutComponents(world);
    plum::registerFocusComponents(world);
    plum::registerTextFieldComponents(world, nullptr);
    plum::registerScrollComponents(world);
    plum::registerWidgetComponents(world);
    plum::registerAnimationComponents(world);
    ::testing::NiceMock<plum::testing_support::MockRenderer> renderer;
    const flecs::entity root = world.entity().set<plum::Transform2D>({});
    const flecs::entity layoutRoot = example.build(root);
    ASSERT_TRUE(layoutRoot.is_alive());
    for (int frame = 0; frame < 3; ++frame) {
      plum::updateLayout(layoutRoot, glm::vec2{0.0F}, renderer);
      plum::updateWidgets(world, renderer);
      plum::updateWorldTransforms(root);
      plum::submitDrawables(root, renderer);
    }
    EXPECT_GT(layoutRoot.get<plum::LayoutRect>().size.x, 0.0F);
  }
}

}  // namespace
