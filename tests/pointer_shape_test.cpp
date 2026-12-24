// SPDX-License-Identifier: MPL-2.0
// The mouse pointer's shape: PointerCursor, what has one by itself, and which window is told.
#include <gtest/gtest.h>

#include <numbers>
#include <optional>

#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/table_view.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/render/affine2d.hpp"
#include "fake_windows.hpp"
#include "ui_fixture.hpp"

namespace {

using namespace plum;
using plum::testing_support::FakeWindow;
using plum::testing_support::FakeWindowSystem;

constexpr float kPi = std::numbers::pi_v<float>;

class PointerShapeTest : public plum::testing_support::UiFixture {
 protected:
  // The shape the window is told with the pointer at `at`.
  std::optional<PointerShape> shapeAt(glm::vec2 at, bool down = false, bool inside = true) {
    window.pointerShape.reset();
    ui.update(root, {.pointer = {.position = at, .primaryDown = down, .inside = inside}, .window = &window}, renderer);
    return window.pointerShape;
  }
  flecs::entity box(flecs::entity parent, glm::vec2 at, glm::vec2 size) {
    return spawn(parent, Transform2D{.position = at}, BoxVisual{.size = size}, Interactive{});
  }

  FakeWindow window{{.width = 800, .height = 600}};
};

TEST_F(PointerShapeTest, TheNearestCursorAroundTheHoveredEntityCounts) {
  const flecs::entity link = box(root, {100, 100}, {80, 40});
  link.set<PointerCursor>({PointerShape::Hand});
  const flecs::entity inner = box(link, {0, 0}, {20, 20});
  EXPECT_EQ(shapeAt({135, 100}), PointerShape::Hand);
  EXPECT_EQ(shapeAt({100, 100}), PointerShape::Hand);  // on the entity inside it
  EXPECT_EQ(ui.pointerShape(), PointerShape::Hand);
  inner.set<PointerCursor>({PointerShape::Crosshair});
  EXPECT_EQ(shapeAt({100, 100}), PointerShape::Crosshair);
  EXPECT_EQ(shapeAt({400, 400}), PointerShape::Arrow);
}

TEST_F(PointerShapeTest, ATurnedEntityIsHitInItsOwnCoordinates) {
  const flecs::entity link = box(root, {100, 100}, {80, 10});
  link.set<PointerCursor>({PointerShape::Hand});
  link.ensure<Transform2D>().rotation = kPi / 4.0F;
  EXPECT_EQ(shapeAt({125, 125}), PointerShape::Hand);
  EXPECT_EQ(shapeAt({125, 75}), PointerShape::Arrow);  // in its upright bounds only
}

TEST_F(PointerShapeTest, AHeldEntityKeepsItsShapeWhereverThePointerGoes) {
  box(root, {100, 100}, {40, 40}).set<PointerCursor>({PointerShape::Move});
  box(root, {300, 100}, {40, 40}).set<PointerCursor>({PointerShape::Hand});
  shapeAt({100, 100});
  EXPECT_EQ(shapeAt({100, 100}, true), PointerShape::Move);
  EXPECT_EQ(shapeAt({300, 100}, true), PointerShape::Move);
  EXPECT_EQ(shapeAt({300, 100}), PointerShape::Hand);  // let go
}

TEST_F(PointerShapeTest, TextFieldsHaveTheTextShapeUnlessTheySayOtherwise) {
  const flecs::entity panel = spawn(root, LayoutContainer{}, LayoutItem{});
  const flecs::entity field = spawn(panel, TextField{.placeholder = "Name"});
  const flecs::entity button = makeButton(panel, "Save");
  shapeAt({0, 0});
  EXPECT_EQ(shapeAt(center(field)), PointerShape::Text);
  EXPECT_EQ(shapeAt(center(button)), PointerShape::Arrow);
  field.set<PointerCursor>({PointerShape::NotAllowed});
  EXPECT_EQ(shapeAt(center(field)), PointerShape::NotAllowed);
}

TEST_F(PointerShapeTest, AWindowInsideTheSceneDoesNotTakeTheShapeAroundIt) {
  const flecs::entity canvas = box(root, {200, 200}, {300, 300});
  canvas.set<PointerCursor>({PointerShape::Crosshair});
  const flecs::entity popup = spawn(canvas, Transform2D{}, BoxVisual{.size = {100, 100}}, StackingContext{});
  box(popup, {0, 0}, {20, 20});
  EXPECT_EQ(shapeAt({120, 120}), PointerShape::Crosshair);
  EXPECT_EQ(shapeAt({200, 200}), PointerShape::Arrow);
}

TEST_F(PointerShapeTest, ResizeShapesTurnWithTheEntity) {
  const flecs::entity grip = box(root, {100, 100}, {40, 40});
  const auto at = [&](PointerShape shape, float angle, glm::vec2 scale = {1, 1}) {
    grip.set<PointerCursor>({shape});
    grip.set<Transform2D>({.position = {100, 100}, .rotation = angle, .scale = scale});
    return shapeAt({100, 100});
  };
  EXPECT_EQ(at(PointerShape::ResizeHorizontal, 0.0F), PointerShape::ResizeHorizontal);
  EXPECT_EQ(at(PointerShape::ResizeHorizontal, kPi / 4.0F), PointerShape::ResizeDownRight);
  EXPECT_EQ(at(PointerShape::ResizeHorizontal, kPi / 2.0F), PointerShape::ResizeVertical);
  EXPECT_EQ(at(PointerShape::ResizeHorizontal, kPi), PointerShape::ResizeHorizontal);
  EXPECT_EQ(at(PointerShape::ResizeHorizontal, 0.2F), PointerShape::ResizeHorizontal);  // the nearest
  EXPECT_EQ(at(PointerShape::ResizeDownRight, kPi / 2.0F), PointerShape::ResizeDownLeft);
  EXPECT_EQ(at(PointerShape::ResizeDownRight, 0.0F, {-1, 1}), PointerShape::ResizeDownLeft);  // mirrored
  EXPECT_EQ(at(PointerShape::Hand, kPi / 2.0F), PointerShape::Hand);
}

TEST_F(PointerShapeTest, DividersAndGripsShowWhichWayTheyMove) {
  const flecs::entity split = spawn(root, Transform2D{.position = {300, 100}}, SplitPane{.divider = 8},
                                    LayoutItem{SizeRule::fixed(200), SizeRule::fixed(100)});
  spawn(split, BoxVisual{});
  spawn(split, BoxVisual{});
  shapeAt({0, 0});
  shapeAt({0, 0});
  EXPECT_EQ(shapeAt({400, 150}), PointerShape::ResizeHorizontal);
  split.ensure<SplitPane>().vertical = true;
  split.modified<SplitPane>();
  shapeAt({0, 0});
  shapeAt({0, 0});
  EXPECT_EQ(shapeAt({400, 150}), PointerShape::ResizeVertical);

  const flecs::entity panel = spawn(root, Transform2D{}, LayoutContainer{}, BoxVisual{},
                                    LayoutItem{SizeRule::fixed(100), SizeRule::fixed(100)});
  const auto grip = [&](ResizeHandle options) {
    const flecs::entity handle = spawn(panel, options);
    shapeAt({0, 0});
    shapeAt({0, 0});
    const std::optional<PointerShape> shape = shapeAt({96, 96});
    EXPECT_EQ(ui.pointer().hovered(), handle);
    handle.destruct();
    return shape;
  };
  EXPECT_EQ(grip({}), PointerShape::ResizeHorizontal);
  EXPECT_EQ(grip({.horizontal = false, .vertical = true}), PointerShape::ResizeVertical);
  EXPECT_EQ(grip({.vertical = true}), PointerShape::ResizeDownRight);
}

TEST_F(PointerShapeTest, OutsideTheWindowNobodyIsTold) {
  EXPECT_EQ(shapeAt({100, 100}, false, false), std::nullopt);  // another UiSystem may share the window
}

TEST_F(PointerShapeTest, EachWindowGetsItsOwnShape) {
  FakeWindowSystem system;
  ui.setWindowSystem(&system, &window);
  const flecs::entity tool = makeNativeWindow(world, {.title = "Tool", .size = {300, 200}});
  spawn(tool, Transform2D{.position = {50, 50}}, Floating{}, BoxVisual{.size = {40, 40}}, Interactive{},
        PointerCursor{PointerShape::Hand});
  shapeAt({400, 400});
  ASSERT_EQ(system.made.size(), 1U);
  FakeWindow& other = *system.made[0];
  other.pointerState = {.position = {50, 50}, .inside = true};
  EXPECT_EQ(shapeAt({400, 400}, false, false), std::nullopt);
  EXPECT_EQ(other.pointerShape, PointerShape::Hand);
}

}  // namespace
