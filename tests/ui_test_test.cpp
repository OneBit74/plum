// SPDX-License-Identifier: MPL-2.0
// UiTest, the test driver programs use (plum/ecs/ui_test.hpp).
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <stdexcept>
#include <string>

#include "plum/core/state.hpp"
#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/ui_test.hpp"
#include "plum/ecs/widgets.hpp"

namespace {

using namespace plum;
using ::testing::HasSubstr;

flecs::entity column(flecs::entity root) { return spawn(root, LayoutContainer{.padding = glm::vec4{20}, .gap = 10}); }

TEST(UiTestDriver, ClicksWhatIsNamed) {
  UiTest test;
  const flecs::entity page = column(test.root());
  const State<int> count{0};
  bindText(makeLabel(page, ""), [count] { return "Clicked " + std::to_string(count.get()) + " times"; });
  makeButton(page, "Click me").observe<Click>([count](Click&) { count.set(count.peek() + 1); });
  const flecs::entity box = spawn(page, Checkbox{.label = "Sound"});
  test.click("Click me");
  test.click("Click me");
  EXPECT_TRUE(test.shows("Clicked 2 times"));
  EXPECT_FALSE(test.shows("Clicked 1 times"));
  test.click("Sound");
  EXPECT_TRUE(box.get<Checkbox>().checked);
  EXPECT_EQ(test.find("Sound", AccessRole::CheckBox), box);
  EXPECT_EQ(test.find("Sound", AccessRole::Button).id(), 0U);
}

// The middle is found through the entity's own transform.
TEST(UiTestDriver, ClicksWhatIsTurned) {
  UiTest test;
  int clicks = 0;
  const flecs::entity button = spawn(test.root(), Transform2D{.position = {300, 200}, .rotation = 0.7F, .scale = {1.5F, 1.0F}},
                                     BoxVisual{.size = {200, 20}}, Interactive{}, Accessible{.role = AccessRole::Button, .name = "Turned"});
  button.observe<Click>([&clicks](Click&) { ++clicks; });
  test.click("Turned");
  EXPECT_EQ(clicks, 1);
}

TEST(UiTestDriver, TypesAndMovesTheFocus) {
  UiTest test;
  const flecs::entity page = column(test.root());
  const flecs::entity field = spawn(page, TextField{.placeholder = "Name"}, LayoutItem{SizeRule::fixed(200)}, Accessible{.name = "Name"});
  makeButton(page, "Save");
  EXPECT_EQ(test.focused(), "");
  test.press(Key::Tab);
  EXPECT_EQ(test.focused(), "Name");
  test.type("Z\u00fcrich");
  EXPECT_EQ(field.get<TextField>().text, "Z\u00fcrich");
  test.press(Key::Tab);
  EXPECT_EQ(test.focused(), "Save");
}

TEST(UiTestDriver, WaitsForAnimations) {
  UiTest test;
  const flecs::entity box = spawn(test.root(), Transform2D{}, BoxVisual{.size = {10, 10}});
  animate(box, Tween{.field = field(&Transform2D::rotation), .to = 1.0F, .seconds = 0.5F});
  test.wait(0.25);
  EXPECT_LT(box.get<Transform2D>().rotation, 1.0F);
  EXPECT_GT(box.get<Transform2D>().rotation, 0.0F);
  test.wait(0.5);
  EXPECT_EQ(box.get<Transform2D>().rotation, 1.0F);
}

TEST(UiTestDriver, SaysWhatThereIsWhenSomethingIsMissing) {
  UiTest test;
  const flecs::entity page = column(test.root());
  makeButton(page, "Save");
  const flecs::entity hidden = makeButton(page, "Delete");
  hidden.add<Hidden>();
  EXPECT_FALSE(test.shows("Delete"));
  try {
    test.click("Delete");
    FAIL();
  } catch (const std::runtime_error& error) {
    EXPECT_THAT(error.what(), HasSubstr("\"Delete\""));
    EXPECT_THAT(error.what(), HasSubstr("Button \"Save\""));
  }
  EXPECT_THROW(test.click(hidden), std::runtime_error);
}

}  // namespace
