// SPDX-License-Identifier: MPL-2.0
// UiTest, the test driver programs use (plum/testing/ui_test.hpp).
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <stdexcept>
#include <string>

#include "plum/core/state.hpp"
#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/testing/ui_test.hpp"
#include "test_paths.hpp"

namespace {

using namespace plum;
using plum::testing::UiTest;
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
  EXPECT_EQ(UiTest::center(button), glm::vec2(300, 200));  // a box lies around its position
}

TEST(UiTestDriver, TypesAndMovesTheFocus) {
  UiTest test;
  const flecs::entity page = column(test.root());
  const flecs::entity field = spawn(page, TextField{.placeholder = "Name"}, LayoutItem{SizeRule::fixed(200)}, Accessible{.name = "Name"});
  makeButton(page, "Save");
  EXPECT_EQ(test.focusedName(), "");
  test.press(Key::Tab);
  EXPECT_EQ(test.focusedName(), "Name");
  test.type("Z\u00fcrich");
  EXPECT_EQ(field.get<TextField>().text, "Z\u00fcrich");
  test.press(Key::Tab);
  EXPECT_EQ(test.focusedName(), "Save");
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

TEST(UiTestDriver, DrivesControlsAsAUserDoes) {
  UiTest test{{.assets = plum::testing_support::testAssets(), .font = "fonts/Inter-Regular.ttf"}};
  const flecs::entity panel = spawn(test.root(), Transform2D{.position = {200, 100}, .rotation = 0.4F}, LayoutContainer{.gap = 10});
  const flecs::entity box = spawn(panel, Checkbox{.label = "Sound"});
  const flecs::entity field = spawn(panel, TextField{}, LayoutItem{SizeRule::fixed(200), SizeRule::fixed(30)});
  const flecs::entity slider = spawn(panel, Slider{.value = 0.0F}, LayoutItem{SizeRule::fixed(200), SizeRule::fixed(6)});
  test.frame(2);
  EXPECT_TRUE(std::ranges::contains(test.renderer().texts, std::string{"Sound"}));
  EXPECT_GT(box.get<LayoutRect>().size.x, 40.0F);  // the font is a real one

  test.click(box);
  EXPECT_TRUE(box.get<Checkbox>().checked);
  EXPECT_EQ(test.accessNode(box)->checked, true);
  test.click(field);
  EXPECT_EQ(test.focused(), field);
  test.type("gr\u00fcn");
  test.press(Key::Backspace);
  EXPECT_EQ(field.get<TextField>().text, "gr\u00fc");
  test.click(slider);
  EXPECT_NEAR(slider.get<Slider>().value, 0.5F, 0.01F);
  test.request(slider, AccessAction::SetValue, 0.25);
  EXPECT_EQ(slider.get<Slider>().value, 0.25F);
  EXPECT_EQ(test.accessNode(panel), std::nullopt);

  test.click(slider);  // brings the knob to the middle
  test.pointerDown();
  test.movePointer({700, 500});
  test.pointerUp();
  EXPECT_EQ(slider.get<Slider>().value, 1.0F);
}

}  // namespace
