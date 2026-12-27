// SPDX-License-Identifier: MPL-2.0
// The selection's handles in the application's windows: moving, turning, scaling and resizing
// by them and by the arrow keys.
#if PLUM_DEV_TOOLS

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

#include "plum/ecs/interaction.hpp"
#include "plum/dev/inspector_parts.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/templates.hpp"
#include "dev_mode_fixture.hpp"
#include "handles.hpp"

namespace plum {
namespace {

using testing_support::DevModeTest;

// The selection's handles (design note, part H; D10). The pointer goes down at `from`, moves
// to `to` in two steps and comes up there.
class HandleTest : public DevModeTest {
 protected:
  void drag(glm::vec2 from, glm::vec2 to, KeyModifiers modifiers = {}) {
    frame({}, {.position = from, .primaryDown = true, .inside = true, .modifiers = modifiers});
    frame({}, {.position = glm::mix(from, to, 0.5F), .primaryDown = true, .inside = true, .modifiers = modifiers});
    frame({}, {.position = to, .primaryDown = true, .inside = true, .modifiers = modifiers});
    frame({}, {.position = to, .inside = true, .modifiers = modifiers});
  }
  void click(glm::vec2 at) {
    frame({}, {.position = at, .primaryDown = true, .inside = true});
    frame({}, {.position = at, .inside = true});
  }
  glm::vec2 handle(dev::Handle which) {
    const std::optional<glm::vec2> at = dev::handlePosition(ui, which);
    EXPECT_TRUE(at.has_value());
    return at.value_or(glm::vec2{-1000.0F});
  }
  void selectAndShow(flecs::entity e) {
    dev::setEnabled(ui, true);
    dev::select(ui, e);
    frame();
    frame();
  }
  static glm::vec2 turned(glm::vec2 v, float angle) {
    return {(std::cos(angle) * v.x) - (std::sin(angle) * v.y), (std::sin(angle) * v.x) + (std::cos(angle) * v.y)};
  }
  static constexpr float kPi = std::numbers::pi_v<float>;
};

TEST_F(HandleTest, TheAreaMovesAFreeEntityInATurnedScaledParentAsOneUndoStep) {
  // The parent is turned a quarter clockwise and doubled: 40 px down on screen are 20 units
  // along its x axis.
  const flecs::entity parent = spawn(root, Transform2D{.position = {400, 300}, .rotation = kPi / 2.0F, .scale = {2, 2}});
  const flecs::entity box = spawn(parent, Transform2D{.position = {10, 0}}, BoxVisual{.size = {40, 20}}, Interactive{});
  int clicks = 0;
  box.observe<Click>([&](Click&) { ++clicks; });
  selectAndShow(box);
  EXPECT_FALSE(dev::handlePosition(ui, dev::Handle::None));
  const glm::vec2 center = handle(dev::Handle::Move);
  EXPECT_NEAR(glm::distance(center, glm::vec2{400, 320}), 0.0F, 1.0e-3F);
  EXPECT_EQ(handle(dev::Handle::Pivot), center);  // a free entity's pivot starts at its center
  const glm::vec2 grip = center + glm::vec2{0, 20};  // beside the pivot
  drag(grip, grip + glm::vec2{0, 40});
  EXPECT_NEAR(box.get<Transform2D>().position.x, 30.0F, 1.0e-3F);
  EXPECT_NEAR(box.get<Transform2D>().position.y, 0.0F, 1.0e-3F);
  EXPECT_EQ(dev::selected(ui), box);  // the handles never change the selection
  EXPECT_EQ(clicks, 0);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Move Box");
  // The outline follows: the area is where the box went.
  EXPECT_NEAR(glm::distance(handle(dev::Handle::Move), glm::vec2{400, 360}), 0.0F, 1.0e-3F);
  dev::undoStack(ui)->undo();
  EXPECT_NEAR(box.get<Transform2D>().position.x, 10.0F, 1.0e-3F);
  EXPECT_FALSE(dev::undoStack(ui)->canUndo().get());

  // A press on the area that does not move is a click: the first selects what is there,
  // the same place again the parent (D6).
  frame();
  click(grip);
  EXPECT_EQ(dev::selected(ui), box);
  EXPECT_EQ(box.get<Transform2D>().position, (glm::vec2{10, 0}));
  click(grip);
  EXPECT_EQ(dev::selected(ui), parent);
  EXPECT_EQ(clicks, 0);
}

TEST_F(HandleTest, TheRoundHandleTurnsAboutTheOriginAndShiftSnaps) {
  const flecs::entity parent = spawn(root, Transform2D{.position = {300, 300}, .rotation = 0.4F, .scale = {1.5F, 1.5F}});
  const flecs::entity box = spawn(parent, Transform2D{.position = {20, 10}, .rotation = 0.1F}, BoxVisual{.size = {60, 40}});
  selectAndShow(box);
  const glm::vec2 pivot{box.get<WorldTransform2D>().matrix * glm::vec3{0, 0, 1}};
  const glm::vec2 start = handle(dev::Handle::Rotate);
  // Round a quarter and a half, through a point past the half-turn line: followed
  // continuously, no jump at +-180 degrees.
  const glm::vec2 arm = start - pivot;
  frame({}, {.position = start, .primaryDown = true, .inside = true});
  for (const float angle : {kPi * 0.5F, kPi * 0.95F, kPi * 1.25F}) {
    frame({}, {.position = pivot + turned(arm, angle), .primaryDown = true, .inside = true});
  }
  frame({}, {.position = pivot + turned(arm, kPi * 1.25F), .inside = true});
  EXPECT_NEAR(box.get<Transform2D>().rotation, 0.1F + (kPi * 1.25F), 1.0e-3F);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Turn Box");
  EXPECT_EQ(box.get<Transform2D>().position, (glm::vec2{20, 10}));  // about its origin
  // Shift: in steps of 15 degrees (0.1 + 50 degrees comes to 60).
  frame();
  const glm::vec2 again = handle(dev::Handle::Rotate);
  const glm::vec2 pivotNow{box.get<WorldTransform2D>().matrix * glm::vec3{0, 0, 1}};
  drag(again, pivotNow + turned(again - pivotNow, 50.0F * kPi / 180.0F), {.shift = true});
  const float degrees = box.get<Transform2D>().rotation * 180.0F / kPi;
  EXPECT_NEAR(std::remainder(degrees, 15.0F), 0.0F, 1.0e-3F) << degrees;
}

TEST_F(HandleTest, ACornerScalesATurnedEntityAndItsOppositeCornerStays) {
  const flecs::entity parent = spawn(root, Transform2D{.position = {300, 250}, .rotation = 0.5F, .scale = {1.5F, 1.5F}});
  const flecs::entity box = spawn(parent, Transform2D{.position = {30, 20}, .rotation = 0.3F}, BoxVisual{.size = {60, 40}});
  selectAndShow(box);
  const glm::vec2 anchor = handle(dev::Handle::TopLeft);
  const glm::vec2 corner = handle(dev::Handle::BottomRight);
  drag(corner, anchor + ((corner - anchor) * 2.0F));
  EXPECT_NEAR(box.get<Transform2D>().scale.x, 2.0F, 1.0e-3F);
  EXPECT_NEAR(box.get<Transform2D>().scale.y, 2.0F, 1.0e-3F);
  EXPECT_NEAR(box.get<Transform2D>().rotation, 0.3F, 1.0e-6F);
  frame();
  EXPECT_NEAR(glm::distance(handle(dev::Handle::TopLeft), anchor), 0.0F, 1.0e-2F);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Scale Box");

  // An edge scales one axis; the handles stay as large on screen.
  const glm::vec2 top = handle(dev::Handle::Top);
  const glm::vec2 bottom = handle(dev::Handle::Bottom);
  drag(top, top + ((top - bottom) * 0.5F));
  EXPECT_NEAR(box.get<Transform2D>().scale.x, 2.0F, 1.0e-3F);
  EXPECT_NEAR(box.get<Transform2D>().scale.y, 3.0F, 1.0e-3F);
  frame();
  EXPECT_NEAR(glm::distance(handle(dev::Handle::Bottom), bottom), 0.0F, 1.0e-2F);
}

TEST_F(HandleTest, ALaidOutEntityResizesThroughItsLayoutItemAndDoesNotMove) {
  const flecs::entity row = spawn(root, Transform2D{.position = {100, 100}},
                                  LayoutContainer{.direction = LayoutDirection::Row, .gap = 10});
  const flecs::entity box = spawn(row, BoxVisual{}, LayoutItem{SizeRule::fixed(60), SizeRule::fixed(30)});
  const flecs::entity next = spawn(row, BoxVisual{}, LayoutItem{SizeRule::fixed(20), SizeRule::fixed(20)});
  selectAndShow(box);
  EXPECT_FALSE(dev::handlePosition(ui, dev::Handle::Move));  // layout places it (D10)
  EXPECT_TRUE(dev::handlePosition(ui, dev::Handle::Rotate));

  drag(handle(dev::Handle::Right), handle(dev::Handle::Right) + glm::vec2{25, 0});
  EXPECT_EQ(box.get<LayoutItem>().width, SizeRule::fixed(85));
  EXPECT_EQ(box.get<LayoutItem>().height, SizeRule::fixed(30));
  EXPECT_EQ(box.get<LayoutRect>().size, (glm::vec2{85, 30}));
  EXPECT_EQ(next.get<Transform2D>().position.x, 95.0F);  // the row laid out again
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Resize Box");
  dev::undoStack(ui)->undo();
  frame();
  EXPECT_EQ(box.get<LayoutItem>().width, SizeRule::fixed(60));
  EXPECT_EQ(box.get<LayoutRect>().size.x, 60.0F);

  // A press inside it selects (here: steps up to the row), it never moves it.
  const glm::vec2 inside{130, 115};
  click(inside);
  click(inside);
  EXPECT_EQ(dev::selected(ui), row);
  EXPECT_EQ(box.get<Transform2D>().position, (glm::vec2{0, 0}));

  // Alt swaps resizing for scaling.
  dev::select(ui, box);
  frame();
  frame();
  const glm::vec2 anchor = handle(dev::Handle::TopLeft);
  drag(handle(dev::Handle::BottomRight), anchor + ((handle(dev::Handle::BottomRight) - anchor) * 1.5F), {.alt = true});
  EXPECT_NEAR(box.get<Transform2D>().scale.x, 1.5F, 1.0e-3F);
  EXPECT_EQ(box.get<LayoutItem>().width, SizeRule::fixed(60));
}

TEST_F(HandleTest, AFreePanelWithALayoutSizeResizesAndKeepsItsOppositeEdge) {
  const flecs::entity panel = spawn(root, Transform2D{.position = {100, 100}}, BoxVisual{},
                                    LayoutContainer{}, LayoutItem{SizeRule::fixed(200), SizeRule::fixed(100)});
  selectAndShow(panel);
  EXPECT_TRUE(dev::handlePosition(ui, dev::Handle::Move));  // no layout places it
  const glm::vec2 right = handle(dev::Handle::Right);
  drag(handle(dev::Handle::Left), handle(dev::Handle::Left) - glm::vec2{30, 0});
  EXPECT_EQ(panel.get<LayoutItem>().width, SizeRule::fixed(230));
  EXPECT_EQ(panel.get<Transform2D>().scale, (glm::vec2{1, 1}));  // resized, not scaled
  EXPECT_NEAR(panel.get<Transform2D>().position.x, 70.0F, 1.0e-3F);
  frame();
  EXPECT_NEAR(glm::distance(handle(dev::Handle::Right), right), 0.0F, 1.0e-3F);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Resize Column");
  dev::undoStack(ui)->undo();  // one step: the size and the position
  EXPECT_EQ(panel.get<LayoutItem>().width, SizeRule::fixed(200));
  EXPECT_NEAR(panel.get<Transform2D>().position.x, 100.0F, 1.0e-3F);
  // Alt scales it.
  frame();
  const glm::vec2 corner = handle(dev::Handle::BottomRight);
  drag(corner, corner + glm::vec2{100, 50}, {.alt = true});
  EXPECT_NEAR(panel.get<Transform2D>().scale.x, 1.5F, 1.0e-3F);
  EXPECT_EQ(panel.get<LayoutItem>().width, SizeRule::fixed(200));
}

TEST_F(HandleTest, ResizingKeepsTheKindOfEachRule) {
  const flecs::entity column =
      spawn(root, Transform2D{.position = {100, 100}}, LayoutContainer{}, LayoutItem{SizeRule::fixed(400), SizeRule::fixed(300)});
  const flecs::entity percent = spawn(column, BoxVisual{}, LayoutItem{SizeRule::percent(25), SizeRule::fixed(40)});
  const flecs::entity grow = spawn(column, BoxVisual{}, LayoutItem{SizeRule::grow(), SizeRule::fixed(40)});
  const flecs::entity fit = spawn(column, BoxVisual{}, LayoutContainer{.padding = glm::vec4{30.0F}});  // fit: 60 x 60

  // A percent rule stays a percent: 100 px of 400 become 150 px, 37.5 percent.
  selectAndShow(percent);
  EXPECT_EQ(percent.get<LayoutRect>().size.x, 100.0F);
  drag(handle(dev::Handle::Right), handle(dev::Handle::Right) + glm::vec2{50, 0});
  EXPECT_EQ(percent.get<LayoutItem>().width, SizeRule::percent(37.5F));
  EXPECT_EQ(percent.get<LayoutRect>().size.x, 150.0F);

  // A grow width is never turned into a size: the right edge changes nothing (no undo
  // step), a corner only the fixed height.
  dev::select(ui, grow);
  frame();
  frame();
  EXPECT_EQ(dev::handleRules(grow, root).resizable, (glm::bvec2{false, true}));
  const std::string before = dev::undoStack(ui)->undoLabel().get();
  drag(handle(dev::Handle::Right), handle(dev::Handle::Right) - glm::vec2{50, 0});
  EXPECT_EQ(grow.get<LayoutItem>().width, SizeRule::grow());
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), before);
  drag(handle(dev::Handle::BottomRight), handle(dev::Handle::BottomRight) + glm::vec2{-50, 20});
  EXPECT_EQ(grow.get<LayoutItem>().width, SizeRule::grow());
  EXPECT_EQ(grow.get<LayoutItem>().height, SizeRule::fixed(60));

  // Without a LayoutItem (fit x fit) nothing is resized and none is added; Alt scales.
  dev::select(ui, fit);
  frame();
  frame();
  drag(handle(dev::Handle::BottomRight), handle(dev::Handle::BottomRight) + glm::vec2{20, 20});
  EXPECT_FALSE(fit.has<LayoutItem>());
  EXPECT_EQ(fit.get<Transform2D>().scale, (glm::vec2{1, 1}));
  const glm::vec2 anchor = handle(dev::Handle::TopLeft);
  drag(handle(dev::Handle::BottomRight), anchor + ((handle(dev::Handle::BottomRight) - anchor) * 2.0F), {.alt = true});
  EXPECT_NEAR(fit.get<Transform2D>().scale.x, 2.0F, 1.0e-3F);
}

TEST_F(HandleTest, AFreeEntityTurnsAboutItsPivotWhichCanBeDragged) {
  // A panel's origin is its top-left corner; its pivot starts at its center.
  const flecs::entity panel = spawn(root, Transform2D{.position = {200, 200}}, BoxVisual{}, LayoutContainer{},
                                    LayoutItem{SizeRule::fixed(100), SizeRule::fixed(60)});
  selectAndShow(panel);
  const glm::vec2 center{250, 230};
  EXPECT_EQ(handle(dev::Handle::Pivot), center);
  const auto quarterTurn = [&](glm::vec2 pivot) {
    const glm::vec2 from = handle(dev::Handle::Rotate);
    frame({}, {.position = from, .primaryDown = true, .inside = true});
    for (const float angle : {kPi * 0.25F, kPi * 0.5F}) {
      frame({}, {.position = pivot + turned(from - pivot, angle), .primaryDown = true, .inside = true});
    }
    frame({}, {.position = pivot + turned(from - pivot, kPi * 0.5F), .inside = true});
    frame();
  };
  quarterTurn(center);
  EXPECT_NEAR(panel.get<Transform2D>().rotation, kPi * 0.5F, 1.0e-4F);
  EXPECT_NEAR(glm::distance(handle(dev::Handle::Move), center), 0.0F, 1.0e-3F);  // turned in place
  EXPECT_NEAR(glm::distance(panel.get<Transform2D>().position, glm::vec2{280, 180}), 0.0F, 1.0e-3F);
  dev::undoStack(ui)->undo();  // the turn and the position, one step
  EXPECT_EQ(panel.get<Transform2D>().position, (glm::vec2{200, 200}));
  EXPECT_EQ(panel.get<Transform2D>().rotation, 0.0F);
  frame();

  // Dragged near a corner it snaps there (no undo step: it is the Inspector's); the panel
  // then turns about that corner.
  const std::string before = dev::undoStack(ui)->undoLabel().get();
  drag(center, glm::vec2{203, 202});
  EXPECT_EQ(handle(dev::Handle::Pivot), (glm::vec2{200, 200}));
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), before);
  EXPECT_EQ(dev::selected(ui), panel);
  quarterTurn({200, 200});
  EXPECT_NEAR(glm::distance(panel.get<Transform2D>().position, glm::vec2{200, 200}), 0.0F, 1.0e-3F);
  EXPECT_NEAR(glm::distance(handle(dev::Handle::TopLeft), glm::vec2{200, 200}), 0.0F, 1.0e-3F);

  // An entity a layout places turns about its origin: its pivot stays there.
  const flecs::entity item = spawn(panel, BoxVisual{}, LayoutItem{SizeRule::fixed(60), SizeRule::fixed(50)});
  dev::select(ui, item);
  frame();
  frame();
  EXPECT_NEAR(glm::distance(handle(dev::Handle::Pivot), handle(dev::Handle::TopLeft)), 0.0F, 1.0e-3F);
}

// An image without size rules, as one dropped into a container is: its own size changes.
TEST_F(HandleTest, ALaidOutImageResizesThroughItsOwnSize) {
  const flecs::entity row = spawn(root, Transform2D{.position = {100, 100}, .rotation = 0.5F, .scale = {2, 2}},
                                  LayoutContainer{.direction = LayoutDirection::Row, .gap = 10});
  const flecs::entity image = spawn(row, ImageVisual{.size = {80, 40}});
  const flecs::entity next = spawn(row, BoxVisual{}, LayoutItem{SizeRule::fixed(20), SizeRule::fixed(20)});
  selectAndShow(image);
  EXPECT_EQ(dev::handleRules(image, root).resizable, (glm::bvec2{true, true}));
  // 30 of its own pixels along its turned right edge, at scale 2.
  const glm::vec2 right = handle(dev::Handle::Right);
  drag(right, right + turned({60, 0}, 0.5F));
  EXPECT_EQ(image.get<ImageVisual>().size, (glm::vec2{110, 40}));
  EXPECT_EQ(image.get<LayoutRect>().size, (glm::vec2{110, 40}));
  EXPECT_FALSE(image.has<LayoutItem>());
  EXPECT_EQ(image.get<Transform2D>().scale, (glm::vec2{1, 1}));
  EXPECT_EQ(next.get<Transform2D>().position.x, 120.0F);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Resize Image");
  dev::undoStack(ui)->undo();
  frame();
  EXPECT_EQ(image.get<ImageVisual>().size, (glm::vec2{80, 40}));
  EXPECT_FALSE(dev::undoStack(ui)->canUndo().get());
  dev::undoStack(ui)->redo();
  EXPECT_EQ(image.get<ImageVisual>().size, (glm::vec2{110, 40}));
  dev::undoStack(ui)->undo();
  frame();
  frame();
  // Shift keeps the proportions, and it gets smaller too, never to nothing (0 x 0 is the
  // image's pixel size).
  const glm::vec2 corner = handle(dev::Handle::BottomRight);
  drag(corner, corner - turned({80, 40}, 0.5F), {.shift = true});
  EXPECT_EQ(image.get<ImageVisual>().size, (glm::vec2{40, 20}));
  const glm::vec2 smaller = handle(dev::Handle::BottomRight);
  drag(smaller, smaller - turned({500, 500}, 0.5F));
  EXPECT_EQ(image.get<ImageVisual>().size, (glm::vec2{1, 1}));
}

TEST_F(HandleTest, AFreeImageResizesAndKeepsItsOppositeCorner) {
  for (const glm::vec2 pivot : {glm::vec2{0.5F}, glm::vec2{0.0F, 1.0F}}) {
    const flecs::entity image = spawn(root, Transform2D{.position = {300, 250}, .rotation = 0.6F, .scale = {1.5F, 1.5F}},
                                      ImageVisual{.size = {100, 60}, .pivot = pivot});
    selectAndShow(image);
    const glm::vec2 anchor = handle(dev::Handle::TopLeft);
    const glm::vec2 corner = handle(dev::Handle::BottomRight);
    drag(corner, corner + turned({30, 45}, 0.6F));
    EXPECT_EQ(image.get<ImageVisual>().size, (glm::vec2{120, 90}));
    EXPECT_EQ(image.get<Transform2D>().scale, (glm::vec2{1.5F, 1.5F}));
    frame();
    EXPECT_NEAR(glm::distance(handle(dev::Handle::TopLeft), anchor), 0.0F, 1.0e-2F);
    dev::undoStack(ui)->undo();  // one step: the size and the position
    EXPECT_EQ(image.get<ImageVisual>().size, (glm::vec2{100, 60}));
    EXPECT_EQ(image.get<Transform2D>().position, (glm::vec2{300, 250}));
    // Shift: one factor, from the opposite corner.
    frame();
    frame();
    drag(handle(dev::Handle::BottomRight), anchor + ((corner - anchor) * 1.5F), {.shift = true});
    EXPECT_EQ(image.get<ImageVisual>().size, (glm::vec2{150, 90}));
    dev::undoStack(ui)->undo();
    // Alt still scales.
    frame();
    frame();
    drag(corner, anchor + ((corner - anchor) * 2.0F), {.alt = true});
    EXPECT_NEAR(image.get<Transform2D>().scale.x, 3.0F, 1.0e-3F);
    EXPECT_EQ(image.get<ImageVisual>().size, (glm::vec2{100, 60}));
    image.destruct();
  }
}

TEST_F(HandleTest, AnImagesRulesAndItsContainerDecideWhatAResizeChanges) {
  const flecs::entity column =
      spawn(root, Transform2D{.position = {100, 100}}, LayoutContainer{.align = LayoutAlign::Stretch},
            LayoutItem{SizeRule::fixed(300), SizeRule::fixed(300)});
  // Stretched to the column's width: its own width does not show.
  const flecs::entity stretched = spawn(column, ImageVisual{.size = {80, 40}});
  selectAndShow(stretched);
  EXPECT_EQ(stretched.get<LayoutRect>().size, (glm::vec2{300, 40}));
  EXPECT_EQ(dev::handleRules(stretched, root).resizable, (glm::bvec2{false, true}));
  drag(handle(dev::Handle::BottomRight), handle(dev::Handle::BottomRight) + glm::vec2{20, 25});
  EXPECT_EQ(stretched.get<ImageVisual>().size, (glm::vec2{80, 65}));
  // A size rule stays the one that changes; below the image's own size that follows, or
  // layout would keep the image from getting smaller.
  const flecs::entity fixed =
      spawn(column, ImageVisual{.size = {80, 40}}, LayoutItem{SizeRule::fixed(120), SizeRule::fit()});
  selectAndShow(fixed);
  drag(handle(dev::Handle::Right), handle(dev::Handle::Right) - glm::vec2{20, 0});
  EXPECT_EQ(fixed.get<LayoutItem>().width, SizeRule::fixed(100));
  EXPECT_EQ(fixed.get<ImageVisual>().size, (glm::vec2{80, 40}));
  frame();
  drag(handle(dev::Handle::Right), handle(dev::Handle::Right) - glm::vec2{70, 0});
  EXPECT_EQ(fixed.get<LayoutItem>().width, SizeRule::fixed(30));
  EXPECT_EQ(fixed.get<LayoutRect>().size, (glm::vec2{30, 40}));
  dev::undoStack(ui)->undo();
  frame();
  EXPECT_EQ(fixed.get<ImageVisual>().size, (glm::vec2{80, 40}));
  EXPECT_EQ(fixed.get<LayoutRect>().size, (glm::vec2{100, 40}));
  // An image that grows is layout's.
  const flecs::entity grow = spawn(column, ImageVisual{.size = {80, 40}}, LayoutItem{SizeRule::grow(), SizeRule::grow()});
  EXPECT_EQ((selectAndShow(grow), dev::handleRules(grow, root).resizable), (glm::bvec2{false, false}));
}

TEST_F(HandleTest, EscapeGivesAnImageItsSizeBack) {
  const flecs::entity row = spawn(root, Transform2D{.position = {100, 100}}, LayoutContainer{});
  const flecs::entity image = spawn(row, ImageVisual{.size = {80, 40}});
  selectAndShow(image);
  const glm::vec2 right = handle(dev::Handle::Right);
  frame({}, {.position = right, .primaryDown = true, .inside = true});
  frame({}, {.position = right + glm::vec2{30, 0}, .primaryDown = true, .inside = true});
  frame({}, {.position = right + glm::vec2{30, 0}, .primaryDown = true, .inside = true});
  EXPECT_EQ(dev::handleReadout(ui), "110 \xC3\x97 40");
  frame({press(Key::Escape)}, {.position = right + glm::vec2{30, 0}, .primaryDown = true, .inside = true});
  EXPECT_EQ(image.get<ImageVisual>().size, (glm::vec2{80, 40}));
  EXPECT_EQ(image.get<LayoutRect>().size, (glm::vec2{80, 40}));
  frame({}, {.inside = true});
  EXPECT_FALSE(dev::undoStack(ui)->canUndo().get());
}

TEST_F(HandleTest, ShiftKeepsTheProportionsWhenResizing) {
  const flecs::entity panel = spawn(root, Transform2D{.position = {100, 100}}, BoxVisual{}, LayoutContainer{},
                                    LayoutItem{SizeRule::fixed(200), SizeRule::fixed(100)});
  selectAndShow(panel);
  // A corner: along the diagonal from the opposite corner.
  drag(handle(dev::Handle::BottomRight), {400, 250}, {.shift = true});
  EXPECT_EQ(panel.get<LayoutItem>().width, SizeRule::fixed(300));
  EXPECT_EQ(panel.get<LayoutItem>().height, SizeRule::fixed(150));
  EXPECT_EQ(panel.get<Transform2D>().position, (glm::vec2{100, 100}));
  // An edge: the other axis grows from its middle.
  frame();
  drag(handle(dev::Handle::Right), handle(dev::Handle::Right) + glm::vec2{100, 0}, {.shift = true});
  EXPECT_EQ(panel.get<LayoutItem>().width, SizeRule::fixed(400));
  EXPECT_EQ(panel.get<LayoutItem>().height, SizeRule::fixed(200));
  EXPECT_NEAR(glm::distance(panel.get<Transform2D>().position, glm::vec2{100, 75}), 0.0F, 1.0e-3F);
}

TEST_F(HandleTest, EscapeCancelsADragAsIfItHadNotBeen) {
  int escapes = 0;
  root.observe<KeyInput>([&](KeyInput& input) { escapes += input.event.key == Key::Escape ? 1 : 0; });
  const flecs::entity parent = spawn(root, Transform2D{.position = {300, 200}, .rotation = 0.4F});
  const flecs::entity box = spawn(parent, Transform2D{.position = {10, 0}, .rotation = 0.2F}, BoxVisual{.size = {80, 40}});
  const flecs::entity column = spawn(root, Transform2D{.position = {100, 400}}, BoxVisual{}, LayoutContainer{},
                                     LayoutItem{SizeRule::fixed(100), SizeRule::fixed(60)});
  dev::setSelectMode(ui, true);
  const Transform2D before = box.get<Transform2D>();
  // Held at `from`, dragged by `by`, Escape there, then on and released.
  const auto cancel = [&](glm::vec2 from, glm::vec2 by) {
    frame({}, {.position = from, .primaryDown = true, .inside = true});
    frame({}, {.position = from + by, .primaryDown = true, .inside = true});
    EXPECT_NE(dev::handleReadout(ui), "");
    frame({press(Key::Escape)}, {.position = from + by, .primaryDown = true, .inside = true});
    EXPECT_EQ(dev::handleReadout(ui), "");
    frame({}, {.position = from + (by * 2.0F), .primaryDown = true, .inside = true});
    frame({}, {.position = from + (by * 2.0F), .inside = true});
  };
  selectAndShow(box);
  for (const dev::Handle which : {dev::Handle::BottomRight, dev::Handle::Rotate, dev::Handle::Move}) {
    const glm::vec2 from = handle(which) + (which == dev::Handle::Move ? glm::vec2{15, 5} : glm::vec2{0.0F});
    cancel(from, {30, 25});
    EXPECT_EQ(box.get<Transform2D>().position, before.position);
    EXPECT_EQ(box.get<Transform2D>().rotation, before.rotation);
    EXPECT_EQ(box.get<Transform2D>().scale, before.scale);
    EXPECT_EQ(dev::selected(ui), box) << "the release is no click";
  }
  selectAndShow(column);
  cancel(handle(dev::Handle::Right), {40, 0});
  EXPECT_EQ(column.get<LayoutItem>().width, SizeRule::fixed(100));
  EXPECT_EQ(column.get<LayoutRect>().size, (glm::vec2{100, 60}));
  EXPECT_FALSE(dev::undoStack(ui)->canUndo().get());
  EXPECT_EQ(escapes, 0) << "the application sees nothing of it";
  // Nothing dragged: Escape is the application's again, and the next drag works.
  frame({press(Key::Escape)}, {.inside = true});
  EXPECT_EQ(escapes, 1);
  const glm::vec2 right = handle(dev::Handle::Right);
  drag(right, right + glm::vec2{40, 0});
  EXPECT_EQ(column.get<LayoutItem>().width, SizeRule::fixed(140));
}

TEST_F(HandleTest, EscapePutsThePivotBack) {
  const flecs::entity box = spawn(root, Transform2D{.position = {300, 200}}, BoxVisual{.size = {200, 100}});
  dev::setSelectMode(ui, true);
  selectAndShow(box);
  const glm::vec2 pivot = handle(dev::Handle::Pivot);
  frame({}, {.position = pivot, .primaryDown = true, .inside = true});
  frame({}, {.position = pivot + glm::vec2{40, 20}, .primaryDown = true, .inside = true});
  EXPECT_NE(handle(dev::Handle::Pivot), pivot);
  frame({press(Key::Escape)}, {.position = pivot + glm::vec2{40, 20}, .primaryDown = true, .inside = true});
  EXPECT_EQ(handle(dev::Handle::Pivot), pivot);
}

TEST_F(HandleTest, ALabelSaysWhatADragMakes) {
  const flecs::entity box = spawn(root, Transform2D{.position = {300, 200}}, BoxVisual{.size = {200, 100}});
  const flecs::entity column = spawn(root, Transform2D{.position = {100, 400}}, BoxVisual{}, LayoutContainer{},
                                     LayoutItem{.width = SizeRule::fixed(100), .height = SizeRule::fixed(60), .minSize = {80, 0}});
  dev::setSelectMode(ui, true);
  const auto during = [&](glm::vec2 from, glm::vec2 to, KeyModifiers modifiers = {}) {
    frame({}, {.position = from, .primaryDown = true, .inside = true, .modifiers = modifiers});
    frame({}, {.position = to, .primaryDown = true, .inside = true, .modifiers = modifiers});
    std::string text = dev::handleReadout(ui);
    frame({}, {.position = to, .inside = true, .modifiers = modifiers});
    EXPECT_EQ(dev::handleReadout(ui), "") << "gone with the drag";
    dev::undoStack(ui)->undo();
    frame();
    frame();
    return text;
  };
  selectAndShow(box);
  EXPECT_EQ(dev::handleReadout(ui), "");
  const glm::vec2 grip = handle(dev::Handle::Move) + glm::vec2{50, 20};
  EXPECT_EQ(during(grip, grip + glm::vec2{12.5F, -7}), "312.5, 193");
  EXPECT_EQ(during(grip, grip + glm::vec2{1, 1}), "") << "not a move yet";
  const glm::vec2 right = handle(dev::Handle::Right);
  EXPECT_EQ(during(right, right + glm::vec2{100, 0}), "150% \xC3\x97 100%");
  EXPECT_EQ(during(right, right + glm::vec2{100, 0}, {.shift = true}), "150%");
  const glm::vec2 pivot = handle(dev::Handle::Pivot);
  const glm::vec2 arm = handle(dev::Handle::Rotate) - pivot;
  EXPECT_EQ(during(pivot + arm, pivot + turned(arm, kPi / 4.0F)), "45\xC2\xB0");
  EXPECT_EQ(during(pivot + arm, pivot + turned(arm, -kPi / 6.0F)), "-30\xC2\xB0");
  selectAndShow(column);
  const glm::vec2 edge = handle(dev::Handle::Right);
  EXPECT_EQ(during(edge, edge + glm::vec2{25, 0}), "125 \xC3\x97 60");
  EXPECT_EQ(during(edge, edge - glm::vec2{50, 0}), "80 \xC3\x97 60") << "the size it really gets";
}

TEST_F(HandleTest, InSelectModeArrowKeysMoveTheSelectionByScreenPixels) {
  int keys = 0;
  root.observe<KeyInput>([&](KeyInput&) { ++keys; });
  // Turned a quarter and doubled: a pixel to the right on screen is half a unit up its y axis.
  const flecs::entity parent = spawn(root, Transform2D{.position = {400, 300}, .rotation = kPi / 2.0F, .scale = {2, 2}});
  const flecs::entity box = spawn(parent, Transform2D{.position = {10, 0}}, BoxVisual{.size = {40, 20}});
  const flecs::entity row = spawn(root, Transform2D{}, LayoutContainer{}, LayoutItem{SizeRule::fixed(100), SizeRule::fixed(60)});
  const flecs::entity placed = spawn(row, BoxVisual{}, LayoutItem{SizeRule::fixed(20), SizeRule::fixed(20)});
  selectAndShow(box);
  dev::setSelectMode(ui, false);
  const glm::vec2 at{box.get<WorldTransform2D>().matrix[2]};
  const auto moved = [&] { return glm::vec2{box.get<WorldTransform2D>().matrix[2]} - at; };
  frame({press(Key::Right)});
  EXPECT_NEAR(glm::distance(moved(), glm::vec2{0.0F}), 0.0F, 1.0e-3F) << "outside select mode keys are the application's";
  EXPECT_EQ(keys, 1);

  dev::setSelectMode(ui, true);
  frame({press(Key::Right)});
  frame();
  EXPECT_NEAR(glm::distance(moved(), glm::vec2{1, 0}), 0.0F, 1.0e-3F);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Move Box");
  // A held key is one step, a new press another; Shift goes by ten.
  const KeyEvent down{.key = Key::Down, .action = KeyAction::Press, .modifiers = {.shift = true}};
  KeyEvent held = down;
  held.action = KeyAction::Repeat;
  frame({down});
  frame({held, held});
  frame();
  EXPECT_NEAR(glm::distance(moved(), glm::vec2{1, 30}), 0.0F, 1.0e-3F);
  EXPECT_EQ(keys, 1);
  dev::undoStack(ui)->undo();
  frame();
  EXPECT_NEAR(glm::distance(moved(), glm::vec2{1, 0}), 0.0F, 1.0e-3F);
  dev::undoStack(ui)->undo();
  frame();
  EXPECT_NEAR(glm::distance(moved(), glm::vec2{0, 0}), 0.0F, 1.0e-3F);
  // One a layout places stays where it is.
  dev::select(ui, placed);
  frame();
  frame({press(Key::Right)});
  frame();
  EXPECT_EQ(placed.get<Transform2D>().position, (glm::vec2{0, 0}));
  EXPECT_FALSE(dev::undoStack(ui)->canUndo().get());
}

// On a small entity the handles lie around it, with room between them; the outline stays on
// it, and dragging one by d changes the entity by d, from where it is.
TEST_F(HandleTest, HandlesLieAroundASmallTurnedAndScaledEntityAndDoNotJump) {
  const float angle = 0.5F;
  const flecs::entity parent = spawn(root, Transform2D{.position = {300, 250}, .rotation = angle, .scale = {2.0F, 2.0F}});
  const flecs::entity dot = spawn(parent, Transform2D{}, BoxVisual{.size = {8, 5}});  // 16 x 10 on screen
  selectAndShow(dot);
  const glm::vec2 topLeft = handle(dev::Handle::TopLeft);
  EXPECT_NEAR(glm::distance(topLeft, handle(dev::Handle::TopRight)), 44.0F, 1.0e-2F);
  EXPECT_NEAR(glm::distance(topLeft, handle(dev::Handle::BottomLeft)), 44.0F, 1.0e-2F);
  EXPECT_NEAR(glm::distance((topLeft + handle(dev::Handle::BottomRight)) * 0.5F, glm::vec2(300, 250)), 0.0F, 1.0e-2F)
      << "about the entity's center";
  EXPECT_NEAR(glm::distance(topLeft, glm::vec2(300, 250) + turned({-22, -22}, angle)), 0.0F, 1.0e-2F) << "turned with it";

  // Alt or not, a box scales. A tiny drag is a tiny change (a jump would nearly triple it).
  const glm::vec2 right = handle(dev::Handle::Right);
  drag(right, right + turned({1.6F, 0}, angle));
  EXPECT_NEAR(dot.get<Transform2D>().scale.x, 1.1F, 1.0e-3F);
  EXPECT_NEAR(dot.get<Transform2D>().scale.y, 1.0F, 1.0e-3F);
  dev::undoStack(ui)->undo();
  frame();
  const glm::vec2 corner = handle(dev::Handle::BottomRight);
  drag(corner, corner + turned({8, 5}, angle), {.shift = true});  // half as large again
  EXPECT_NEAR(dot.get<Transform2D>().scale.x, 1.5F, 1.0e-3F);
  EXPECT_NEAR(dot.get<Transform2D>().scale.y, 1.5F, 1.0e-3F);
}

TEST_F(HandleTest, ASmallEntityIsMovedByItsMiddle) {
  const flecs::entity dot =
      spawn(root, Transform2D{.position = {300, 250}, .rotation = 0.7F}, BoxVisual{.size = {10, 10}});
  selectAndShow(dot);
  drag({300, 250}, {330, 240});  // on the pivot, which would leave nothing to press
  EXPECT_NEAR(dot.get<Transform2D>().position.x, 330.0F, 1.0e-2F);
  EXPECT_NEAR(dot.get<Transform2D>().position.y, 240.0F, 1.0e-2F);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Move Box");
}

TEST_F(HandleTest, ResizingASmallPanelWithShiftStartsAtItsSize) {
  const flecs::entity panel =
      spawn(root, floatingAt({200, 200}), LayoutContainer{}, BoxVisual{}, LayoutItem{SizeRule::fixed(20), SizeRule::fixed(10)});
  selectAndShow(panel);
  const glm::vec2 corner = handle(dev::Handle::BottomRight);
  drag(corner, corner + glm::vec2{20, 10}, {.shift = true});
  EXPECT_EQ(panel.get<LayoutRect>().size, glm::vec2(40, 20));
}

TEST_F(HandleTest, HandlesWorkOutsideSelectModeAndWindowsHaveNone) {
  const flecs::entity box = spawn(root, Transform2D{.position = {200, 200}}, BoxVisual{.size = {40, 40}}, Interactive{});
  int clicks = 0;
  box.observe<Click>([&](Click&) { ++clicks; });
  selectAndShow(box);
  dev::setSelectMode(ui, false);
  frame();
  // The area belongs to the application now: a click reaches it and nothing moves.
  click({200, 200});
  EXPECT_EQ(clicks, 1);
  EXPECT_EQ(box.get<Transform2D>().position, (glm::vec2{200, 200}));
  // The handles are the Inspector's: the application sees nothing of a drag of one.
  const glm::vec2 corner = handle(dev::Handle::BottomRight);
  drag(corner, corner + glm::vec2{20, 20});
  EXPECT_NEAR(box.get<Transform2D>().scale.x, 1.5F, 1.0e-3F);
  EXPECT_EQ(clicks, 1);
  EXPECT_FALSE(box.has<Hovered>());

  // The application's root is outlined only.
  dev::select(ui, root);
  frame();
  frame();
  EXPECT_FALSE(dev::handlePosition(ui, dev::Handle::Rotate));
  EXPECT_FALSE(dev::handlePosition(ui, dev::Handle::Move));
}

TEST_F(HandleTest, ThePointerShowsWhatAHandleDoesOnATurnedEntity) {
  // An eighth of a turn: what resizes sideways goes down to the right on screen. Flat and
  // stretched, a corner is still a corner.
  const flecs::entity box = spawn(root, Transform2D{.position = {400, 300}, .rotation = kPi / 4.0F, .scale = {3, 1}},
                                  BoxVisual{.size = {60, 60}}, Interactive{}, PointerCursor{PointerShape::Hand});
  selectAndShow(box);
  const auto shapeAt = [&](glm::vec2 at, KeyModifiers modifiers = {}) {
    frame({}, {.position = at, .inside = true, .modifiers = modifiers});
    return ui.pointerShape();
  };
  EXPECT_EQ(shapeAt(handle(dev::Handle::Right)), PointerShape::ResizeDownRight);
  EXPECT_EQ(shapeAt(handle(dev::Handle::Top)), PointerShape::ResizeDownLeft);
  EXPECT_EQ(shapeAt(handle(dev::Handle::BottomRight)), PointerShape::ResizeVertical);
  EXPECT_EQ(shapeAt(handle(dev::Handle::TopRight)), PointerShape::ResizeHorizontal);
  EXPECT_EQ(shapeAt(handle(dev::Handle::Rotate)), PointerShape::Crosshair);
  EXPECT_EQ(shapeAt(handle(dev::Handle::Pivot)), PointerShape::Move);
  const glm::vec2 inside = handle(dev::Handle::Move) + turned({40, 0}, kPi / 4.0F);
  EXPECT_EQ(shapeAt(inside), PointerShape::Move);
  // In its upright bounds, but not on it: select mode has the arrow.
  EXPECT_EQ(shapeAt(handle(dev::Handle::Move) + glm::vec2{60, -60}), PointerShape::Arrow);

  // A drag keeps its shape wherever the pointer goes.
  const glm::vec2 right = handle(dev::Handle::Right);
  frame({}, {.position = right, .primaryDown = true, .inside = true});
  frame({}, {.position = {5, 5}, .primaryDown = true, .inside = true});
  EXPECT_EQ(ui.pointerShape(), PointerShape::ResizeDownRight);
  frame({press(Key::Escape)}, {.position = {5, 5}, .primaryDown = true, .inside = true});
  frame({}, {.position = {5, 5}, .inside = true});
  EXPECT_EQ(ui.pointerShape(), PointerShape::Arrow);

  // Outside select mode the entity is the application's again, the handles around it are not.
  dev::setSelectMode(ui, false);
  frame();
  EXPECT_EQ(shapeAt(inside), PointerShape::Hand);
  EXPECT_EQ(shapeAt(handle(dev::Handle::Rotate)), PointerShape::Crosshair);
  EXPECT_EQ(shapeAt({5, 5}), PointerShape::Arrow);
  // What the application holds keeps its shape across them.
  frame({}, {.position = inside, .primaryDown = true, .inside = true});
  frame({}, {.position = handle(dev::Handle::Rotate), .primaryDown = true, .inside = true});
  EXPECT_EQ(ui.pointerShape(), PointerShape::Hand);
  frame({}, {.position = {5, 5}, .inside = true});
  dev::setEnabled(ui, false);
  frame();
  EXPECT_EQ(shapeAt({5, 5}), PointerShape::Arrow);
}

TEST_F(HandleTest, ThePointerShowsWhichAxesAResizeChanges) {
  const flecs::entity row = spawn(root, Transform2D{.position = {200, 200}}, LayoutContainer{.align = LayoutAlign::Start},
                                  LayoutItem{SizeRule::fixed(300), SizeRule::fixed(200)});
  const flecs::entity box = spawn(row, BoxVisual{}, LayoutItem{SizeRule::fixed(100), SizeRule::grow()});
  selectAndShow(box);
  const auto shapeAt = [&](dev::Handle which, KeyModifiers modifiers = {}) {
    frame({}, {.position = handle(which), .inside = true, .modifiers = modifiers});
    return ui.pointerShape();
  };
  EXPECT_EQ(shapeAt(dev::Handle::Right), PointerShape::ResizeHorizontal);
  EXPECT_EQ(shapeAt(dev::Handle::BottomRight), PointerShape::ResizeHorizontal) << "its height grows by itself";
  EXPECT_EQ(shapeAt(dev::Handle::Bottom), PointerShape::NotAllowed) << "hollow";
  EXPECT_EQ(shapeAt(dev::Handle::Bottom, {.alt = true}), PointerShape::ResizeVertical) << "Alt scales";
  EXPECT_EQ(shapeAt(dev::Handle::BottomRight, {.alt = true}), PointerShape::ResizeDownRight);
}

TEST_F(HandleTest, TheHoverOutlineLeavesTheHandlesAlone) {
  const flecs::entity back = spawn(root, Transform2D{.position = {200, 200}}, BoxVisual{.size = {300, 300}});
  const flecs::entity box = spawn(back, Transform2D{}, BoxVisual{.size = {40, 40}});
  selectAndShow(box);
  frame({}, {.position = {212, 212}, .inside = true});  // beside the pivot in its center
  EXPECT_EQ(dev::hovered(ui), box);
  frame({}, {.position = handle(dev::Handle::Rotate), .inside = true});  // over the back box
  EXPECT_FALSE(dev::hovered(ui).is_valid());
}

// --- Several entities ---

class SeveralHandlesTest : public HandleTest {
 protected:
  void selectAll(const std::vector<flecs::entity>& entities) {
    dev::setEnabled(ui, true);
    dev::selectSeveral(ui, entities);
    frame();
    frame();
  }
  static glm::vec2 on(flecs::entity e, glm::vec2 local = {}) {
    return glm::vec2{e.get<WorldTransform2D>().matrix * glm::vec3{local, 1}};
  }
  static void expectAt(flecs::entity e, glm::vec2 place, float within = 1.0e-2F) {
    EXPECT_NEAR(glm::distance(on(e), place), 0.0F, within) << on(e).x << ", " << on(e).y;
  }
  std::size_t steps() { return dev::undoStack(ui)->undoCount(); }

  // In a turned and doubled parent, in a mirrored one, and turned itself.
  flecs::entity turnedParent = spawn(root, Transform2D{.position = {300, 200}, .rotation = 0.7F, .scale = {2, 2}});
  flecs::entity mirror = spawn(root, Transform2D{.position = {500, 300}, .rotation = 0.2F, .scale = {-1, 1}});
  flecs::entity a = spawn(turnedParent, Transform2D{.position = {10, 5}, .rotation = 0.3F}, BoxVisual{.size = {30, 20}});
  flecs::entity b = spawn(mirror, Transform2D{.position = {20, 10}}, BoxVisual{.size = {40, 20}});
  flecs::entity c = spawn(root, Transform2D{.position = {400, 420}, .rotation = -0.4F}, BoxVisual{.size = {50, 30}});
};

TEST_F(SeveralHandlesTest, OneFrameAroundAllMovesThemTogetherWhateverTheirParents) {
  selectAll({a, b, c});
  const glm::vec2 center = handle(dev::Handle::Move);
  EXPECT_EQ(handle(dev::Handle::Pivot), center);
  EXPECT_FALSE(dev::handlePosition(ui, dev::Handle::Top)) << "a group is not stretched";
  const std::vector<glm::vec2> before{on(a), on(b), on(c)};
  drag(center, center + glm::vec2{30, -20});
  frame();
  expectAt(a, before[0] + glm::vec2{30, -20});
  expectAt(b, before[1] + glm::vec2{30, -20});
  expectAt(c, before[2] + glm::vec2{30, -20});
  EXPECT_NEAR(glm::distance(handle(dev::Handle::Move), center + glm::vec2{30, -20}), 0.0F, 1.0e-2F);
  EXPECT_EQ(steps(), 1U);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Move 3 entities");
  EXPECT_EQ(dev::selectedAll(ui).size(), 3U);
  dev::undoStack(ui)->undo();
  frame();
  expectAt(a, before[0]);
  expectAt(b, before[1]);
  expectAt(c, before[2]);

  // A press in the frame that does not move is a click: one of them.
  click(on(c));
  EXPECT_EQ(dev::selectedAll(ui), std::vector<flecs::entity>{c});
}

TEST_F(SeveralHandlesTest, TheyTurnAboutTheirCommonCenter) {
  selectAll({a, b, c});
  const glm::vec2 center = handle(dev::Handle::Move);
  const std::vector<flecs::entity> all{a, b, c};
  std::vector<glm::vec2> places;
  std::vector<glm::vec2> corners;
  for (const flecs::entity e : all) {
    places.push_back(on(e) - center);
    corners.push_back(on(e, {10, 0}) - center);
  }
  const glm::vec2 arm = handle(dev::Handle::Rotate) - center;
  const float angle = 1.1F;
  drag(center + arm, center + turned(arm, angle));
  frame();
  for (std::size_t i = 0; i < all.size(); ++i) {
    expectAt(all[i], center + turned(places[i], angle), 0.05F);
    EXPECT_NEAR(glm::distance(on(all[i], {10, 0}), center + turned(corners[i], angle)), 0.0F, 0.05F) << i;
  }
  EXPECT_EQ(steps(), 1U);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Turn 3 entities");

  // Escape during the next one: all as they were.
  const float was = b.get<Transform2D>().rotation;
  const glm::vec2 at = handle(dev::Handle::Rotate);
  frame({}, {.position = at, .primaryDown = true, .inside = true});
  frame({}, {.position = at + glm::vec2{60, 60}, .primaryDown = true, .inside = true});
  EXPECT_NE(b.get<Transform2D>().rotation, was);
  frame({press(Key::Escape)}, {.position = at + glm::vec2{60, 60}, .primaryDown = true, .inside = true});
  frame({}, {.position = at, .inside = true});
  EXPECT_EQ(b.get<Transform2D>().rotation, was);
  EXPECT_EQ(steps(), 1U);
  EXPECT_NEAR(glm::distance(handle(dev::Handle::Rotate), at), 0.0F, 1.0e-2F) << "the frame too";
}

TEST_F(SeveralHandlesTest, ACornerScalesThemAboutTheirCommonCenter) {
  selectAll({a, b, c});
  const glm::vec2 center = handle(dev::Handle::Move);
  const std::vector<glm::vec2> before{on(a) - center, on(b) - center, on(c, {25, 15}) - center};
  const glm::vec2 corner = handle(dev::Handle::BottomRight);
  drag(corner, center + ((corner - center) * 1.5F));
  frame();
  expectAt(a, center + (before[0] * 1.5F), 0.05F);
  expectAt(b, center + (before[1] * 1.5F), 0.05F);
  EXPECT_NEAR(glm::distance(on(c, {25, 15}), center + (before[2] * 1.5F)), 0.0F, 0.05F);
  EXPECT_NEAR(b.get<Transform2D>().scale.y, 1.5F, 1.0e-3F);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Scale 3 entities");
  dev::undoStack(ui)->undo();
  EXPECT_EQ(c.get<Transform2D>().scale, glm::vec2{1.0F});
}

TEST_F(SeveralHandlesTest, AChildMovesOnceWithItsParentAndLayoutKeepsWhatItPlaces) {
  const flecs::entity inC = spawn(c, Transform2D{.position = {5, 5}}, BoxVisual{.size = {10, 10}});
  const flecs::entity column = spawn(root, Transform2D{.position = {600, 100}}, LayoutContainer{},
                                     LayoutItem{SizeRule::fixed(100), SizeRule::fixed(100)});
  const flecs::entity laidOut = spawn(column, BoxVisual{.size = {40, 20}}, LayoutItem{SizeRule::fixed(40), SizeRule::fixed(20)});
  selectAll({c, inC, laidOut});
  const glm::vec2 place = on(c);
  const glm::vec2 child = on(inC);
  const glm::vec2 stays = on(laidOut);
  const glm::vec2 grip = handle(dev::Handle::Move);
  frame({}, {.position = grip, .primaryDown = true, .inside = true});
  frame({}, {.position = grip + glm::vec2{10, 40}, .primaryDown = true, .inside = true});
  EXPECT_EQ(dev::handleReadout(ui), "by 10, 40; 1 stays, placed by its layout");
  frame({}, {.position = grip + glm::vec2{10, 40}, .inside = true});
  frame();
  expectAt(c, place + glm::vec2{10, 40});
  expectAt(inC, child + glm::vec2{10, 40});
  EXPECT_EQ(inC.get<Transform2D>().position, (glm::vec2{5, 5}));
  expectAt(laidOut, stays);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Move 1 entity");
}

TEST_F(SeveralHandlesTest, ArrowKeysMoveAllAsOneStepWhileHeld) {
  selectAll({a, b});
  const glm::vec2 one = on(a);
  const glm::vec2 other = on(b);
  frame({press(Key::Right)});
  frame({KeyEvent{.key = Key::Right, .action = KeyAction::Repeat}});
  frame();
  expectAt(a, one + glm::vec2{2, 0});
  expectAt(b, other + glm::vec2{2, 0});
  EXPECT_EQ(steps(), 1U);
  dev::undoStack(ui)->undo();
  frame();
  expectAt(a, one);
  expectAt(b, other);
}

TEST_F(SeveralHandlesTest, InATemplatesPreviewTheTemplatesEntitiesMove) {
  const flecs::entity card = makeTemplate(world, "Card", Transform2D{}, BoxVisual{.size = {200, 100}});
  const flecs::entity one = spawn(card, Transform2D{.position = {20, 20}}, BoxVisual{.size = {30, 20}}, Part{"one"});
  const flecs::entity two = spawn(card, Transform2D{.position = {100, 50}, .rotation = 0.5F}, BoxVisual{.size = {30, 20}}, Part{"two"});
  templateChanged(card);
  const flecs::entity instance = instantiate(root, card);
  selectAll({one, two});
  frame();
  const std::optional<glm::vec2> at = dev::renderViewHandlePosition(ui, dev::Handle::Move);
  const std::optional<glm::mat3> view = dev::renderViewTransform(ui);
  ASSERT_TRUE(at && view);
  const float zoom = glm::length(glm::vec2{(*view)[0]});
  const auto hold = [&](glm::vec2 p, bool down) {  // the pointer of the Inspector's window
    system.made.front()->pointerState = {.position = p, .primaryDown = down, .inside = true};
    frame();
  };
  hold(*at, true);
  hold(*at + (glm::vec2{10, 5} * zoom), true);
  EXPECT_NEAR(one.get<Transform2D>().position.x, 30.0F, 0.01F) << "live";
  hold(*at + (glm::vec2{10, 5} * zoom), false);
  frame();
  EXPECT_NEAR(two.get<Transform2D>().position.y, 55.0F, 0.01F);
  EXPECT_NEAR(part(instance, "one").get<Transform2D>().position.x, 30.0F, 0.01F) << "every instance follows";
  EXPECT_EQ(steps(), 1U);
  dev::undoStack(ui)->undo();
  frame();
  EXPECT_EQ(one.get<Transform2D>().position, (glm::vec2{20, 20}));
  EXPECT_EQ(two.get<Transform2D>().position, (glm::vec2{100, 50}));
}

}  // namespace
}  // namespace plum

#endif
