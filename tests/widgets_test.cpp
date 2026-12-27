// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <vector>

#include "plum/ecs/animation.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"
#include "mocks.hpp"

namespace {

using plum::BoxVisual;
using plum::LayoutContainer;
using plum::LayoutDirection;
using plum::LayoutItem;
using plum::PointerState;
using plum::SizeRule;
using plum::Transform2D;
using ::testing::_;
using ::testing::NiceMock;

class WidgetsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    plum::registerSceneComponents(world);
    plum::registerInteractionComponents(world);
    plum::registerLayoutComponents(world);
    plum::registerFocusComponents(world);
    plum::registerScrollComponents(world);
    plum::registerWidgetComponents(world);
    root = world.entity().set<Transform2D>({.position = {100, 100}}).set<LayoutContainer>(
        {.direction = LayoutDirection::Column});
    root.set<LayoutItem>({SizeRule::fixed(300), SizeRule::fit()});
    ON_CALL(renderer, drawBox(_)).WillByDefault([this](const plum::Box& box) { boxes.push_back(box); });
  }

  flecs::entity item(flecs::entity parent, LayoutItem rules) {
    return world.entity().child_of(parent).set<Transform2D>({}).set<LayoutItem>(rules);
  }
  void frame(PointerState p = {}, std::vector<plum::InputEvent> events = {}) {
    p.inside = true;
    plum::updateLayout(root, {800, 600}, renderer);
    plum::updateWidgets(world, renderer);
    plum::updateWorldTransforms(root);
    pointer.update(root, p);
    focus.update(root, events, &pointer);
  }
  void press(glm::vec2 at) { frame({.position = at, .primaryDown = true}); }
  void hold(glm::vec2 at) { frame({.position = at, .primaryDown = true}); }
  void release(glm::vec2 at) { frame({.position = at}); }
  glm::vec2 worldCenter(flecs::entity e) {
    return glm::vec2{e.get<plum::WorldTransform2D>().matrix *
                     glm::vec3{e.get<plum::LayoutRect>().size * 0.5F, 1.0F}};
  }

  flecs::world world;
  NiceMock<plum::testing_support::MockRenderer> renderer;
  std::vector<plum::Box> boxes;
  plum::PointerInteraction pointer;
  plum::FocusManager focus;
  flecs::entity root;
};

// --- Visuals ---

TEST_F(WidgetsTest, BorderVisualDrawsAnOutlineInsideTheRect) {
  item(root, {SizeRule::fixed(100), SizeRule::fixed(40)})
      .set<plum::BorderVisual>({.width = 3, .color = {1, 0, 0, 1}});
  frame();
  plum::submitDrawables(root, renderer);
  ASSERT_EQ(boxes.size(), 1U);  // one quad: a transparent box with a border
  EXPECT_EQ(boxes[0].size, glm::vec2(100, 40));
  EXPECT_EQ(boxes[0].color.a, 0.0F);
  EXPECT_EQ(boxes[0].borderWidth, 3.0F);
  EXPECT_EQ(boxes[0].borderColor, glm::vec4(1, 0, 0, 1));
}

TEST_F(WidgetsTest, RoundedBoxesShareTheirCornersWithBorderAndGradient) {
  const flecs::entity both = item(root, {SizeRule::fixed(100), SizeRule::fixed(40)})
                                 .set<BoxVisual>({.color = {0, 0, 1, 1}, .cornerRadii = glm::vec4{8}})
                                 .set<plum::BorderVisual>({.width = 2, .color = {1, 1, 1, 1}});
  frame();
  plum::submitDrawables(root, renderer);
  ASSERT_EQ(boxes.size(), 1U);  // box and border in one quad
  EXPECT_EQ(boxes[0].cornerRadii, glm::vec4(8));
  EXPECT_EQ(boxes[0].color, glm::vec4(0, 0, 1, 1));
  EXPECT_EQ(boxes[0].borderWidth, 2.0F);

  // With a gradient between them they draw apart, all with the box's corners unless
  // given their own.
  both.set<plum::GradientVisual>({});
  both.set<plum::BorderVisual>({.width = 2, .color = {1, 1, 1, 1}, .cornerRadii = glm::vec4{3}});
  boxes.clear();
  plum::submitDrawables(root, renderer);
  ASSERT_EQ(boxes.size(), 3U);
  EXPECT_EQ(boxes[0].borderWidth, 0.0F);
  EXPECT_EQ(boxes[1].cornerRadii, glm::vec4(8));  // gradient
  EXPECT_TRUE(boxes[1].cornerColors.has_value());
  EXPECT_EQ(boxes[2].cornerRadii, glm::vec4(3));  // border
}

TEST_F(WidgetsTest, ShadowsDrawABlurredCopyUnderTheBox) {
  const flecs::entity panel = item(root, {SizeRule::fixed(100), SizeRule::fixed(40)})
                                  .set<BoxVisual>({.color = {1, 1, 1, 1}, .cornerRadii = {8, 8, 0, 0}})
                                  .set<plum::ShadowVisual>({.offset = {2, 5}, .blur = 12, .spread = 3})
                                  .add<plum::Interactive>();
  frame();
  plum::submitDrawables(root, renderer);
  ASSERT_EQ(boxes.size(), 2U);
  const plum::Box& shadow = boxes[0];  // first: under the box
  EXPECT_EQ(shadow.blur, 12.0F);
  EXPECT_EQ(shadow.center, glm::vec2(50 + 2, 20 + 5));
  EXPECT_EQ(shadow.size, glm::vec2(106, 46));                    // spread on every side
  EXPECT_EQ(shadow.cornerRadii, glm::vec4(11, 11, 0, 0));        // rounded corners grow, square stay
  EXPECT_EQ(shadow.color, plum::themeOf(world)[plum::ThemeColor::Shadow]);
  EXPECT_EQ(boxes[1].blur, 0.0F);
  // The shadow takes no presses: just outside the box (inside the shadow) picks nothing.
  const glm::vec2 below = worldCenter(panel) + glm::vec2{0, 22};
  EXPECT_FALSE(plum::pick(root, below).is_valid());

  // A window from makeWindow and a dropdown's popup have one.
  EXPECT_TRUE(plum::makeWindow(root).has<plum::ShadowVisual>());
  EXPECT_FALSE(plum::makeWindow(root, {.shadow = false}).has<plum::ShadowVisual>());
}

TEST_F(WidgetsTest, PicksLeaveTheCutOffCornersOut) {
  const flecs::entity button = item(root, {SizeRule::fixed(100), SizeRule::fixed(40)})
                                   .set<BoxVisual>({.cornerRadii = glm::vec4{20}})
                                   .add<plum::Interactive>();
  frame();
  const glm::vec2 topLeft = worldCenter(button) - glm::vec2{50, 20};
  EXPECT_EQ(plum::pick(root, topLeft + glm::vec2{50, 1}), button);   // top edge, middle
  EXPECT_EQ(plum::pick(root, topLeft + glm::vec2{20, 20}), button);  // arc center
  EXPECT_FALSE(plum::pick(root, topLeft + glm::vec2{2, 2}).is_valid());   // outside the arc
  EXPECT_FALSE(plum::pick(root, topLeft + glm::vec2{97, 37}).is_valid());
}

TEST_F(WidgetsTest, ThemedRadiiComeFromTheThemeAndFollowItsChanges) {
  const flecs::entity panel = item(root, {SizeRule::fixed(100), SizeRule::fixed(40)})
                                  .set<BoxVisual>({.color = {1, 1, 1, 1}, .cornerRadii = glm::vec4{2}})  // replaced
                                  .set<plum::GradientVisual>({})
                                  .set<plum::Themed>({.radius = plum::ThemeRadius::Window})
                                  .add<plum::Interactive>();
  const flecs::entity pill = item(root, {SizeRule::fixed(100), SizeRule::fixed(20)})
                                 .set<BoxVisual>({.color = {1, 1, 1, 1}})
                                 .set<plum::Themed>({.radius = plum::ThemeRadius::Round});
  frame();
  plum::submitDrawables(root, renderer);
  const plum::Theme& theme = plum::themeOf(world);
  ASSERT_EQ(boxes.size(), 3U);
  EXPECT_EQ(boxes[0].cornerRadii, glm::vec4(theme.windowRadius));  // box
  EXPECT_EQ(boxes[1].cornerRadii, glm::vec4(theme.windowRadius));  // its gradient
  EXPECT_EQ(plum::fitCornerRadii(boxes[2].size, boxes[2].cornerRadii), glm::vec4(10));  // a pill: half its height
  EXPECT_EQ(plum::cornerRadiiOf(pill), glm::vec4(theme.radius(plum::ThemeRadius::Round)));

  // A theme with other radii restyles at once; picking follows it.
  plum::Theme square = plum::Theme::dark();
  square.windowRadius = 0.0F;
  world.set<plum::Theme>(square);
  boxes.clear();
  plum::submitDrawables(root, renderer);
  EXPECT_EQ(boxes[0].cornerRadii, glm::vec4(0));
  const glm::vec2 corner = worldCenter(panel) - glm::vec2{49, 19};
  EXPECT_EQ(plum::pick(root, corner), panel);
  plum::Theme round = plum::Theme::dark();
  round.windowRadius = 20.0F;
  world.set<plum::Theme>(round);
  EXPECT_FALSE(plum::pick(root, corner).is_valid());
}

TEST_F(WidgetsTest, WidgetPartsTakeTheThemesRadii) {
  const flecs::entity slider = item(root, {SizeRule::fixed(100), SizeRule::fixed(6)}).set<plum::Slider>({});
  const flecs::entity panel = item(root, {SizeRule::fixed(200), SizeRule::fixed(80)})
                                  .set<BoxVisual>({})
                                  .set<plum::Themed>({.radius = plum::ThemeRadius::Window});
  const flecs::entity grip = world.entity().child_of(panel).set<plum::ResizeHandle>({});
  frame();
  frame();
  EXPECT_EQ(slider.get<plum::Themed>().radius, plum::ThemeRadius::Round);  // a pill track
  flecs::entity knob;
  slider.children([&](flecs::entity c) { knob = c.has<plum::SliderKnob>() ? c : knob; });
  ASSERT_TRUE(knob.is_valid());
  EXPECT_EQ(knob.get<plum::Themed>().radius, plum::ThemeRadius::Round);  // a circle
  // The grip rounds only the corner it shares with the window, like the window.
  EXPECT_EQ(grip.get<BoxVisual>().cornerRadii, glm::vec4(0, 0, plum::themeOf(world).windowRadius, 0));
}

TEST_F(WidgetsTest, TheFocusRingRoundsAroundRoundedCorners) {
  const flecs::entity button = item(root, {SizeRule::fixed(100), SizeRule::fixed(40)})
                                   .set<BoxVisual>({.cornerRadii = {6, 0, 6, 100}})
                                   .add<plum::Focusable>();
  frame({}, {plum::KeyEvent{plum::Key::Tab, plum::KeyAction::Press, {}}});
  ASSERT_TRUE(button.has<plum::Focused>());
  const plum::FocusRingStyle style{};
  const float out = style.gap + style.width;
  const plum::BorderVisual ring = focus.ring().get<plum::BorderVisual>();
  ASSERT_TRUE(ring.cornerRadii.has_value());
  // The 100 px corner shrinks to fit 40 px first (6 + 100 > 40 on the left: factor 40/106).
  const float fit = 40.0F / 106.0F;
  EXPECT_NEAR(ring.cornerRadii->x, (6.0F * fit) + out, 1e-4F);
  EXPECT_EQ(ring.cornerRadii->y, 0.0F);  // square corners stay square
  EXPECT_NEAR(ring.cornerRadii->w, (100.0F * fit) + out, 1e-4F);
}

TEST_F(WidgetsTest, InteractiveColorsFollowTheState) {
  const plum::InteractiveColors colors = plum::InteractiveColors::fromBase({0.2F, 0.4F, 0.6F, 1.0F});
  const flecs::entity button = item(root, {SizeRule::fixed(100), SizeRule::fixed(40)})
                                   .set<BoxVisual>({.color = {1, 0, 0, 1}})  // ignored
                                   .set<plum::InteractiveColors>(colors)
                                   .add<plum::Interactive>();
  frame();
  auto drawn = [&] {
    boxes.clear();
    plum::submitDrawables(root, renderer);
    return boxes.at(0).color;
  };
  EXPECT_EQ(drawn(), colors.normal);
  frame({.position = worldCenter(button)});
  EXPECT_EQ(drawn(), colors.hovered);
  press(worldCenter(button));
  EXPECT_EQ(drawn(), colors.pressed);
  release(worldCenter(button));
  EXPECT_LT(colors.dragging.a, 1.0F);
}

// --- Theme ---

TEST_F(WidgetsTest, ThemedEntitiesTakeTheirColorsFromTheTheme) {
  const flecs::entity panel = item(root, {SizeRule::fixed(100), SizeRule::fixed(40)})
                                  .set<BoxVisual>({.color = {1, 0, 0, 1}})  // replaced by the role
                                  .set<plum::BorderVisual>({.width = 1})
                                  .set<plum::Themed>({.box = plum::ThemeColor::Window,
                                                        .border = plum::ThemeColor::Border});
  frame();
  plum::submitDrawables(root, renderer);
  ASSERT_EQ(boxes.size(), 1U);  // the box with its border
  const plum::Theme dark = plum::Theme::dark();
  EXPECT_EQ(boxes[0].color, dark[plum::ThemeColor::Window]);
  EXPECT_EQ(boxes[0].borderColor, dark[plum::ThemeColor::Border]);
  // Switching the theme restyles at once.
  world.set<plum::Theme>(plum::Theme::light());
  boxes.clear();
  plum::submitDrawables(root, renderer);
  EXPECT_EQ(boxes[0].color, plum::Theme::light()[plum::ThemeColor::Window]);
  (void)panel;
}

TEST_F(WidgetsTest, StateFromTakesTheStateOfAnotherEntity) {
  const plum::InteractiveColors colors = plum::InteractiveColors::fromBase({0.2F, 0.4F, 0.6F, 1.0F});
  const flecs::entity row = item(root, {SizeRule::fixed(100), SizeRule::fixed(40)}).add<plum::Interactive>();
  const flecs::entity part = world.entity()
                                 .child_of(row)
                                 .add<plum::Floating>()
                                 .set<BoxVisual>({.size = {10, 10}})
                                 .set<plum::InteractiveColors>(colors)
                                 .set<plum::StateFrom>({row});
  frame();
  auto drawn = [&] {
    boxes.clear();
    plum::submitDrawables(root, renderer);
    return boxes.at(0).color;
  };
  EXPECT_EQ(drawn(), colors.normal);
  // Hovering the row (away from the part) lights the part.
  const glm::vec2 corner = glm::vec2{row.get<plum::WorldTransform2D>().matrix * glm::vec3{90, 30, 1}};
  frame({.position = corner});
  EXPECT_FALSE(part.has<plum::Hovered>());
  EXPECT_EQ(drawn(), colors.hovered);
  press(corner);
  EXPECT_EQ(drawn(), colors.pressed);
  release(corner);
  EXPECT_EQ(drawn(), colors.hovered);  // the row is still hovered
  // No source, or a deleted one: the part's own state (not hovered).
  part.set<plum::StateFrom>({});
  EXPECT_EQ(drawn(), colors.normal);
  const flecs::entity gone = world.entity();
  part.set<plum::StateFrom>({gone});
  gone.destruct();
  EXPECT_EQ(drawn(), colors.normal);
}

TEST_F(WidgetsTest, ChoiceIndicatorsFollowTheirRowsState) {
  const flecs::entity box = world.entity().child_of(root).set<plum::Checkbox>({.label = "Sound"});
  const flecs::entity toggle = world.entity().child_of(root).set<plum::ToggleSwitch>({.label = "Vsync"});
  const flecs::entity group = world.entity().child_of(root).set<plum::RadioGroup>({.options = {"A"}});
  frame();
  frame();
  auto indicator = [](flecs::entity row) {
    flecs::entity found;
    row.children([&](flecs::entity c) { found = !found.is_valid() && plum::isLayoutItem(c) ? c : found; });
    return found;
  };
  flecs::entity radioRow;
  group.children([&](flecs::entity c) { radioRow = c.has<plum::RadioOption>() ? c : radioRow; });
  for (const flecs::entity row : {box, toggle, radioRow}) {
    const flecs::entity part = indicator(row);
    ASSERT_TRUE(part.has<plum::StateFrom>());
    EXPECT_EQ(part.get<plum::StateFrom>().source, row);
    EXPECT_TRUE(part.get<plum::Themed>().interactive);
  }
}

TEST_F(WidgetsTest, InteractiveThemedBoxesFollowTheState) {
  const flecs::entity button = item(root, {SizeRule::fixed(100), SizeRule::fixed(40)})
                                   .set<BoxVisual>({})
                                   .set<plum::Themed>({.box = plum::ThemeColor::Raised, .interactive = true})
                                   .add<plum::Interactive>();
  frame();
  frame({.position = worldCenter(button)});
  plum::submitDrawables(root, renderer);
  const plum::Theme& theme = plum::themeOf(world);
  EXPECT_EQ(boxes.at(0).color,
            plum::InteractiveColors::fromBase(theme[plum::ThemeColor::Raised]).hovered);
}

TEST_F(WidgetsTest, WidgetsUseTheThemeUnlessGivenColors) {
  const flecs::entity themedSlider = item(root, {SizeRule::fixed(100), SizeRule::fixed(6)}).set<plum::Slider>({});
  const flecs::entity redSlider = item(root, {SizeRule::fixed(100), SizeRule::fixed(6)})
                                      .set<plum::Slider>({.knobColor = glm::vec4{1, 0, 0, 1}});
  frame();
  auto knobOf = [](flecs::entity slider) {
    flecs::entity knob;
    slider.children([&](flecs::entity e) { knob = e.has<plum::SliderKnob>() ? e : knob; });
    return knob;
  };
  EXPECT_EQ(knobOf(themedSlider).get<plum::Themed>().box, plum::ThemeColor::Accent);
  EXPECT_FALSE(knobOf(redSlider).get<plum::Themed>().box.has_value());
  EXPECT_EQ(knobOf(redSlider).get<plum::InteractiveColors>().normal, glm::vec4(1, 0, 0, 1));
  EXPECT_EQ(themedSlider.get<plum::Themed>().box, plum::ThemeColor::Field);  // the track
}

TEST_F(WidgetsTest, TheFocusRingUsesTheThemeFocusColor) {
  item(root, {SizeRule::fixed(100), SizeRule::fixed(40)}).add<plum::Focusable>();
  plum::Theme custom = plum::Theme::dark();
  custom.set(plum::ThemeColor::Focus, {0, 1, 0, 1});
  world.set<plum::Theme>(custom);
  frame({}, {plum::KeyEvent{plum::Key::Tab, plum::KeyAction::Press, {}}});
  EXPECT_EQ(focus.ring().get<plum::BorderVisual>().color, glm::vec4(0, 1, 0, 1));
}

// --- Windows stay in view ---

TEST_F(WidgetsTest, WindowsAreShiftedBackIntoTheViewport) {
  ON_CALL(renderer, viewportSize()).WillByDefault(::testing::Return(glm::vec2{800, 600}));
  const flecs::entity window = world.entity()
                                   .set<Transform2D>({.position = {700, 550}})
                                   .set<BoxVisual>({.size = {200, 100}, .pivot = {0, 0}})
                                   .set<plum::StackingContext>({});
  frame();
  EXPECT_EQ(window.get<Transform2D>().position, glm::vec2(600, 500));  // right and bottom edges in
  window.ensure<Transform2D>().position = {-50, -20};
  frame();
  EXPECT_EQ(window.get<Transform2D>().position, glm::vec2(0, 0));
  window.ensure<plum::StackingContext>().keepInView = false;
  window.ensure<Transform2D>().position = {-50, -20};
  frame();
  EXPECT_EQ(window.get<Transform2D>().position, glm::vec2(-50, -20));
}

// A window a container places stays where layout puts it, even past the viewport's edge:
// shifting it would be undone by the next layout (and a reused layout would be stale).
TEST_F(WidgetsTest, AWindowAContainerPlacesIsNotShiftedIntoView) {
  item(root, {SizeRule::fixed(300), SizeRule::fixed(450)});
  const flecs::entity window = item(root, {SizeRule::fixed(200), SizeRule::fixed(200)}).set<plum::StackingContext>({});
  frame();
  frame();
  EXPECT_EQ(window.get<Transform2D>().position, glm::vec2(0, 450));  // its bottom at 750 > 600
}

// --- Focus ring ---

TEST_F(WidgetsTest, TheFocusRingIsAnEntityAroundTheFocusedOne) {
  const flecs::entity a = item(root, {SizeRule::fixed(100), SizeRule::fixed(40)}).add<plum::Focusable>();
  const flecs::entity b = item(root, {SizeRule::fixed(100), SizeRule::fixed(40)}).add<plum::Focusable>();
  frame();
  ASSERT_TRUE(focus.ring().is_valid());
  EXPECT_TRUE(focus.ring().has<plum::Hidden>());  // nothing focused
  frame({}, {plum::KeyEvent{plum::Key::Tab, plum::KeyAction::Press, {}}});
  EXPECT_EQ(focus.ring().parent(), a);
  EXPECT_FALSE(focus.ring().has<plum::Hidden>());
  // 2 px gap + 2 px width around the 100 x 40 rect, above the entity.
  EXPECT_EQ(focus.ring().get<Transform2D>().position, glm::vec2(-4, -4));
  EXPECT_EQ(focus.ring().get<plum::BorderVisual>().size, glm::vec2(108, 48));
  EXPECT_EQ(focus.ring().get<plum::DrawOrder>().z, 100.0F);
  frame({}, {plum::KeyEvent{plum::Key::Tab, plum::KeyAction::Press, {}}});
  EXPECT_EQ(focus.ring().parent(), b);
  // Its world transform is current in the same frame (drawn where b is).
  EXPECT_EQ(glm::vec2(focus.ring().get<plum::WorldTransform2D>().matrix[2]),
            glm::vec2(b.get<plum::WorldTransform2D>().matrix[2]) - glm::vec2(4));
  // Deleting the focused entity deletes the ring with it; a new one comes next frame.
  b.destruct();
  frame();
  EXPECT_TRUE(focus.ring().is_alive());
  EXPECT_TRUE(focus.ring().has<plum::Hidden>());
}

TEST_F(WidgetsTest, TheFocusRingStyleComesFromTheWorld) {
  item(root, {SizeRule::fixed(100), SizeRule::fixed(40)}).add<plum::Focusable>();
  world.set<plum::FocusRingStyle>({.gap = 1, .width = 3, .color = glm::vec4{1, 0, 0, 1}});
  frame({}, {plum::KeyEvent{plum::Key::Tab, plum::KeyAction::Press, {}}});
  EXPECT_EQ(focus.ring().get<plum::BorderVisual>().width, 3.0F);
  EXPECT_EQ(focus.ring().get<Transform2D>().position, glm::vec2(-4, -4));
  world.set<plum::FocusRingStyle>({.enabled = false});
  frame();
  EXPECT_TRUE(focus.ring().has<plum::Hidden>());
}

TEST_F(WidgetsTest, TheFocusRingIsClippedByScrollContainersLikeItsEntity) {
  const flecs::entity list = item(root, {SizeRule::grow(), SizeRule::fixed(50)})
                                 .set<LayoutContainer>({.direction = LayoutDirection::Column})
                                 .set<plum::ScrollContainer>({});
  item(list, {SizeRule::fixed(100), SizeRule::fixed(40)}).add<plum::Focusable>();
  frame({}, {plum::KeyEvent{plum::Key::Tab, plum::KeyAction::Press, {}}});
  frame();
  boxes.clear();
  plum::submitDrawables(root, renderer);
  int rings = 0;
  for (const plum::Box& box : boxes) {
    if (box.z == 100.0F) {
      ++rings;
      ASSERT_TRUE(box.clip.has_value());  // inside the list's clip
    }
  }
  EXPECT_EQ(rings, 1);
}

// --- Dragged subtrees draw above their siblings ---

TEST_F(WidgetsTest, ADraggedSubtreeDrawsAboveItsSiblings) {
  const flecs::entity row = item(root, {SizeRule::fixed(100), SizeRule::fixed(40)})
                                .set<BoxVisual>({.color = {1, 1, 1, 1}})
                                .set<plum::Draggable>({});
  item(row, {}).set<BoxVisual>({.size = {5, 5}, .color = {1, 1, 1, 1}});  // child, not laid out
  frame();
  const glm::vec2 at = worldCenter(row);
  press(at);
  hold(at + glm::vec2{0, 30});
  ASSERT_TRUE(row.has<plum::BeingDragged>());
  boxes.clear();
  plum::submitDrawables(root, renderer);
  ASSERT_EQ(boxes.size(), 2U);
  EXPECT_GE(boxes[0].z, 2000.0F);  // the row
  EXPECT_GE(boxes[1].z, 2000.0F);  // and its child, without touching their DrawOrder
  release(at + glm::vec2{0, 30});
}

// --- ReorderableChildren ---

TEST_F(WidgetsTest, ReorderableChildrenMoveOnDrop) {
  const flecs::entity list = item(root, {SizeRule::grow(), SizeRule::fit()})
                                 .set<LayoutContainer>({.direction = LayoutDirection::Column})
                                 .set<plum::ReorderableChildren>({});
  std::vector<flecs::entity> rows;
  for (int i = 0; i < 3; ++i) {
    rows.push_back(item(list, {SizeRule::grow(), SizeRule::fixed(20)}).set<BoxVisual>({}));
  }
  flecs::entity moved;
  list.observe<plum::Reordered>([&](plum::Reordered& r) { moved = r.moved; });
  frame();
  EXPECT_TRUE(rows[0].has<plum::Draggable>());
  const glm::vec2 from = worldCenter(rows[0]);
  const glm::vec2 to = worldCenter(rows[2]) + glm::vec2{0, 6};  // lower half of the last row
  press(from);
  hold(to);
  release(to);
  frame();
  std::vector<flecs::entity> order;
  list.children([&](flecs::entity e) {
    if (e.has<LayoutItem>()) {  // entity.observe() adds the observer as a child too
      order.push_back(e);
    }
  });
  EXPECT_EQ(order, (std::vector<flecs::entity>{rows[1], rows[2], rows[0]}));
  EXPECT_EQ(moved, rows[0]);
  // Children added later are set up too.
  const flecs::entity late = item(list, {SizeRule::grow(), SizeRule::fixed(20)});
  frame();
  EXPECT_TRUE(late.has<plum::Draggable>());
}

// --- ResizeHandle ---

TEST_F(WidgetsTest, ResizeHandleSetsTheWidthWithinItsLimits) {
  item(root, {SizeRule::fixed(120), SizeRule::fixed(20)});  // content needs 120 px
  const flecs::entity handle =
      world.entity().child_of(root).set<Transform2D>({}).set<plum::ResizeHandle>({.max = {400, 0}});
  frame();
  const glm::vec2 size = root.get<plum::LayoutRect>().size;
  EXPECT_EQ(handle.get<Transform2D>().position, size - 12.0F);  // at the corner
  const glm::vec2 grip = glm::vec2{100, 100} + size - 6.0F;
  press(grip);
  hold(grip + glm::vec2{50, 0});
  frame({.position = grip + glm::vec2{50, 0}, .primaryDown = true});
  EXPECT_EQ(root.get<plum::LayoutRect>().size.x, 350.0F);
  hold(grip + glm::vec2{500, 0});
  frame({.position = grip + glm::vec2{500, 0}, .primaryDown = true});
  EXPECT_EQ(root.get<plum::LayoutRect>().size.x, 400.0F);  // max
  hold(grip - glm::vec2{500, 0});
  frame({.position = grip - glm::vec2{500, 0}, .primaryDown = true});
  EXPECT_EQ(root.get<plum::LayoutRect>().size.x, 120.0F);  // the content minimum
  release(grip);
}

// --- Building blocks ---

TEST_F(WidgetsTest, MakeLabelUsesTheThemeSizeAndRole) {
  const flecs::entity label = plum::makeLabel(root, "Hello");
  EXPECT_EQ(label.parent(), root);
  EXPECT_EQ(label.get<plum::TextVisual>().size, plum::themeOf(world).textSize);
  EXPECT_EQ(label.get<plum::Themed>().text, plum::ThemeColor::Text);
  EXPECT_TRUE(plum::isLayoutItem(label));
  const flecs::entity dim = plum::makeLabel(root, "small", 11.0F, plum::ThemeColor::TextDim);
  EXPECT_EQ(dim.get<plum::TextVisual>().size, 11.0F);
  EXPECT_EQ(dim.get<plum::Themed>().text, plum::ThemeColor::TextDim);
}

TEST_F(WidgetsTest, MakeButtonCentersItsLabelInAWideButton) {
  const flecs::entity column = plum::spawn(root, LayoutContainer{.align = plum::LayoutAlign::Stretch},
                                           LayoutItem{SizeRule::fixed(300), SizeRule::fit()});
  const flecs::entity button = plum::makeButton(column, "OK", {.padding = {30, 5, 10, 5}});
  const flecs::entity row =
      plum::makeButton(column, "file.txt", {.padding = {30, 5, 10, 5}, .justify = plum::LayoutJustify::Start});
  frame();
  const flecs::entity label = button.get<plum::Button>().label;
  EXPECT_EQ(button.get<plum::LayoutRect>().size.x, 300.0F);
  EXPECT_NEAR(label.get<Transform2D>().position.x + (label.get<plum::LayoutRect>().size.x * 0.5F), 160.0F, 1.0F)
      << "the middle between the paddings";
  EXPECT_EQ(row.get<plum::Button>().label.get<Transform2D>().position.x, 30.0F);
}

TEST_F(WidgetsTest, MakeButtonClicksAndStylesItsLabel) {
  const flecs::entity ok = plum::makeButton(root, "OK", {.role = plum::ThemeColor::Accent, .textSize = 16.0F});
  const flecs::entity cancel = plum::makeButton(root, "Cancel");
  const flecs::entity icon = plum::makeButton(root, "", {.role = plum::ThemeColor::Danger,
                                                           .padding = glm::vec4{0.0F},
                                                           .radius = plum::ThemeRadius::Round});
  icon.set<LayoutItem>({SizeRule::fixed(22), SizeRule::fixed(22)});
  int clicks = 0;
  ok.observe<plum::Click>([&](plum::Click&) { ++clicks; });
  frame();
  const flecs::entity okLabel = ok.get<plum::Button>().label;
  EXPECT_EQ(okLabel.get<plum::TextVisual>().text, "OK");
  EXPECT_EQ(okLabel.get<plum::TextVisual>().size, 16.0F);
  EXPECT_EQ(okLabel.get<plum::Themed>().text, plum::ThemeColor::TextOnAccent);
  EXPECT_EQ(cancel.get<plum::Button>().label.get<plum::Themed>().text, plum::ThemeColor::Text);
  EXPECT_FALSE(icon.get<plum::Button>().label.is_valid());
  EXPECT_EQ(icon.get<plum::LayoutRect>().size, glm::vec2(22, 22));
  const plum::Themed& themed = ok.get<plum::Themed>();
  EXPECT_EQ(themed.box, plum::ThemeColor::Accent);
  EXPECT_TRUE(themed.interactive);
  EXPECT_EQ(themed.radius, plum::ThemeRadius::Control);
  EXPECT_TRUE(ok.has<plum::Focusable>());
  // The label sits inside the padding.
  EXPECT_EQ(okLabel.get<Transform2D>().position, glm::vec2(14, 6));
  press(worldCenter(ok));
  release(worldCenter(ok));
  EXPECT_EQ(clicks, 1);
}

TEST_F(WidgetsTest, MakeWindowIsAWindowWithTitleBorderAndDrag) {
  const flecs::entity window =
      plum::makeWindow(root, {.position = {40, 30}, .width = SizeRule::fixed(200), .padding = {10, 8, 10, 10},
                                .gap = 6, .layer = 3, .title = "Settings", .border = true});
  const flecs::entity body = world.entity().child_of(window).set<BoxVisual>({.size = {50, 40}});
  body.set<LayoutItem>({SizeRule::fit(), SizeRule::fixed(40)});
  plum::updateLayout(window, {0, 0}, renderer);
  EXPECT_TRUE(window.has<plum::StackingContext>());
  EXPECT_TRUE(window.has<plum::Draggable>());
  EXPECT_EQ(window.get<plum::DrawOrder>().layer, 3);
  EXPECT_EQ(window.get<plum::Themed>().border, plum::ThemeColor::Border);
  EXPECT_EQ(window.get<plum::BorderVisual>().width, 1.0F);
  flecs::entity title;
  window.children([&](flecs::entity c) { title = title.is_valid() ? title : c; });  // the first child
  EXPECT_EQ(title.get<plum::TextVisual>().text, "Settings");
  EXPECT_EQ(title.get<plum::TextVisual>().size, plum::themeOf(world).smallTextSize);
  EXPECT_EQ(window.get<plum::LayoutRect>().size.x, 200.0F);
  EXPECT_EQ(body.get<plum::LayoutRect>().size.x, 180.0F);  // stretched inside the padding
  EXPECT_GT(body.get<Transform2D>().position.y, 8.0F);       // below the title

  const flecs::entity plain = plum::makeWindow(root, {.draggable = false});
  EXPECT_FALSE(plain.has<plum::Draggable>());
  EXPECT_FALSE(plain.has<plum::BorderVisual>());
}

// --- Choices: checkbox, toggle switch, radio group ---

TEST_F(WidgetsTest, CheckboxTogglesByClickAndKeyAndFollowsCode) {
  const flecs::entity box = world.entity().child_of(root).set<plum::Checkbox>({.label = "Sound"});
  std::vector<bool> toggled;
  box.observe<plum::Toggled>([&](plum::Toggled& t) { toggled.push_back(t.on); });
  frame();
  frame();  // parts are laid out from the next frame
  std::vector<flecs::entity> children;
  box.children([&](flecs::entity c) {
    if (plum::isLayoutItem(c)) {  // not the observers flecs keeps as children
      children.push_back(c);
    }
  });
  ASSERT_GE(children.size(), 2U);
  const flecs::entity indicator = children[0];
  const flecs::entity label = children[1];
  EXPECT_EQ(label.get<plum::TextVisual>().text, "Sound");
  flecs::entity mark;
  indicator.children([&](flecs::entity c) { mark = c.has<plum::TextVisual>() ? c : mark; });
  ASSERT_TRUE(mark.is_valid());
  EXPECT_TRUE(mark.has<plum::Hidden>());
  EXPECT_EQ(indicator.get<plum::Themed>().box, plum::ThemeColor::Field);

  press(worldCenter(box));
  release(worldCenter(box));
  frame();
  EXPECT_TRUE(box.get<plum::Checkbox>().checked);
  EXPECT_FALSE(mark.has<plum::Hidden>());
  EXPECT_EQ(indicator.get<plum::Themed>().box, plum::ThemeColor::Accent);
  // Keyboard: focused, Space toggles back.
  focus.focus(box);
  frame({}, {plum::KeyEvent{plum::Key::Space, plum::KeyAction::Press, {}}});
  frame();
  EXPECT_FALSE(box.get<plum::Checkbox>().checked);
  EXPECT_EQ(toggled, (std::vector<bool>{true, false}));
  // From code: no event, the parts follow.
  box.ensure<plum::Checkbox>() = {.checked = true, .label = "Music"};
  frame();
  EXPECT_FALSE(mark.has<plum::Hidden>());
  EXPECT_EQ(label.get<plum::TextVisual>().text, "Music");
  EXPECT_EQ(toggled.size(), 2U);
}

TEST_F(WidgetsTest, ToggleSwitchMovesItsKnob) {
  const flecs::entity toggle = world.entity().child_of(root).set<plum::ToggleSwitch>({.label = "Wi-Fi"});
  bool last = false;
  toggle.observe<plum::Toggled>([&](plum::Toggled& t) { last = t.on; });
  frame();
  frame();
  flecs::entity track;
  toggle.children([&](flecs::entity c) { track = !track.is_valid() && plum::isLayoutItem(c) ? c : track; });
  flecs::entity knob;
  track.children([&](flecs::entity c) { knob = c.has<BoxVisual>() ? c : knob; });
  ASSERT_TRUE(knob.has<plum::Floating>());
  EXPECT_EQ(knob.get<Transform2D>().position.x, 2.0F);
  EXPECT_EQ(track.get<plum::Themed>().radius, plum::ThemeRadius::Round);
  press(worldCenter(toggle));
  release(worldCenter(toggle));
  frame();
  EXPECT_TRUE(last);
  const float width = track.get<plum::LayoutRect>().size.x;
  EXPECT_EQ(knob.get<Transform2D>().position.x, width - knob.get<BoxVisual>().size.x - 2.0F);
  EXPECT_EQ(track.get<plum::Themed>().box, plum::ThemeColor::Accent);
}

TEST_F(WidgetsTest, ToggleSwitchKnobSlidesOnTheAnimationClock) {
  plum::registerAnimationComponents(world);
  const flecs::entity toggle = world.entity().child_of(root).set<plum::ToggleSwitch>({.label = "Wi-Fi"});
  auto at = [&](float seconds) {
    plum::updateAnimations(world, seconds);
    frame();
  };
  at(0.0F);
  at(0.5F);
  flecs::entity track;
  toggle.children([&](flecs::entity c) { track = !track.is_valid() && plum::isLayoutItem(c) ? c : track; });
  flecs::entity knob;
  track.children([&](flecs::entity c) { knob = c.has<BoxVisual>() ? c : knob; });
  const float off = 2.0F;
  const float on = track.get<plum::LayoutRect>().size.x - knob.get<BoxVisual>().size.x - 2.0F;
  EXPECT_EQ(knob.get<Transform2D>().position.x, off);
  // The track's color: a role at rest, between the two while the knob slides.
  const plum::Theme& theme = plum::themeOf(world);
  const auto trackColor = [&] { return track.get<plum::InteractiveColors>().normal; };
  EXPECT_EQ(track.get<plum::Themed>().box, plum::ThemeColor::Border);
  (void)plum::takeFrameDemand(world);
  toggle.ensure<plum::ToggleSwitch>().on = true;
  at(1.0F);  // the change shows from here
  EXPECT_EQ(knob.get<Transform2D>().position.x, off);
  EXPECT_FALSE(track.get<plum::Themed>().box);
  EXPECT_EQ(trackColor(), theme[plum::ThemeColor::Border]);
  at(1.075F);  // half way in time, and by smoothstep half way in place
  EXPECT_NEAR(trackColor().r, (theme[plum::ThemeColor::Border].r + theme[plum::ThemeColor::Accent].r) / 2.0F, 0.01F);
  EXPECT_NEAR(knob.get<Transform2D>().position.x, (off + on) / 2.0F, 0.01F);
  EXPECT_EQ(plum::takeFrameDemand(world), 0.0F) << "a sliding knob asks for the next frame";
  at(1.1F);
  const float later = knob.get<Transform2D>().position.x;
  EXPECT_GT(later, (off + on) / 2.0F);
  EXPECT_LT(later, on);
  (void)plum::takeFrameDemand(world);
  at(1.2F);
  EXPECT_EQ(knob.get<Transform2D>().position.x, on);
  EXPECT_TRUE(std::isinf(plum::takeFrameDemand(world))) << "at rest it asks for nothing";
  EXPECT_EQ(track.get<plum::Themed>().box, plum::ThemeColor::Accent) << "follows the theme again";
  EXPECT_FALSE(track.has<plum::InteractiveColors>());
  // Back while sliding: it turns around where it is.
  toggle.ensure<plum::ToggleSwitch>().on = false;
  at(1.25F);
  at(1.3F);
  const float back = knob.get<Transform2D>().position.x;
  EXPECT_LT(back, on);
  EXPECT_GT(back, off);
  at(2.0F);
  EXPECT_EQ(knob.get<Transform2D>().position.x, off);
}

TEST_F(WidgetsTest, RadioGroupChoosesOneAndRebuildsWithItsOptions) {
  const flecs::entity group =
      world.entity().child_of(root).set<plum::RadioGroup>({.options = {"Low", "High"}, .selected = 0});
  std::vector<int> chosen;
  group.observe<plum::SelectionChanged>([&](plum::SelectionChanged& c) { chosen.push_back(c.index); });
  frame();
  frame();
  auto rows = [&] {
    std::vector<flecs::entity> found;
    group.children([&](flecs::entity c) {
      if (c.has<plum::RadioOption>()) {
        found.push_back(c);
      }
    });
    return found;
  };
  auto dotShown = [](flecs::entity row) {
    flecs::entity circle;
    row.children([&](flecs::entity c) { circle = !circle.is_valid() && c.has<BoxVisual>() ? c : circle; });
    flecs::entity dot;
    circle.children([&](flecs::entity c) { dot = c.has<BoxVisual>() ? c : dot; });
    return !dot.has<plum::Hidden>();
  };
  ASSERT_EQ(rows().size(), 2U);
  EXPECT_TRUE(dotShown(rows()[0]));
  EXPECT_FALSE(dotShown(rows()[1]));
  EXPECT_TRUE(rows()[1].has<plum::Focusable>());
  press(worldCenter(rows()[1]));
  release(worldCenter(rows()[1]));
  frame();
  EXPECT_EQ(chosen, (std::vector<int>{1}));
  EXPECT_EQ(group.get<plum::RadioGroup>().selected, 1);
  EXPECT_FALSE(dotShown(rows()[0]));
  EXPECT_TRUE(dotShown(rows()[1]));
  // New options rebuild the rows.
  group.ensure<plum::RadioGroup>().options = {"A", "B", "C"};
  frame();
  ASSERT_EQ(rows().size(), 3U);
  EXPECT_TRUE(dotShown(rows()[1]));  // still the second
}

TEST_F(WidgetsTest, RadioGroupIsOneTabStopAndArrowKeysMoveTheChoice) {
  const flecs::entity before = item(root, {SizeRule::fixed(20), SizeRule::fixed(20)})
                                   .set<BoxVisual>({})
                                   .add<plum::Interactive>()
                                   .add<plum::Focusable>();
  const flecs::entity group =
      world.entity().child_of(root).set<plum::RadioGroup>({.options = {"A", "B", "C"}, .selected = 1});
  const flecs::entity after = item(root, {SizeRule::fixed(20), SizeRule::fixed(20)})
                                  .set<BoxVisual>({})
                                  .add<plum::Interactive>()
                                  .add<plum::Focusable>();
  std::vector<int> chosen;
  group.observe<plum::SelectionChanged>([&](plum::SelectionChanged& c) { chosen.push_back(c.index); });
  frame();
  frame();
  std::vector<flecs::entity> rows;
  group.children([&](flecs::entity c) {
    if (c.has<plum::RadioOption>()) {
      rows.push_back(c);
    }
  });
  ASSERT_EQ(rows.size(), 3U);
  auto key = [](plum::Key k, bool shift = false) {
    return plum::InputEvent{plum::KeyEvent{k, plum::KeyAction::Press, {.shift = shift}}};
  };
  // Tab: before -> the chosen row -> after.
  frame({}, {key(plum::Key::Tab)});
  EXPECT_EQ(focus.focused(), before);
  frame({}, {key(plum::Key::Tab)});
  EXPECT_EQ(focus.focused(), rows[1]);
  frame({}, {key(plum::Key::Tab)});
  EXPECT_EQ(focus.focused(), after);
  frame({}, {key(plum::Key::Tab, true)});
  EXPECT_EQ(focus.focused(), rows[1]);
  // Down chooses and focuses the next row; it wraps; Up and Left go back.
  frame({}, {key(plum::Key::Down)});
  frame();
  EXPECT_EQ(group.get<plum::RadioGroup>().selected, 2);
  EXPECT_EQ(focus.focused(), rows[2]);
  frame({}, {key(plum::Key::Right)});
  frame();
  EXPECT_EQ(focus.focused(), rows[0]);
  frame({}, {key(plum::Key::Up)});
  frame();
  frame({}, {key(plum::Key::Left)});
  frame();
  EXPECT_EQ(focus.focused(), rows[1]);
  EXPECT_EQ(chosen, (std::vector<int>{2, 0, 2, 1}));
  // The Tab stop followed the choice: Shift+Tab from after lands on it.
  EXPECT_TRUE(rows[0].has<plum::OutOfTabOrder>());
  EXPECT_FALSE(rows[1].has<plum::OutOfTabOrder>());
  frame({}, {key(plum::Key::Tab)});
  frame({}, {key(plum::Key::Tab, true)});
  EXPECT_EQ(focus.focused(), rows[1]);
  // Without a choice the first row is the Tab stop.
  group.ensure<plum::RadioGroup>().selected = -1;
  frame();
  EXPECT_FALSE(rows[0].has<plum::OutOfTabOrder>());
  EXPECT_TRUE(rows[1].has<plum::OutOfTabOrder>());
}

// --- Slider ---

TEST_F(WidgetsTest, SliderKnobFollowsTheValueAndDraggingOrClickingChangesIt) {
  const flecs::entity slider = item(root, {SizeRule::fixed(200), SizeRule::fixed(6)})
                                   .set<plum::Slider>({.value = 25, .min = 0, .max = 100, .step = 5});
  std::vector<float> changes;
  slider.observe<plum::ValueChanged>([&](plum::ValueChanged& c) { changes.push_back(static_cast<float>(c.value)); });
  frame();
  flecs::entity knob;
  slider.children([&](flecs::entity e) { knob = e.has<plum::SliderKnob>() ? e : knob; });
  ASSERT_TRUE(knob.is_valid());
  EXPECT_EQ(knob.get<Transform2D>().position, glm::vec2(50, 3));  // 25 % of 200
  // Drag the knob to 3/4.
  const glm::vec2 track{100, 100};
  press(track + glm::vec2{50, 3});
  hold(track + glm::vec2{151, 3});
  release(track + glm::vec2{151, 3});
  EXPECT_EQ(slider.get<plum::Slider>().value, 75.0F);  // 75.5 snapped to the step
  // A click on the track jumps there.
  press(track + glm::vec2{20, 3});
  release(track + glm::vec2{20, 3});
  EXPECT_EQ(slider.get<plum::Slider>().value, 10.0F);
  frame();
  EXPECT_EQ(knob.get<Transform2D>().position, glm::vec2(20, 3));
  ASSERT_FALSE(changes.empty());
  EXPECT_EQ(changes.back(), 10.0F);
}

// --- Dropdown ---

class DropdownTest : public WidgetsTest {
 protected:
  void SetUp() override {
    WidgetsTest::SetUp();
    // Inside a scroll container, to show the popup is not clipped by it.
    list = item(root, {SizeRule::fixed(200), SizeRule::fixed(60)})
               .set<LayoutContainer>({.direction = LayoutDirection::Column})
               .set<plum::ScrollContainer>({});
    dropdown = item(list, {SizeRule::fixed(150), SizeRule::fixed(24)})
                   .set<plum::Dropdown>({.options = {"Low", "Medium", "High"}, .placeholder = "Quality"});
    dropdown.observe<plum::SelectionChanged>([this](plum::SelectionChanged& c) { chosen.push_back(c.index); });
    frame();
  }
  const plum::Dropdown& options() { return dropdown.get<plum::Dropdown>(); }
  const plum::DropdownState& state() { return dropdown.get<plum::DropdownState>(); }
  std::string shown() { return state().label.get<plum::TextVisual>().text; }
  void click(glm::vec2 at) {
    press(at);
    release(at);
    frame();  // the widget reacts (opens or closes the popup) in the next update
  }
  void key(plum::Key k) { frame({}, {plum::KeyEvent{k, plum::KeyAction::Press, {}}}); }
  flecs::entity option(int index) {
    flecs::entity found;
    state().popup.children([&](flecs::entity row) {
      const auto* o = row.try_get<plum::DropdownOption>();
      found = o != nullptr && o->index == index ? row : found;
    });
    return found;
  }

  flecs::entity list;
  flecs::entity dropdown;
  std::vector<int> chosen;
};

TEST_F(DropdownTest, DisabledOptionsCannotBeChosenAndKeysSkipThem) {
  dropdown.ensure<plum::Dropdown>().disabled = {1};
  frame();
  click(worldCenter(dropdown));
  ASSERT_TRUE(state().open);
  EXPECT_FALSE(option(1).has<plum::Interactive>());  // dim, not clickable
  click(worldCenter(option(1)));
  EXPECT_TRUE(chosen.empty());
  EXPECT_EQ(state().highlighted, 0);
  key(plum::Key::Down);
  EXPECT_EQ(state().highlighted, 2);  // Medium is skipped
  key(plum::Key::Enter);
  EXPECT_EQ(chosen, std::vector<int>{2});
  key(plum::Key::Up);  // closed: chooses the previous enabled option
  EXPECT_EQ(options().selected, 0);
}

TEST_F(DropdownTest, GroupsShowCaptionsAboveTheirOptions) {
  dropdown.ensure<plum::Dropdown>().groups = {{"Fast", 0}, {"Pretty", 2}};
  frame();
  click(worldCenter(dropdown));
  std::vector<std::string> order;  // captions and options as listed
  state().popup.children([&](flecs::entity row) {
    row.children([&](flecs::entity part) {
      if (part.has<plum::TextVisual>() && !part.get<plum::TextVisual>().text.empty() &&
          part.get<plum::TextVisual>().text != "\xE2\x9C\x93") {
        order.push_back(part.get<plum::TextVisual>().text);
      }
    });
  });
  EXPECT_EQ(order, (std::vector<std::string>{"Fast", "Low", "Medium", "Pretty", "High"}));
}

TEST_F(DropdownTest, MultiSelectTogglesOptionsAndStaysOpen) {
  dropdown.ensure<plum::Dropdown>().multiple = true;
  frame();
  click(worldCenter(dropdown));
  click(worldCenter(option(0)));
  EXPECT_TRUE(state().open);  // stays open
  EXPECT_EQ(shown(), "Low");
  click(worldCenter(option(2)));
  EXPECT_EQ(options().chosen, (std::vector<int>{0, 2}));
  EXPECT_EQ(shown(), "2 selected");
  const auto checked = [&](int index) {
    bool found = false;
    option(index).children([&](flecs::entity part) {
      found = found || (part.has<plum::TextVisual>() && part.get<plum::TextVisual>().text == "\xE2\x9C\x93");
    });
    return found;
  };
  frame();  // the popup follows in the next update
  EXPECT_TRUE(checked(0));
  EXPECT_FALSE(checked(1));
  EXPECT_TRUE(checked(2));
  key(plum::Key::Space);  // toggles the highlighted option (the last clicked)
  EXPECT_EQ(options().chosen, std::vector<int>{0});
  EXPECT_EQ(chosen, (std::vector<int>{0, 2, 2}));
  key(plum::Key::Escape);
  EXPECT_FALSE(state().open);
  key(plum::Key::Down);  // closed: arrows do not change a multi-select
  EXPECT_EQ(options().chosen, std::vector<int>{0});
}

TEST_F(DropdownTest, ShowsThePlaceholderUntilSomethingIsChosen) {
  EXPECT_EQ(shown(), "Quality");
  EXPECT_TRUE(dropdown.has<plum::Focusable>());
  EXPECT_FALSE(state().open);
}

TEST_F(DropdownTest, AClickOpensAPopupWindowBelowItOutsideTheScrollList) {
  click(worldCenter(dropdown));
  ASSERT_TRUE(state().open);
  const flecs::entity popup = state().popup;
  ASSERT_TRUE(popup.is_alive());
  EXPECT_EQ(popup.parent(), root);  // not inside the list, so it is not clipped by it
  EXPECT_TRUE(popup.has<plum::StackingContext>());
  EXPECT_TRUE(popup.has<plum::KeepsFocus>());
  EXPECT_EQ(popup.get<plum::LayoutRect>().size.x, 150.0F);
  const glm::vec2 dropdownBottom{dropdown.get<plum::WorldTransform2D>().matrix * glm::vec3{0, 24, 1}};
  const glm::vec2 popupTop{popup.get<plum::WorldTransform2D>().matrix[2]};
  EXPECT_NEAR(popupTop.x, dropdownBottom.x, 1e-3F);
  EXPECT_NEAR(popupTop.y, dropdownBottom.y + 2.0F, 1e-3F);
  EXPECT_TRUE(option(2).is_valid());
}

TEST_F(DropdownTest, ChoosingAnOptionSelectsItAndCloses) {
  click(worldCenter(dropdown));
  click(worldCenter(option(2)));
  EXPECT_FALSE(state().open);
  EXPECT_FALSE(state().popup.is_valid());
  EXPECT_EQ(options().selected, 2);
  EXPECT_EQ(shown(), "High");
  EXPECT_EQ(chosen, (std::vector<int>{2}));
  EXPECT_TRUE(dropdown.has<plum::Focused>());  // the click on the list kept focus
}

TEST_F(DropdownTest, KeyboardOpensMovesPicksAndCancels) {
  key(plum::Key::Tab);
  ASSERT_TRUE(dropdown.has<plum::Focused>());
  key(plum::Key::Down);  // closed: changes the selection directly
  EXPECT_EQ(options().selected, 0);
  key(plum::Key::Enter);  // opens
  frame();
  EXPECT_TRUE(state().open);
  EXPECT_EQ(state().highlighted, 0);
  key(plum::Key::Down);
  key(plum::Key::Down);
  key(plum::Key::Down);  // stops at the last option
  EXPECT_EQ(state().highlighted, 2);
  key(plum::Key::Enter);  // picks
  EXPECT_EQ(options().selected, 2);
  EXPECT_FALSE(state().open);
  key(plum::Key::Space);  // opens again
  key(plum::Key::Escape);  // closes without a change, keeps focus
  EXPECT_FALSE(state().open);
  EXPECT_EQ(options().selected, 2);
  EXPECT_TRUE(dropdown.has<plum::Focused>());
  key(plum::Key::Escape);  // closed: Escape leaves the control
  EXPECT_FALSE(dropdown.has<plum::Focused>());
  EXPECT_EQ(chosen, (std::vector<int>{0, 2}));
}

TEST_F(DropdownTest, ClickingElsewhereClosesButThePopupBackgroundDoesNot) {
  click(worldCenter(dropdown));
  ASSERT_TRUE(state().open);
  // The middle of the list's top padding: not an option (the very corner is rounded off).
  const float width = state().popup.get<plum::LayoutRect>().size.x;
  const glm::vec2 popupPadding{state().popup.get<plum::WorldTransform2D>().matrix * glm::vec3{width * 0.5F, 1, 1}};
  click(popupPadding);
  EXPECT_TRUE(state().open);
  click({700, 500});  // empty space
  EXPECT_FALSE(state().open);
  EXPECT_TRUE(chosen.empty());
}

TEST_F(DropdownTest, ControlPopupAndRowsAreRoundedByTheThemeUnlessGivenRadii) {
  EXPECT_EQ(state().popup.is_valid(), false);
  EXPECT_EQ(dropdown.get<plum::Themed>().radius, plum::ThemeRadius::Control);
  click(worldCenter(dropdown));
  ASSERT_TRUE(state().open);
  EXPECT_EQ(state().popup.get<plum::Themed>().radius, plum::ThemeRadius::Window);
  EXPECT_TRUE(state().popup.has<plum::ShadowVisual>());
  EXPECT_EQ(option(0).get<plum::Themed>().radius, plum::ThemeRadius::Control);

  // A dropdown whose box already has radii keeps them.
  const flecs::entity own = item(list, {SizeRule::fixed(150), SizeRule::fixed(24)})
                                .set<BoxVisual>({.cornerRadii = glm::vec4{2}})
                                .set<plum::Dropdown>({.options = {"A"}});
  frame();
  EXPECT_FALSE(own.has<plum::Themed>() && own.get<plum::Themed>().radius.has_value());
  EXPECT_EQ(plum::cornerRadiiOf(own), glm::vec4(2));
}

TEST_F(DropdownTest, LongListsScrollToTheHighlight) {
  plum::Dropdown& d = dropdown.ensure<plum::Dropdown>();
  d.options = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "10"};
  d.maxVisible = 3;
  key(plum::Key::Tab);
  key(plum::Key::Enter);
  frame();
  ASSERT_TRUE(state().popup.has<plum::ScrollContainer>());
  for (int i = 0; i < 8; ++i) {
    key(plum::Key::Down);
  }
  frame();
  const plum::ScrollState& scroll = state().popup.get<plum::ScrollState>();
  EXPECT_GT(scroll.offset.y, 0.0F);
  const float rowTop = option(8).get<Transform2D>().position.y;
  EXPECT_GE(rowTop, 0.0F);  // the highlighted row is in view
  EXPECT_LE(rowTop + option(8).get<plum::LayoutRect>().size.y, scroll.viewport.y + 0.01F);
}

TEST_F(DropdownTest, TheWheelScrollsALongListPastTheHighlight) {
  plum::Dropdown& d = dropdown.ensure<plum::Dropdown>();
  d.options = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "10"};
  d.maxVisible = 3;
  click(worldCenter(dropdown));  // open: the first option is highlighted
  frame();
  const flecs::entity popup = state().popup;
  ASSERT_TRUE(popup.has<plum::ScrollContainer>());
  // Scrolled down as the wheel does (ScrollInteraction, not run in this fixture).
  popup.ensure<plum::ScrollState>().offset.y = 40.0F;
  popup.modified<plum::ScrollState>();
  frame();
  frame();
  EXPECT_FLOAT_EQ(popup.get<plum::ScrollState>().offset.y, 40.0F) << "not pulled back to the highlighted first option";
  // A new highlight still scrolls the list to it: back up to the second option.
  key(plum::Key::Down);
  frame();
  EXPECT_EQ(state().highlighted, 1);
  EXPECT_LT(popup.get<plum::ScrollState>().offset.y, 40.0F);
}

TEST_F(DropdownTest, OpensUpwardWhenThereIsNoRoomBelow) {
  ON_CALL(renderer, viewportSize()).WillByDefault(::testing::Return(glm::vec2{800, 140}));
  click(worldCenter(dropdown));
  const float popupHeight = state().popup.get<plum::LayoutRect>().size.y;
  const glm::vec2 dropdownTop{dropdown.get<plum::WorldTransform2D>().matrix[2]};
  const glm::vec2 popupTop{state().popup.get<plum::WorldTransform2D>().matrix[2]};
  EXPECT_NEAR(popupTop.y, dropdownTop.y - 2.0F - popupHeight, 1e-3F);
}

TEST_F(DropdownTest, TheSelectedOptionHasACheckMark) {
  dropdown.ensure<plum::Dropdown>().selected = 1;
  click(worldCenter(dropdown));
  auto markOf = [&](int index) {
    std::string mark;
    int child = 0;
    option(index).children([&](flecs::entity e) {
      if (child++ == 0) {
        mark = e.get<plum::TextVisual>().text;
      }
    });
    return mark;
  };
  EXPECT_EQ(markOf(1), "\xE2\x9C\x93");
  EXPECT_EQ(markOf(0), "");
}

TEST_F(DropdownTest, TypingJumpsToAMatchingOption) {
  key(plum::Key::Tab);
  frame({}, {plum::TextEvent{U'h'}});  // closed: selects "High" directly
  EXPECT_EQ(options().selected, 2);
  key(plum::Key::Enter);
  frame();
  frame({}, {plum::TextEvent{U'M'}, plum::TextEvent{U'e'}});  // open: highlights "Medium"
  EXPECT_EQ(state().highlighted, 1);
  EXPECT_EQ(options().selected, 2);
  frame({}, {plum::TextEvent{U'x'}});  // "mex": no match, nothing moves
  EXPECT_EQ(state().highlighted, 1);
}

TEST_F(DropdownTest, HidingTheDropdownClosesItsList) {
  click(worldCenter(dropdown));
  ASSERT_TRUE(state().open);
  list.add<plum::Hidden>();
  frame();
  EXPECT_FALSE(state().open);
  EXPECT_FALSE(state().popup.is_valid());
}

TEST_F(DropdownTest, DeletingTheDropdownRemovesItsPopup) {
  click(worldCenter(dropdown));
  const flecs::entity popup = state().popup;
  ASSERT_TRUE(popup.is_alive());
  dropdown.destruct();
  frame();
  EXPECT_FALSE(popup.is_alive());
}

// --- Color helpers ---

TEST(ColorTest, HsvRoundTripsAndKnownValues) {
  EXPECT_EQ(plum::hsvToRgb({0, 1, 1}), glm::vec3(1, 0, 0));
  EXPECT_EQ(plum::hsvToRgb({1.0F / 3.0F, 1, 1}), glm::vec3(0, 1, 0));
  EXPECT_EQ(plum::hsvToRgb({0.5F, 0, 0.5F}), glm::vec3(0.5F));  // no saturation: grey
  for (const glm::vec3 rgb : {glm::vec3{0.36F, 0.42F, 0.95F}, glm::vec3{0.9F, 0.4F, 0.1F}, glm::vec3{0.2F, 0.8F, 0.5F}}) {
    const glm::vec3 back = plum::hsvToRgb(plum::rgbToHsv(rgb));
    EXPECT_NEAR(back.r, rgb.r, 1e-5F);
    EXPECT_NEAR(back.g, rgb.g, 1e-5F);
    EXPECT_NEAR(back.b, rgb.b, 1e-5F);
  }
}

TEST(ColorTest, HexFormatsAndParses) {
  EXPECT_EQ(plum::colorToHex({1, 0.5F, 0, 1}, false), "#FF8000");
  EXPECT_EQ(plum::colorToHex({1, 0.5F, 0, 0.5F}, true), "#FF800080");
  EXPECT_EQ(plum::colorFromHex("#FF8000"), glm::vec4(1, 128.0F / 255.0F, 0, 1));
  EXPECT_EQ(plum::colorFromHex("ff800080")->a, 128.0F / 255.0F);
  EXPECT_EQ(plum::colorFromHex("#F80"), glm::vec4(1, 136.0F / 255.0F, 0, 1));
  EXPECT_FALSE(plum::colorFromHex("#12345").has_value());
  EXPECT_FALSE(plum::colorFromHex("#GG0000").has_value());
}

// --- ColorPicker ---

class ColorPickerTest : public WidgetsTest {
 protected:
  void SetUp() override {
    WidgetsTest::SetUp();
    plum::registerTextFieldComponents(world, nullptr);
    picker = item(root, {}).set<plum::ColorPicker>({.color = {1, 0, 0, 1}, .size = 100});
    picker.observe<plum::ColorChanged>([this](plum::ColorChanged& c) { changes.push_back(c.color); });
    frame();  // creates the parts (after layout)...
    frame();  // ...which are laid out from the next frame on
  }
  const plum::ColorPicker& options() { return picker.get<plum::ColorPicker>(); }
  const plum::ColorPickerState& state() { return picker.get<plum::ColorPickerState>(); }
  glm::vec2 at(flecs::entity e, glm::vec2 local) {
    return glm::vec2{e.get<plum::WorldTransform2D>().matrix * glm::vec3{local, 1.0F}};
  }
  void dragIn(flecs::entity e, glm::vec2 from, glm::vec2 to) {
    press(at(e, from));
    hold(at(e, to));
    release(at(e, to));
    frame();
  }

  flecs::entity picker;
  std::vector<glm::vec4> changes;
};

TEST_F(ColorPickerTest, BuildsItsPartsFromTheColor) {
  ASSERT_TRUE(state().field.is_alive());
  EXPECT_TRUE(state().alphaBar.is_alive());
  EXPECT_EQ(state().field.get<plum::LayoutRect>().size, glm::vec2(100, 100));
  EXPECT_EQ(state().field.get<plum::GradientVisual>().to, glm::vec4(1, 0, 0, 1));  // pure hue
  EXPECT_EQ(state().fieldMarker.get<Transform2D>().position, glm::vec2(100 - 6, 0 - 6));  // s = 1, v = 1
  EXPECT_EQ(state().hex.get<plum::TextField>().text, "#FF0000FF");
  EXPECT_TRUE(changes.empty());  // building it is not a change by the user
}

TEST_F(ColorPickerTest, BarsClipTheirColorsToRoundedEndsButNotTheirMarkers) {
  for (const flecs::entity bar : {state().hueBar, state().alphaBar}) {
    flecs::entity track;
    bar.children([&](flecs::entity c) { track = c.has<plum::ClipsChildren>() ? c : track; });
    ASSERT_TRUE(track.is_valid());
    EXPECT_EQ(track.get<plum::ClipsChildren>().size, glm::vec2(100, 12));
    EXPECT_EQ(track.get<plum::Themed>().radius, plum::ThemeRadius::Control);
    int segments = 0;
    track.children([&](flecs::entity) { ++segments; });
    EXPECT_GE(segments, 6);  // hue segments, or checker cells and the fill
  }
  EXPECT_EQ(state().hueMarker.parent(), state().hueBar);  // reaches past the bar: outside the track
  EXPECT_EQ(state().alphaMarker.parent(), state().alphaBar);
}

TEST_F(ColorPickerTest, DraggingInTheFieldSetsSaturationAndValue) {
  dragIn(state().field, {90, 10}, {50, 25});  // s = 0.5, v = 0.75 (the press already counts)
  ASSERT_FALSE(changes.empty());
  const glm::vec4 expected{plum::hsvToRgb({0, 0.5F, 0.75F}), 1};
  EXPECT_NEAR(options().color.r, expected.r, 1e-5F);
  EXPECT_NEAR(options().color.g, expected.g, 1e-5F);
  EXPECT_EQ(changes.back(), options().color);
  // Past the edge it clamps.
  dragIn(state().field, {50, 50}, {500, -500});
  EXPECT_EQ(options().color, glm::vec4(1, 0, 0, 1));
}

TEST_F(ColorPickerTest, HueAndAlphaBars) {
  dragIn(state().hueBar, {10, 6}, {50, 6});  // hue 0.5: cyan
  EXPECT_NEAR(options().color.g, 1.0F, 1e-5F);
  EXPECT_NEAR(options().color.b, 1.0F, 1e-5F);
  EXPECT_NEAR(options().color.r, 0.0F, 1e-5F);
  dragIn(state().alphaBar, {50, 6}, {25, 6});
  EXPECT_NEAR(options().color.a, 0.25F, 1e-5F);
  EXPECT_EQ(state().swatch.get<plum::BoxVisual>().color, options().color);
}

TEST_F(ColorPickerTest, HexEntryAndCodeChangesAreApplied) {
  state().hex.ensure<plum::TextField>().text = "#00FF0080";
  state().hex.emit<plum::TextChanged>();
  EXPECT_EQ(options().color, glm::vec4(0, 1, 0, 128.0F / 255.0F));
  EXPECT_EQ(changes.size(), 1U);
  // From code: the parts follow, no ColorChanged.
  picker.ensure<plum::ColorPicker>().color = {0, 0, 1, 1};
  frame();
  EXPECT_NEAR(state().hsv.x, 2.0F / 3.0F, 1e-5F);
  EXPECT_EQ(state().hex.get<plum::TextField>().text, "#0000FFFF");
  EXPECT_EQ(changes.size(), 1U);
}

TEST_F(ColorPickerTest, TheHueSurvivesGrey) {
  dragIn(state().hueBar, {10, 6}, {50, 6});        // cyan
  dragIn(state().field, {50, 50}, {0, 50});        // no saturation: grey
  EXPECT_NEAR(state().hsv.x, 0.5F, 1e-5F);
  EXPECT_EQ(state().field.get<plum::GradientVisual>().to, glm::vec4(plum::hsvToRgb({0.5F, 1, 1}), 1));
  dragIn(state().field, {0, 50}, {100, 50});       // saturated again: still cyan
  EXPECT_NEAR(options().color.r, 0.0F, 1e-5F);
}

// Code that walks the tree can delete a part: the picker makes its parts anew.
TEST_F(ColorPickerTest, ADeletedPartComesBack) {
  using State = plum::ColorPickerState;
  int before = 0;
  picker.children([&](flecs::entity) { ++before; });
  for (const auto part : {&State::field, &State::fieldMarker, &State::hueBar, &State::hueMarker, &State::alphaBar, &State::alphaFill, &State::alphaMarker, &State::swatch, &State::hex}) {
    const flecs::entity gone = state().*part;
    ASSERT_TRUE(gone.is_alive());
    gone.destruct();
    frame();
    frame();
    ASSERT_TRUE((state().*part).is_alive());
    int now = 0;
    picker.children([&](flecs::entity) { ++now; });
    EXPECT_EQ(now, before) << "nothing left over";
  }
  // The row of the last two, with both.
  state().hex.parent().destruct();
  frame();
  frame();
  EXPECT_EQ(state().hex.get<plum::TextField>().text, "#FF0000FF");
  // The two of them without it.
  const flecs::entity swatch = state().swatch;
  const flecs::entity hex = state().hex;
  swatch.destruct();
  hex.destruct();
  frame();
  frame();
  int now = 0;
  picker.children([&](flecs::entity) { ++now; });
  EXPECT_EQ(now, before);
  EXPECT_EQ(options().color, glm::vec4(1, 0, 0, 1));
  dragIn(state().alphaBar, {99, 5}, {50, 5});
  EXPECT_NEAR(options().color.a, 0.5F, 0.02F);
}

}  // namespace
