#include <gtest/gtest.h>

#include <vector>

#include "engine/ecs/components.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/widgets.hpp"
#include "mocks.hpp"

namespace {

using engine::BoxVisual;
using engine::LayoutContainer;
using engine::LayoutDirection;
using engine::LayoutItem;
using engine::PointerState;
using engine::SizeRule;
using engine::Transform2D;
using ::testing::_;
using ::testing::NiceMock;

class WidgetsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    engine::registerSceneComponents(world);
    engine::registerInteractionComponents(world);
    engine::registerLayoutComponents(world);
    engine::registerFocusComponents(world);
    engine::registerScrollComponents(world);
    engine::registerWidgetComponents(world);
    root = world.entity().set<Transform2D>({.position = {100, 100}}).set<LayoutContainer>(
        {.direction = LayoutDirection::Column});
    root.set<LayoutItem>({SizeRule::fixed(300), SizeRule::fit()});
    ON_CALL(renderer, drawBox(_)).WillByDefault([this](const engine::Box& box) { boxes.push_back(box); });
  }

  flecs::entity item(flecs::entity parent, LayoutItem rules) {
    return world.entity().child_of(parent).set<Transform2D>({}).set<LayoutItem>(rules);
  }
  void frame(PointerState p = {}, std::vector<engine::InputEvent> events = {}) {
    p.inside = true;
    engine::updateLayout(root, {800, 600}, renderer);
    engine::updateWidgets(world);
    engine::updateWorldTransforms(root);
    pointer.update(root, p);
    focus.update(root, events, &pointer);
  }
  void press(glm::vec2 at) { frame({.position = at, .primaryDown = true}); }
  void hold(glm::vec2 at) { frame({.position = at, .primaryDown = true}); }
  void release(glm::vec2 at) { frame({.position = at}); }
  glm::vec2 worldCenter(flecs::entity e) {
    return glm::vec2{e.get<engine::WorldTransform2D>().matrix *
                     glm::vec3{e.get<engine::LayoutRect>().size * 0.5F, 1.0F}};
  }

  flecs::world world;
  NiceMock<engine::testing_support::MockRenderer> renderer;
  std::vector<engine::Box> boxes;
  engine::PointerInteraction pointer;
  engine::FocusManager focus;
  flecs::entity root;
};

// --- Visuals ---

TEST_F(WidgetsTest, BorderVisualDrawsFourEdgesInsideTheRect) {
  item(root, {SizeRule::fixed(100), SizeRule::fixed(40)}).set<engine::BorderVisual>({.width = 3});
  frame();
  engine::submitDrawables(root, renderer);
  ASSERT_EQ(boxes.size(), 4U);
  EXPECT_EQ(boxes[0].size, glm::vec2(100, 3));  // top
  EXPECT_EQ(boxes[2].size, glm::vec2(3, 34));   // left, between top and bottom
}

TEST_F(WidgetsTest, InteractiveColorsFollowTheState) {
  const engine::InteractiveColors colors = engine::InteractiveColors::fromBase({0.2F, 0.4F, 0.6F, 1.0F});
  const flecs::entity button = item(root, {SizeRule::fixed(100), SizeRule::fixed(40)})
                                   .set<BoxVisual>({.color = {1, 0, 0, 1}})  // ignored
                                   .set<engine::InteractiveColors>(colors)
                                   .add<engine::Interactive>();
  frame();
  auto drawn = [&] {
    boxes.clear();
    engine::submitDrawables(root, renderer);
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

// --- Focus ring ---

TEST_F(WidgetsTest, TheFocusRingIsAnEntityAroundTheFocusedOne) {
  const flecs::entity a = item(root, {SizeRule::fixed(100), SizeRule::fixed(40)}).add<engine::Focusable>();
  const flecs::entity b = item(root, {SizeRule::fixed(100), SizeRule::fixed(40)}).add<engine::Focusable>();
  frame();
  ASSERT_TRUE(focus.ring().is_valid());
  EXPECT_TRUE(focus.ring().has<engine::Hidden>());  // nothing focused
  frame({}, {engine::KeyEvent{engine::Key::Tab, engine::KeyAction::Press, {}}});
  EXPECT_EQ(focus.ring().parent(), a);
  EXPECT_FALSE(focus.ring().has<engine::Hidden>());
  // 2 px gap + 2 px width around the 100 x 40 rect, above the entity.
  EXPECT_EQ(focus.ring().get<Transform2D>().position, glm::vec2(-4, -4));
  EXPECT_EQ(focus.ring().get<engine::BorderVisual>().size, glm::vec2(108, 48));
  EXPECT_EQ(focus.ring().get<engine::DrawOrder>().z, 100.0F);
  frame({}, {engine::KeyEvent{engine::Key::Tab, engine::KeyAction::Press, {}}});
  EXPECT_EQ(focus.ring().parent(), b);
  // Its world transform is current in the same frame (drawn where b is).
  EXPECT_EQ(glm::vec2(focus.ring().get<engine::WorldTransform2D>().matrix[2]),
            glm::vec2(b.get<engine::WorldTransform2D>().matrix[2]) - glm::vec2(4));
  // Deleting the focused entity deletes the ring with it; a new one comes next frame.
  b.destruct();
  frame();
  EXPECT_TRUE(focus.ring().is_alive());
  EXPECT_TRUE(focus.ring().has<engine::Hidden>());
}

TEST_F(WidgetsTest, TheFocusRingStyleComesFromTheWorld) {
  item(root, {SizeRule::fixed(100), SizeRule::fixed(40)}).add<engine::Focusable>();
  world.set<engine::FocusRingStyle>({.gap = 1, .width = 3, .color = {1, 0, 0, 1}});
  frame({}, {engine::KeyEvent{engine::Key::Tab, engine::KeyAction::Press, {}}});
  EXPECT_EQ(focus.ring().get<engine::BorderVisual>().width, 3.0F);
  EXPECT_EQ(focus.ring().get<Transform2D>().position, glm::vec2(-4, -4));
  world.set<engine::FocusRingStyle>({.enabled = false});
  frame();
  EXPECT_TRUE(focus.ring().has<engine::Hidden>());
}

TEST_F(WidgetsTest, TheFocusRingIsClippedByScrollContainersLikeItsEntity) {
  const flecs::entity list = item(root, {SizeRule::grow(), SizeRule::fixed(50)})
                                 .set<LayoutContainer>({.direction = LayoutDirection::Column})
                                 .set<engine::ScrollContainer>({});
  item(list, {SizeRule::fixed(100), SizeRule::fixed(40)}).add<engine::Focusable>();
  frame({}, {engine::KeyEvent{engine::Key::Tab, engine::KeyAction::Press, {}}});
  frame();
  boxes.clear();
  engine::submitDrawables(root, renderer);
  int ringEdges = 0;
  for (const engine::Box& box : boxes) {
    if (box.z == 100.0F) {
      ++ringEdges;
      ASSERT_TRUE(box.clip.has_value());  // inside the list's clip
    }
  }
  EXPECT_EQ(ringEdges, 4);
}

// --- Dragged subtrees draw above their siblings ---

TEST_F(WidgetsTest, ADraggedSubtreeDrawsAboveItsSiblings) {
  const flecs::entity row = item(root, {SizeRule::fixed(100), SizeRule::fixed(40)})
                                .set<BoxVisual>({.color = {1, 1, 1, 1}})
                                .set<engine::Draggable>({});
  item(row, {}).set<BoxVisual>({.size = {5, 5}, .color = {1, 1, 1, 1}});  // child, not laid out
  frame();
  const glm::vec2 at = worldCenter(row);
  press(at);
  hold(at + glm::vec2{0, 30});
  ASSERT_TRUE(row.has<engine::BeingDragged>());
  boxes.clear();
  engine::submitDrawables(root, renderer);
  ASSERT_EQ(boxes.size(), 2U);
  EXPECT_GE(boxes[0].z, 2000.0F);  // the row
  EXPECT_GE(boxes[1].z, 2000.0F);  // and its child, without touching their DrawOrder
  release(at + glm::vec2{0, 30});
}

// --- ReorderableChildren ---

TEST_F(WidgetsTest, ReorderableChildrenMoveOnDrop) {
  const flecs::entity list = item(root, {SizeRule::grow(), SizeRule::fit()})
                                 .set<LayoutContainer>({.direction = LayoutDirection::Column})
                                 .set<engine::ReorderableChildren>({});
  std::vector<flecs::entity> rows;
  for (int i = 0; i < 3; ++i) {
    rows.push_back(item(list, {SizeRule::grow(), SizeRule::fixed(20)}).set<BoxVisual>({}));
  }
  flecs::entity moved;
  list.observe<engine::Reordered>([&](engine::Reordered& r) { moved = r.moved; });
  frame();
  EXPECT_TRUE(rows[0].has<engine::Draggable>());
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
  EXPECT_TRUE(late.has<engine::Draggable>());
}

// --- ResizeHandle ---

TEST_F(WidgetsTest, ResizeHandleSetsTheWidthWithinItsLimits) {
  item(root, {SizeRule::fixed(120), SizeRule::fixed(20)});  // content needs 120 px
  const flecs::entity handle =
      world.entity().child_of(root).set<Transform2D>({}).set<engine::ResizeHandle>({.max = {400, 0}});
  frame();
  const glm::vec2 size = root.get<engine::LayoutRect>().size;
  EXPECT_EQ(handle.get<Transform2D>().position, size - 12.0F);  // at the corner
  const glm::vec2 grip = glm::vec2{100, 100} + size - 6.0F;
  press(grip);
  hold(grip + glm::vec2{50, 0});
  frame({.position = grip + glm::vec2{50, 0}, .primaryDown = true});
  EXPECT_EQ(root.get<engine::LayoutRect>().size.x, 350.0F);
  hold(grip + glm::vec2{500, 0});
  frame({.position = grip + glm::vec2{500, 0}, .primaryDown = true});
  EXPECT_EQ(root.get<engine::LayoutRect>().size.x, 400.0F);  // max
  hold(grip - glm::vec2{500, 0});
  frame({.position = grip - glm::vec2{500, 0}, .primaryDown = true});
  EXPECT_EQ(root.get<engine::LayoutRect>().size.x, 120.0F);  // the content minimum
  release(grip);
}

// --- Slider ---

TEST_F(WidgetsTest, SliderKnobFollowsTheValueAndDraggingOrClickingChangesIt) {
  const flecs::entity slider = item(root, {SizeRule::fixed(200), SizeRule::fixed(6)})
                                   .set<engine::Slider>({.value = 25, .min = 0, .max = 100, .step = 5});
  std::vector<float> changes;
  slider.observe<engine::ValueChanged>([&](engine::ValueChanged& c) { changes.push_back(c.value); });
  frame();
  flecs::entity knob;
  slider.children([&](flecs::entity e) { knob = e.has<engine::SliderKnob>() ? e : knob; });
  ASSERT_TRUE(knob.is_valid());
  EXPECT_EQ(knob.get<Transform2D>().position, glm::vec2(50, 3));  // 25 % of 200
  // Drag the knob to 3/4.
  const glm::vec2 track{100, 100};
  press(track + glm::vec2{50, 3});
  hold(track + glm::vec2{151, 3});
  release(track + glm::vec2{151, 3});
  EXPECT_EQ(slider.get<engine::Slider>().value, 75.0F);  // 75.5 snapped to the step
  // A click on the track jumps there.
  press(track + glm::vec2{20, 3});
  release(track + glm::vec2{20, 3});
  EXPECT_EQ(slider.get<engine::Slider>().value, 10.0F);
  frame();
  EXPECT_EQ(knob.get<Transform2D>().position, glm::vec2(20, 3));
  ASSERT_FALSE(changes.empty());
  EXPECT_EQ(changes.back(), 10.0F);
}

}  // namespace
