// SPDX-License-Identifier: MPL-2.0
// What the engine offers for controls that programs and libraries make themselves: Adjustable,
// FocusesParent, Themed::image, and Accessible with a value.
#include <gtest/gtest.h>

#include <algorithm>
#include <optional>
#include <vector>

#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "accessibility_fixture.hpp"

namespace {

using namespace plum;

class OwnControlTest : public testing_support::AccessibilityTest {
 protected:
  flecs::entity makeControl(flecs::entity parent, Transform2D place = {}) {
    const flecs::entity control = spawn(parent, place, BoxVisual{.size = {100, 20}, .pivot = {0, 0}}, Interactive{}, Focusable{}, Adjustable{},
                                        Accessible{.role = AccessRole::Slider, .name = "Volume", .value = "half", .number = 5, .minimum = 0, .maximum = 10, .step = 1});
    control.observe<Click>([this](Click&) { ++clicks; });
    control.observe<AdjustRequested>([this](AdjustRequested& e) { requests.push_back(e); });
    return control;
  }
  int clicks{0};
  std::vector<AdjustRequested> requests;
};

TEST_F(OwnControlTest, AScreenReaderIsToldTheValueAndMayChangeIt) {
  const flecs::entity control = makeControl(root);
  frame();
  const AccessNode told = node(tree(), control);
  EXPECT_EQ(told.role, AccessRole::Slider);
  EXPECT_EQ(told.value, "half");
  EXPECT_EQ(told.number, 5);
  EXPECT_EQ(told.minimum, 0);
  EXPECT_EQ(told.maximum, 10);
  EXPECT_EQ(told.step, 1);
  EXPECT_TRUE(std::ranges::contains(told.actions, AccessAction::Increment));
  EXPECT_FALSE(std::ranges::contains(told.actions, AccessAction::Click));

  access.connect();
  frame();
  access.actions = {{.action = AccessAction::Increment, .target = control.id()},
                    {.action = AccessAction::Decrement, .target = control.id()},
                    {.action = AccessAction::SetValue, .target = control.id(), .number = 7.5},
                    {.action = AccessAction::Click, .target = control.id()}};
  frame();
  ASSERT_EQ(requests.size(), 3U);
  EXPECT_EQ(requests[0].steps, 1);
  EXPECT_EQ(requests[1].steps, -1);
  EXPECT_EQ(requests[2].value, 7.5);
  EXPECT_EQ(clicks, 0);
}

TEST_F(OwnControlTest, ProgressIsReadButNotChangedAndAStateIsTold) {
  const flecs::entity progress = spawn(root, BoxVisual{.size = {10, 10}}, Accessible{.role = AccessRole::ProgressIndicator, .number = 3});
  const flecs::entity box = spawn(root, BoxVisual{.size = {10, 10}}, Interactive{}, Focusable{}, Accessible{.role = AccessRole::CheckBox, .checked = true});
  frame();
  EXPECT_EQ(node(tree(), progress).number, 3);
  EXPECT_FALSE(std::ranges::contains(node(tree(), progress).actions, AccessAction::Increment));
  EXPECT_EQ(node(tree(), box).checked, true);
  EXPECT_TRUE(std::ranges::contains(node(tree(), box).actions, AccessAction::Click));
}

TEST_F(OwnControlTest, EnterIsNoClickOnWhatIsAdjusted) {
  const flecs::entity control = makeControl(root);
  requestFocus(world, control);
  frame();
  frame({KeyEvent{.key = Key::Enter}});
  EXPECT_EQ(clicks, 0);
  control.remove<Adjustable>();
  frame({KeyEvent{.key = Key::Enter}});
  EXPECT_EQ(clicks, 1);
}

TEST_F(OwnControlTest, ItsOwnKeysScrollNothingAroundItAlsoWhenTurned) {
  const flecs::entity list = spawn(root, Transform2D{}, LayoutContainer{}, LayoutItem{SizeRule::fixed(200), SizeRule::fixed(100)}, ScrollContainer{});
  spawn(list, BoxVisual{}, LayoutItem{SizeRule::fixed(50), SizeRule::fixed(1000)});
  const flecs::entity control = makeControl(list);
  compose(control, Floating{}, Transform2D{});
  requestFocus(world, control);
  frame();
  frame();
  const auto scrolledBy = [&](Key key) {
    const float before = list.get<ScrollState>().destination().y;
    frame({KeyEvent{.key = key}});
    frame({KeyEvent{.key = key, .action = KeyAction::Release}});
    return list.get<ScrollState>().destination().y != before;
  };
  EXPECT_FALSE(scrolledBy(Key::Right));
  EXPECT_FALSE(scrolledBy(Key::End));
  EXPECT_TRUE(scrolledBy(Key::Down));
  control.set<Transform2D>({.rotation = 1.5708F});
  frame();
  EXPECT_EQ(localArrow(control, Key::Down)->axis, 0);
  EXPECT_EQ(localArrow(control, Key::Down)->sign, 1.0F);
  EXPECT_EQ(localArrow(control, Key::Enter), std::nullopt);
  EXPECT_FALSE(scrolledBy(Key::Down));
}

TEST_F(OwnControlTest, APressOnAPartFocusesTheControl) {
  const flecs::entity control = makeControl(root, {.position = {600, 400}, .rotation = 0.5F});
  const flecs::entity part = spawn(control, Transform2D{.position = {50, 10}}, BoxVisual{.size = {10, 10}}, Interactive{}, FocusesParent{});
  frame();
  const glm::vec2 at{part.get<WorldTransform2D>().matrix[2]};
  UiFixture::click(at);
  EXPECT_EQ(ui.focus().focused(), control);
}

TEST_F(OwnControlTest, AnImagesTintFollowsTheTheme) {
  const flecs::entity icon = spawn(root, Transform2D{}, ImageVisual{.image = ImageHandle::borrowed(ImageId{4}, {8, 8}), .size = {8, 8}, .tint = {1, 0, 0, 1}});
  glm::vec4 tint{0.0F};
  ON_CALL(renderer, drawImage(::testing::_)).WillByDefault([&](const Image& image) { tint = image.tint; });
  const auto drawn = [&] {
    frame();
    ui.draw(root, renderer);
    return tint;
  };
  EXPECT_EQ(drawn(), glm::vec4(1, 0, 0, 1));
  registerReflection(world);
  icon.set<Themed>({});
  EXPECT_TRUE(writeField<Themed>(icon, "image", R"(["Accent"])"));
  EXPECT_EQ(drawn(), Theme::dark()[ThemeColor::Accent]);
  world.set<Theme>(Theme::light());
  EXPECT_EQ(drawn(), Theme::light()[ThemeColor::Accent]);
}

}  // namespace
