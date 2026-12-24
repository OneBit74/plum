// SPDX-License-Identifier: MPL-2.0
// Controls adjusted by keys and gamepads: sliders, the color picker's parts, dividers.
#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

#include <glm/gtc/constants.hpp>

#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/widgets.hpp"
#include "ui_fixture.hpp"

namespace {

using namespace plum;

class AdjustableControlsTest : public plum::testing_support::UiFixture {
 protected:
  void SetUp() override { root.set<LayoutContainer>({}); }

  // A slider of 100 x 6 in a list that could scroll both ways, `turned` around its middle.
  void makeSlider(Slider options, float turned = 0.0F) {
    list = spawn(root, LayoutContainer{}, LayoutItem{SizeRule::fixed(200), SizeRule::fixed(200)},
                 ScrollContainer{.horizontal = true, .smooth = false});
    slider = spawn(list, LayoutItem{SizeRule::fixed(100), SizeRule::fixed(6)}, options, Transform2D{.rotation = turned});
    spawn(list, LayoutItem{SizeRule::fixed(900), SizeRule::fixed(900)});
    slider.observe<ValueChanged>([this](ValueChanged& changed) { values.push_back(static_cast<float>(changed.value)); });
    frame();
    frame();
    ui.focus().focus(slider);
    frame();  // it scrolls into view
    start = offset();
  }
  [[nodiscard]] glm::vec2 offset() const { return list.get<ScrollState>().offset; }
  [[nodiscard]] float value() const { return slider.get<Slider>().value; }
  float after(Key key, KeyModifiers modifiers = {}) {
    press(key, modifiers);
    return value();
  }
  void pad(GamepadButton button) {
    frame({}, {GamepadEvent{.action = GamepadAction::Pressed, .button = button}});
    frame({}, {GamepadEvent{.action = GamepadAction::Released, .button = button}});
  }

  flecs::entity list;
  flecs::entity slider;
  glm::vec2 start{0.0F};
  std::vector<float> values;
};

TEST_F(AdjustableControlsTest, TabReachesASliderAndTheKeysMoveItWithoutScrolling) {
  makeSlider({.value = 50, .min = 0, .max = 100, .step = 1});
  ui.focus().focus({});
  press(Key::Tab);
  ASSERT_EQ(ui.focus().focused(), slider);
  EXPECT_EQ(after(Key::Right), 51.0F);
  EXPECT_EQ(after(Key::Left), 50.0F);
  EXPECT_EQ(after(Key::PageUp), 60.0F);
  EXPECT_EQ(after(Key::PageDown), 50.0F);
  EXPECT_EQ(after(Key::End), 100.0F);
  EXPECT_EQ(after(Key::Right), 100.0F);  // no further, and no event
  EXPECT_EQ(after(Key::Home), 0.0F);
  EXPECT_EQ(values, (std::vector<float>{51, 50, 60, 50, 100, 0}));
  EXPECT_EQ(offset(), start);
  EXPECT_EQ(ui.focus().focused(), slider);
  // Across it the list around it scrolls.
  EXPECT_EQ(after(Key::Down), 0.0F);
  EXPECT_GT(offset().y, start.y);
}

TEST_F(AdjustableControlsTest, KeysWithModifiersAreShortcuts) {
  makeSlider({.value = 50, .min = 0, .max = 100, .step = 1});
  int reached = 0;
  root.observe<KeyInput>([&reached](KeyInput&) { ++reached; });
  EXPECT_EQ(after(Key::Right, {.alt = true}), 50.0F);
  EXPECT_EQ(after(Key::Right, {.control = true}), 50.0F);
  EXPECT_EQ(after(Key::Right, {.super = true}), 50.0F);
  EXPECT_EQ(reached, 3);
}

TEST_F(AdjustableControlsTest, WithoutStepsAnArrowIsAFiftiethAndAPageATenth) {
  makeSlider({.value = 0.5F});
  EXPECT_FLOAT_EQ(after(Key::Right), 0.52F);
  EXPECT_FLOAT_EQ(after(Key::PageDown), 0.42F);
}

TEST_F(AdjustableControlsTest, FewStepsStillMakeALargerPage) {
  makeSlider({.value = 0, .min = 0, .max = 4, .step = 1});
  EXPECT_EQ(after(Key::PageUp), 2.0F);
}

TEST_F(AdjustableControlsTest, AMaximumOnTheLeftKeepsTheArrowsAsDrawn) {
  makeSlider({.value = 50, .min = 100, .max = 0, .step = 1});
  EXPECT_EQ(after(Key::Right), 49.0F);  // the knob goes right, to 0
  EXPECT_EQ(after(Key::End), 0.0F);
  EXPECT_EQ(after(Key::Home), 100.0F);
}

TEST_F(AdjustableControlsTest, ATurnedSliderGoesByItsAxisAsDrawn) {
  makeSlider({.value = 50, .min = 0, .max = 100, .step = 1}, -glm::half_pi<float>());  // its maximum on top
  EXPECT_EQ(after(Key::Up), 51.0F);
  EXPECT_EQ(after(Key::Down), 50.0F);
  EXPECT_EQ(offset(), start);
  EXPECT_EQ(after(Key::Right), 50.0F);  // the list's
  EXPECT_GT(offset().x, start.x);

  // Upside down, its maximum is on the left; at 30 degrees it still is a horizontal one.
  slider.ensure<Transform2D>().rotation = glm::pi<float>();
  frame();
  EXPECT_EQ(after(Key::Right), 49.0F);
  slider.ensure<Transform2D>().rotation = glm::radians(30.0F);
  frame();
  EXPECT_EQ(after(Key::Right), 50.0F);
  EXPECT_EQ(after(Key::Down), 50.0F);
}

TEST_F(AdjustableControlsTest, EnterSpaceAndAScreenReadersClickLeaveTheValueAlone) {
  makeSlider({.value = 30, .min = 0, .max = 100});
  int clicks = 0;
  root.observe<Click>([&clicks](Click&) { ++clicks; });
  EXPECT_EQ(after(Key::Enter), 30.0F);
  EXPECT_EQ(after(Key::Space), 30.0F);
  const std::vector<AccessActionRequest> click{{.action = AccessAction::Click, .target = slider.id()}};
  EXPECT_TRUE(applyAccessActions(root, click));
  EXPECT_EQ(value(), 30.0F);
  EXPECT_EQ(clicks, 0);
}

TEST_F(AdjustableControlsTest, AGamepadMovesItAlongItsAxisAndTheFocusAcross) {
  makeSlider({.value = 50, .min = 0, .max = 100, .step = 1});
  const flecs::entity below = makeButton(list, "Below");
  list.children([](flecs::entity e) {  // what makes the list scroll: out of the way
    if (e.has<LayoutItem>() && !e.has<Slider>() && !e.has<Button>()) {
      e.set<LayoutItem>({SizeRule::fixed(900), SizeRule::fixed(4)});
    }
  });
  frame();
  int actions = 0;
  root.observe<UserAction>([&actions] { ++actions; });
  pad(GamepadButton::Right);
  EXPECT_EQ(value(), 51.0F);
  EXPECT_EQ(values, (std::vector<float>{51}));
  EXPECT_EQ(actions, 1);  // a step of its own for undo
  pad(GamepadButton::A);
  EXPECT_EQ(value(), 51.0F);
  pad(GamepadButton::Down);
  EXPECT_EQ(value(), 51.0F);
  EXPECT_EQ(ui.focus().focused(), below);
}

TEST_F(AdjustableControlsTest, ArrowKeysThatMoveTheFocusLeaveASliderItsOwn) {
  world.set<FocusNavigation>({.arrowKeys = true});
  const flecs::entity row = spawn(root, LayoutContainer{.direction = LayoutDirection::Row, .gap = 20});
  slider = spawn(row, LayoutItem{SizeRule::fixed(100), SizeRule::fixed(6)}, Slider{.value = 0.5F});
  makeButton(row, "Beside");
  const flecs::entity below = makeButton(root, "Below");
  frame();
  frame();
  ui.focus().focus(slider);
  EXPECT_FLOAT_EQ(after(Key::Right), 0.52F);
  EXPECT_EQ(ui.focus().focused(), slider);
  EXPECT_FLOAT_EQ(after(Key::End), 1.0F);
  EXPECT_FLOAT_EQ(after(Key::Right), 1.0F);  // at its end too
  EXPECT_EQ(ui.focus().focused(), slider);
  press(Key::Down);
  EXPECT_EQ(ui.focus().focused(), below);
}

TEST_F(AdjustableControlsTest, APressOnKnobOrTrackTakesTheFocusAndTheRingGoesAroundBoth) {
  makeSlider({.value = 50, .min = 0, .max = 100, .knobSize = 14});
  ui.focus().focus({});
  frame();
  click(center(slider));  // the knob
  EXPECT_EQ(ui.focus().focused(), slider);
  ui.focus().focus({});
  frame();
  click(transformPoint(slider.get<WorldTransform2D>().matrix, {20, 3}));  // the track
  EXPECT_EQ(ui.focus().focused(), slider);
  EXPECT_EQ(value(), 20.0F);
  const flecs::entity ring = ui.focus().ring();
  EXPECT_FALSE(ring.has<Hidden>());
  EXPECT_EQ(ring.parent(), slider);
  // 100 x 6, the knob reaching out by 7 at the ends and 4 above and below, and 2 + 2 around it.
  EXPECT_EQ(ring.get<Transform2D>().position, glm::vec2(-11, -8));
  EXPECT_EQ(ring.get<BorderVisual>().size, glm::vec2(122, 22));
  EXPECT_EQ(ring.get<BorderVisual>().cornerRadii, glm::vec4(11));
}

class ColorPartsTest : public plum::testing_support::UiFixture {
 protected:
  void SetUp() override {
    root.set<LayoutContainer>({});
    picker = spawn(root, ColorPicker{.color = {1, 0, 0, 1}, .size = 100});
    picker.observe<ColorChanged>([this](ColorChanged&) { ++changes; });
    frame();
    frame();
  }
  [[nodiscard]] const ColorPicker& options() const { return picker.get<ColorPicker>(); }
  [[nodiscard]] const ColorPickerState& state() const { return picker.get<ColorPickerState>(); }
  void keys(flecs::entity part, const std::vector<Key>& pressed) {
    ui.focus().focus(part);
    for (const Key key : pressed) {
      press(key);
    }
  }

  flecs::entity picker;
  int changes{0};
};

TEST_F(ColorPartsTest, TabGoesThroughTheFieldTheBarsAndTheHexEntry) {
  for (const flecs::entity part : {state().field, state().hueBar, state().alphaBar, state().hex}) {
    press(Key::Tab);
    EXPECT_EQ(ui.focus().focused(), part);
  }
  EXPECT_EQ(changes, 0);
}

TEST_F(ColorPartsTest, KeysMoveThePartsAsADragDoes) {
  keys(state().field, {Key::Left, Key::Left, Key::Down});
  EXPECT_NEAR(state().hsv.y, 0.96F, 1e-5F);
  EXPECT_NEAR(state().hsv.z, 0.98F, 1e-5F);
  EXPECT_EQ(changes, 3);
  keys(state().field, {Key::PageDown, Key::Home});
  EXPECT_NEAR(state().hsv.z, 0.88F, 1e-5F);
  EXPECT_EQ(state().hsv.y, 0.0F);
  keys(state().field, {Key::Left});  // at its edge: nothing changed
  EXPECT_EQ(changes, 5);
  keys(state().hueBar, {Key::Right, Key::PageUp});
  EXPECT_NEAR(state().hsv.x, 0.12F, 1e-5F);
  keys(state().alphaBar, {Key::Home});
  EXPECT_EQ(options().color.a, 0.0F);
  EXPECT_EQ(state().swatch.get<BoxVisual>().color, options().color);
}

TEST_F(ColorPartsTest, ATurnedPickerGoesByWhatIsDrawn) {
  picker.ensure<Transform2D>().rotation = glm::half_pi<float>();  // its left is on top
  frame();
  keys(state().field, {Key::Up});  // towards less saturation
  EXPECT_NEAR(state().hsv.y, 0.98F, 1e-5F);
  keys(state().hueBar, {Key::Down});
  EXPECT_NEAR(state().hsv.x, 0.02F, 1e-5F);
  keys(state().hueBar, {Key::Right});  // across it
  EXPECT_NEAR(state().hsv.x, 0.02F, 1e-5F);
}

TEST_F(ColorPartsTest, ScreenReadersGetThePartsToo) {
  const std::vector<AccessNode> nodes = buildAccessTree(root, 1.0F, state().hueBar);
  const auto named = [&nodes](const char* name) {
    const auto at = std::ranges::find(nodes, name, &AccessNode::name);
    return at != nodes.end() ? describeAccessNode(*at) : std::string{"none"};
  };
  EXPECT_EQ(named("Saturation and brightness"), "Slider \"Saturation and brightness\" = \"100 %, 100 %\" = 100");
  EXPECT_EQ(named("Hue"), "Slider \"Hue\" = 0");
  EXPECT_EQ(named("Opacity"), "Slider \"Opacity\" = 100");
  const std::vector<AccessActionRequest> requests{
      {.action = AccessAction::SetValue, .target = state().hueBar.id(), .number = 180.0},
      {.action = AccessAction::Decrement, .target = state().alphaBar.id()}};
  EXPECT_TRUE(applyAccessActions(root, requests));
  EXPECT_NEAR(state().hsv.x, 0.5F, 1e-5F);
  EXPECT_NEAR(options().color.a, 0.98F, 1e-5F);
  EXPECT_EQ(changes, 2);
}

TEST_F(AdjustableControlsTest, DividersGoByPagesAndToTheEndsAndTurnWithTheirPanes) {
  list = spawn(root, LayoutContainer{}, LayoutItem{SizeRule::fixed(500), SizeRule::fixed(500)},
               ScrollContainer{.horizontal = true, .smooth = false});
  const flecs::entity split = spawn(list, SplitPane{.minPane = 50, .divider = 6},
                                    LayoutItem{SizeRule::fixed(406), SizeRule::fixed(406)});
  spawn(list, LayoutItem{SizeRule::fixed(900), SizeRule::fixed(900)});
  const flecs::entity first = spawn(split, BoxVisual{});
  spawn(split, BoxVisual{});
  int resizes = 0;
  split.observe<SplitResized>([&resizes](SplitResized&) { ++resizes; });
  frame();
  frame();
  press(Key::Tab);
  ASSERT_TRUE(ui.focus().focused().has<SplitDivider>());
  frame();
  start = offset();
  const auto width = [this, first](Key key) {
    press(key);
    frame();
    return first.get<LayoutRect>().size.x;
  };
  EXPECT_NEAR(width(Key::Right), 216.0F, 0.01F);
  EXPECT_NEAR(width(Key::PageDown), 296.0F, 0.01F);
  EXPECT_NEAR(width(Key::PageUp), 216.0F, 0.01F);
  EXPECT_NEAR(width(Key::Home), 50.0F, 0.01F);
  EXPECT_NEAR(width(Key::End), 350.0F, 0.01F);
  EXPECT_EQ(resizes, 5);
  EXPECT_EQ(offset(), start);
  split.ensure<Transform2D>().rotation = glm::half_pi<float>();  // the first pane on top
  frame();
  EXPECT_NEAR(width(Key::Up), 334.0F, 0.01F);
  EXPECT_NEAR(width(Key::Right), 334.0F, 0.01F);  // the list scrolls
  EXPECT_GT(offset().x, start.x);
}

}  // namespace
