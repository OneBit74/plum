// SPDX-License-Identifier: MPL-2.0
// The Inspector's render view (the selection drawn on its own, with handles) and the dock its
// panels are in.
#if PLUM_DEV_TOOLS

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "plum/assets/font_cache.hpp"
#include "plum/core/ids.hpp"
#include "plum/dev/inspector_parts.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/settings/settings_store.hpp"
#include "dev_mode_fixture.hpp"
#include "entity_tree.hpp"
#include "handles.hpp"

namespace plum {
namespace {

using ::testing::_;
using testing_support::DevModeTest;
using testing_support::findInInspector;
using testing_support::inInspector;

// The render view: the selection drawn on its own into the Inspector's window, fitted
// into its panel (at most 4 times enlarged) over a checkered backdrop, as it is now in the
// application; what it says when it cannot draw.
TEST_F(DevModeTest, TheRenderViewDrawsTheSelectionFittedIntoItsPanel) {
  const glm::vec4 red{0.9F, 0.1F, 0.1F, 0.5F};
  const flecs::entity box = spawn(root, Transform2D{.position = {400, 300}, .rotation = 0.3F},
                                  BoxVisual{.size = {60, 40}, .color = red});
  struct Drawn {
    SurfaceId surface;
    Box box;
  };
  std::vector<Drawn> drawn;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const Box& b) { drawn.push_back({current, b}); });
  const auto draw = [&] {
    drawn.clear();
    frame();
  };
  // What the panel says (its label, while shown).
  const auto has = [&](const std::string& text) {
    bool found = false;
    dev::renderView(ui).children([&](flecs::entity label) {
      found = found || (!label.has<Hidden>() && label.has<TextVisual>() && label.get<TextVisual>().text == text);
    });
    return found;
  };
  dev::setEnabled(ui, true);
  frame();
  frame();
  const flecs::entity panel = dev::renderView(ui);
  ASSERT_TRUE(panel.is_alive());
  EXPECT_TRUE(has("Nothing selected"));
  EXPECT_FALSE(dev::renderViewTransform(ui).has_value());

  dev::select(ui, box);
  frame();
  draw();
  EXPECT_FALSE(has("Nothing selected"));
  const std::optional<glm::mat3> view = dev::renderViewTransform(ui);
  ASSERT_TRUE(view.has_value());
  // Fitted: the entity's upright bounds, centered in the panel, as large as fits (at most 4x).
  const ClipRect area =
      transformedBounds(panel.get<WorldTransform2D>().matrix, glm::vec2{0.0F}, panel.get<LayoutRect>().size);
  const ClipRect bounds = *drawnBounds(box);
  // The room: the panel less 12 px on each side and 36 above (the rotate handle).
  const glm::vec2 lo = area.min + glm::vec2{12, 36};
  const glm::vec2 hi = area.max - glm::vec2{12, 12};
  const float zoom = (*view)[0][0];
  const glm::vec2 fitted = zoom * (bounds.max - bounds.min);
  EXPECT_LE(zoom, 4.0F);
  EXPECT_LE(fitted.x, hi.x - lo.x + 0.01F);
  EXPECT_LE(fitted.y, hi.y - lo.y + 0.01F);
  EXPECT_TRUE(zoom == 4.0F || std::abs(fitted.x - (hi.x - lo.x)) < 0.01F || std::abs(fitted.y - (hi.y - lo.y)) < 0.01F);
  const glm::vec2 center = transformPoint(*view, (bounds.min + bounds.max) * 0.5F);
  EXPECT_NEAR(center.x, (lo.x + hi.x) * 0.5F, 0.51F);
  EXPECT_NEAR(center.y, (lo.y + hi.y) * 0.5F, 0.51F);

  // Drawn into the Inspector's surface (1), turned as in the application, cut to the panel,
  // over the backdrop's squares; the application's own draw of it stays in the main window.
  // (The detail panel's color swatch has the same color: the view draws above the panel.)
  const auto inInspector = [&](glm::vec4 color) {
    return std::ranges::find_if(
        drawn, [&](const Drawn& d) { return d.surface == SurfaceId{1} && d.box.color == color && d.box.clip == area; });
  };
  const auto it = inInspector(red);
  ASSERT_NE(it, drawn.end());
  const glm::mat3 expected = *view * box.get<WorldTransform2D>().matrix;
  for (int c = 0; c < 3; ++c) {
    for (int r = 0; r < 3; ++r) {
      EXPECT_NEAR(it->box.transform[c][r], expected[c][r], 1e-3F);
    }
  }
  EXPECT_EQ(it->box.clip, area);
  const auto backdrop = std::ranges::count_if(drawn, [&](const Drawn& d) {
    return d.surface == SurfaceId{1} && d.box.clip == area && d.box.color != red && d.box.z <= it->box.z;
  });
  EXPECT_GT(backdrop, 10);
  EXPECT_TRUE(std::ranges::any_of(drawn, [&](const Drawn& d) { return d.surface == kMainSurface && d.box.color == red; }));

  // A change in the application shows in the view in the same frame.
  const glm::vec4 blue{0.1F, 0.2F, 0.9F, 1.0F};
  box.ensure<BoxVisual>().color = blue;
  box.modified<BoxVisual>();
  draw();
  EXPECT_NE(inInspector(blue), drawn.end());

  // Hidden: nothing drawn, and the panel says why.
  box.add<Hidden>();
  draw();
  frame();
  EXPECT_EQ(inInspector(blue), drawn.end());
  EXPECT_FALSE(dev::renderViewTransform(ui).has_value());
  EXPECT_TRUE(has("Hidden"));
  dev::setEnabled(ui, false);
  frame();
  EXPECT_FALSE(dev::renderView(ui).is_valid());
}

// The render view is where the selection can be picked and handled too (the basis of the
// template editor): the pointer in the Inspector's window, mapped through the view's fit.
class RenderViewTest : public DevModeTest {
 protected:
  // The Inspector's OS window gets the pointer at `at` (Inspector window pixels).
  void inView(glm::vec2 at, bool down, KeyModifiers modifiers = {}) {
    system.made.front()->pointerState = {.position = at, .primaryDown = down, .inside = true, .modifiers = modifiers};
    frame();
  }
  void clickInView(glm::vec2 at) {
    inView(at, true);
    inView(at, false);
  }
  // The wheel turned `steps` over `at` for one frame.
  void wheelInView(glm::vec2 at, glm::vec2 steps, KeyModifiers modifiers = {}) {
    system.made.front()->pointerState = {.position = at, .inside = true, .wheel = steps, .modifiers = modifiers};
    frame();
    system.made.front()->pointerState.wheel = {};
  }
  // The Inspector's interactive entity (a button) whose text is `text`, or an invalid one.
  flecs::entity buttonWith(std::string_view text) {
    flecs::entity button;
    dev::inspectorWindow(ui).world().each([&](flecs::entity e, const TextVisual& visual) {
      if (visual.text == text) {
        for (button = e; button.is_valid() && !button.has<Interactive>(); button = button.parent()) {
        }
      }
    });
    return button;
  }
  // Whether the Inspector shows a text `text` (not hidden, nor inside something hidden).
  bool showsText(std::string_view text) {
    bool found = false;
    dev::inspectorWindow(ui).world().each([&](flecs::entity e, const TextVisual& visual) {
      bool hidden = false;
      for (flecs::entity p = e; p.is_valid(); p = p.parent()) {
        hidden = hidden || p.has<Hidden>();
      }
      found = found || (visual.text == text && !hidden);
    });
    return found;
  }
  void dragInView(glm::vec2 from, glm::vec2 to, KeyModifiers modifiers = {}) {
    inView(from, true, modifiers);
    inView(glm::mix(from, to, 0.5F), true, modifiers);
    inView(to, true, modifiers);
    inView(to, false, modifiers);
  }
  // Where a point of the application's window is drawn in the view.
  glm::vec2 shown(glm::vec2 at) {
    const std::optional<glm::mat3> view = dev::renderViewTransform(ui);
    EXPECT_TRUE(view.has_value());
    return transformPoint(view.value_or(glm::mat3{1.0F}), at);
  }
  glm::vec2 viewHandle(dev::Handle which) {
    const std::optional<glm::vec2> at = dev::renderViewHandlePosition(ui, which);
    EXPECT_TRUE(at.has_value());
    return at.value_or(glm::vec2{-1000.0F});
  }
  void selectAndShow(flecs::entity e) {
    dev::setEnabled(ui, true);
    dev::select(ui, e);
    frame();
    frame();
  }
};

TEST_F(RenderViewTest, AClickSelectsWhatIsDrawnThereAndOtherSelectionsAreShown) {
  const flecs::entity card = spawn(root, Transform2D{.position = {300, 200}}, BoxVisual{.size = {200, 100}, .pivot = {0, 0}});
  const flecs::entity inner =
      spawn(card, Transform2D{.position = {20, 20}, .rotation = 0.5F}, BoxVisual{.size = {40, 30}, .pivot = {0, 0}});
  const flecs::entity dot = spawn(inner, Transform2D{.position = {25, 15}}, BoxVisual{.size = {6, 6}});
  selectAndShow(card);
  system.made.front()->setSize({1100, 900});  // so large in the view that the handles leave room between them
  frame();
  frame();
  const glm::mat3 view = *dev::renderViewTransform(ui);
  EXPECT_TRUE(dev::renderViewHandlePosition(ui, dev::Handle::Rotate));

  // The turned inner box, where it is drawn in the view: selected; the view still shows the
  // card, with the inner box's handles.
  const glm::vec2 onInner = shown(transformPoint(inner.get<WorldTransform2D>().matrix, {30, 20}));
  clickInView(onInner);
  EXPECT_EQ(dev::selected(ui), inner);
  EXPECT_EQ(*dev::renderViewTransform(ui), view);
  const glm::vec2 corner = shown(transformPoint(inner.get<WorldTransform2D>().matrix, {40, 30}));
  EXPECT_NEAR(glm::distance(viewHandle(dev::Handle::BottomRight), corner), 0.0F, 1.0e-3F);
  // Inside the inner box's upright bounds but not on it (turned): the card.
  clickInView(shown(transformPoint(inner.get<WorldTransform2D>().matrix, {-8, 34})));
  EXPECT_EQ(dev::selected(ui), card);

  // As select mode in the application: the topmost visual, and on the same place again
  // the parent, up to the view's root (the card), where it stays. Clicks on a
  // handle count too.
  const glm::vec2 onDot = shown(transformPoint(dot.get<WorldTransform2D>().matrix, {0, 0}));
  clickInView(onDot + glm::vec2{30, 30});  // elsewhere first
  clickInView(onDot);
  EXPECT_EQ(dev::selected(ui), dot);
  clickInView(onDot);
  EXPECT_EQ(dev::selected(ui), inner);
  clickInView(onDot);
  EXPECT_EQ(dev::selected(ui), card);
  clickInView(onDot);
  EXPECT_EQ(dev::selected(ui), card);  // not the card's parent: the view's root is the top
  EXPECT_EQ(*dev::renderViewTransform(ui), view);  // the view kept showing the card
  // Elsewhere and back: the topmost visual again.
  clickInView(onDot + glm::vec2{30, 30});
  clickInView(onDot);
  EXPECT_EQ(dev::selected(ui), dot);

  // "Show the selection" makes the view show the inner box alone; selecting the card
  // (outside it) shows the card again.
  clickInView(onInner + glm::vec2{3, 3});
  clickInView(onInner + glm::vec2{30, 30});  // elsewhere first: no step up
  clickInView(onInner);
  ASSERT_EQ(dev::selected(ui), inner);
  frame();  // the button shows (only while the selection is not the view's root) and is laid out
  flecs::entity button;
  dev::inspectorWindow(ui).world().each([&](flecs::entity e, const TextVisual& text) {
    if (text.text == "Show the selection") {
      for (button = e; button.is_valid() && !button.has<Interactive>(); button = button.parent()) {
      }
    }
  });
  ASSERT_TRUE(button.is_alive());
  clickInView(transformPoint(button.get<WorldTransform2D>().matrix, button.get<LayoutRect>().size * 0.5F));
  frame();
  EXPECT_NE(*dev::renderViewTransform(ui), view);
  EXPECT_GT((*dev::renderViewTransform(ui))[0][0], 1.5F * view[0][0]);  // smaller: enlarged more
  dev::select(ui, card);
  frame();
  frame();
  EXPECT_EQ(*dev::renderViewTransform(ui), view);

  // Selected elsewhere (the entity tree, the application), the inner box is shown alone,
  // although it lies inside the card.
  const flecs::entity tree = dev::entityTree(ui);
  inInspector(ui, [tree, inner] { tree.emit<TreeSelectionChanged>({.key = inner.id()}); });
  frame();
  frame();
  EXPECT_EQ(dev::selected(ui), inner);
  EXPECT_GT((*dev::renderViewTransform(ui))[0][0], 1.5F * view[0][0]);
  dev::select(ui, card);
  frame();
  dev::select(ui, inner);
  frame();
  frame();
  EXPECT_GT((*dev::renderViewTransform(ui))[0][0], 1.5F * view[0][0]);
}

TEST_F(RenderViewTest, HandlesInTheViewResizeTurnAndMoveWithTheFitHeldDuringTheDrag) {
  const flecs::entity panel = spawn(root, Transform2D{.position = {100, 100}}, BoxVisual{},
                                    LayoutContainer{}, LayoutItem{SizeRule::fixed(200), SizeRule::fixed(100)});
  selectAndShow(panel);
  const glm::mat3 view = *dev::renderViewTransform(ui);
  const float zoom = view[0][0];

  // The right edge, 40 view pixels to the right: 40 / zoom wider; the fit stays until the
  // release, then fits the wider panel.
  const glm::vec2 right = viewHandle(dev::Handle::Right);
  inView(right, true);
  inView(right + glm::vec2{20, 0}, true);
  inView(right + glm::vec2{40, 0}, true);
  EXPECT_EQ(*dev::renderViewTransform(ui), view);
  EXPECT_EQ(panel.get<LayoutItem>().width, SizeRule::fixed(std::round(200 + (40 / zoom))));
  EXPECT_NEAR(glm::distance(viewHandle(dev::Handle::Right), right + glm::vec2{40, 0}), 0.0F, zoom);
  inView(right + glm::vec2{40, 0}, false);
  frame();
  EXPECT_NE(*dev::renderViewTransform(ui), view);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Resize Column");
  EXPECT_EQ(dev::selected(ui), panel);
  dev::undoStack(ui)->undo();
  frame();
  frame();
  EXPECT_EQ(panel.get<LayoutItem>().width, SizeRule::fixed(200));
  EXPECT_EQ(*dev::renderViewTransform(ui), view);

  // The rotate handle a quarter turn about the pivot (the center), Shift snapping.
  const glm::vec2 pivot = viewHandle(dev::Handle::Pivot);
  const glm::vec2 rotate = viewHandle(dev::Handle::Rotate);
  const glm::vec2 arm = rotate - pivot;
  dragInView(rotate, pivot + glm::vec2{-arm.y, arm.x} + glm::vec2{0, 2}, {.shift = true});
  EXPECT_NEAR(panel.get<Transform2D>().rotation, std::numbers::pi_v<float> / 2.0F, 1.0e-4F);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Turn Column");
  dev::undoStack(ui)->undo();
  frame();
  frame();

  // The area inside moves the panel by the view's pixels over the zoom; a short press is a
  // click (it stays selected).
  const glm::vec2 inside = viewHandle(dev::Handle::Move) + glm::vec2{20, 10};  // beside the pivot
  dragInView(inside, inside + glm::vec2{30, 10});
  EXPECT_NEAR(panel.get<Transform2D>().position.x, 100 + (30 / zoom), 1.0e-3F);
  EXPECT_NEAR(panel.get<Transform2D>().position.y, 100 + (10 / zoom), 1.0e-3F);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Move Column");
  frame();
  clickInView(viewHandle(dev::Handle::Move) + glm::vec2{20, 10});
  EXPECT_EQ(dev::selected(ui), panel);
}

TEST_F(RenderViewTest, TheWheelPansAndZoomsTheViewAndWhatIsUnderThePointerIsOutlined) {
  const flecs::entity card = spawn(root, Transform2D{.position = {300, 200}}, BoxVisual{.size = {200, 100}, .pivot = {0, 0}});
  const flecs::entity inner =
      spawn(card, Transform2D{.position = {20, 20}, .rotation = 0.5F}, BoxVisual{.size = {40, 30}, .pivot = {0, 0}});
  const flecs::entity other = spawn(root, Transform2D{.position = {50, 50}}, BoxVisual{.size = {20, 20}});
  selectAndShow(card);
  const glm::mat3 fitted = *dev::renderViewTransform(ui);
  const float zoom = fitted[0][0];
  EXPECT_FALSE(showsText("Fit"));

  // The hover outline follows the pointer in the view: the turned inner box where it is
  // drawn, the card inside the inner box's upright bounds but beside it, nothing over a
  // handle of the selection.
  const auto onInnerAt = [&] { return shown(transformPoint(inner.get<WorldTransform2D>().matrix, {30, 20})); };
  inView(onInnerAt(), false);
  EXPECT_EQ(dev::renderViewHovered(ui), inner);
  inView(shown(transformPoint(card.get<WorldTransform2D>().matrix, {40, 25})), false);
  EXPECT_EQ(dev::renderViewHovered(ui), card);
  inView(viewHandle(dev::Handle::Rotate), false);
  EXPECT_FALSE(dev::renderViewHovered(ui).is_valid());
  EXPECT_FALSE(dev::hovered(ui).is_valid()) << "the application's own outline is not involved";

  // The wheel pans by 48 pixels a step; the zoom stays, and a Fit button appears.
  const glm::vec2 middle = shown({400, 250});
  wheelInView(middle, {0.5F, -1.0F});
  glm::mat3 view = *dev::renderViewTransform(ui);
  EXPECT_EQ(view[0][0], zoom);
  EXPECT_NEAR(view[2].x - fitted[2].x, 24.0F, 1.0e-3F);
  EXPECT_NEAR(view[2].y - fitted[2].y, -48.0F, 1.0e-3F);
  frame();
  EXPECT_TRUE(showsText("Fit"));
  view = *dev::renderViewTransform(ui);  // the Fit button may have moved the panel: the view moved with it

  // Ctrl+wheel zooms about the pointer: the point under it stays there.
  const glm::vec2 at = middle + glm::vec2{-30, 10};
  const glm::vec2 under = transformPoint(glm::inverse(view), at);
  wheelInView(at, {0, 2}, {.control = true});
  view = *dev::renderViewTransform(ui);
  EXPECT_NEAR(view[0][0], zoom * 1.25F * 1.25F, 1.0e-4F);
  EXPECT_NEAR(glm::distance(shown(under), at), 0.0F, 1.0e-3F);
  frame();
  char percent[32];
  std::snprintf(percent, sizeof percent, "%.0f%%", static_cast<double>(view[0][0] * 100.0F));
  EXPECT_TRUE(showsText(percent)) << percent;
  // The handles follow the view, and clicks select through it; the view stays as it is.
  inView(onInnerAt(), true);
  inView(onInnerAt(), false);
  EXPECT_EQ(dev::selected(ui), inner);
  frame();
  EXPECT_EQ(*dev::renderViewTransform(ui), view);
  const glm::vec2 corner = shown(transformPoint(inner.get<WorldTransform2D>().matrix, {40, 30}));
  EXPECT_NEAR(glm::distance(viewHandle(dev::Handle::BottomRight), corner), 0.0F, 1.0e-3F);
  // The view zoomed by hand moves with its panel (a taller Inspector window places the
  // panel lower; an in-page Inspector moves as a whole).
  const glm::vec2 panelAt = transformPoint(dev::renderView(ui).get<WorldTransform2D>().matrix, {0, 0});
  system.made.front()->setSize({1000, 800});
  frame();
  frame();
  const glm::vec2 panelMoved = transformPoint(dev::renderView(ui).get<WorldTransform2D>().matrix, {0, 0}) - panelAt;
  EXPECT_GT(panelMoved.y, 50.0F);
  const glm::mat3 movedView = *dev::renderViewTransform(ui);
  EXPECT_EQ(movedView[0][0], view[0][0]);
  EXPECT_NEAR(glm::distance(glm::vec2{movedView[2]} - glm::vec2{view[2]}, panelMoved), 0.0F, 1.0e-3F);
  // Zooming has limits.
  wheelInView(at, {0, 100}, {.control = true});
  EXPECT_NEAR((*dev::renderViewTransform(ui))[0][0], 64.0F, 1.0e-3F);
  wheelInView(at, {0, -200}, {.control = true});
  EXPECT_NEAR((*dev::renderViewTransform(ui))[0][0], 1.0F / 32.0F, 1.0e-6F);

  // Fit fits the card again and goes.
  frame();
  const flecs::entity fit = buttonWith("Fit");
  ASSERT_TRUE(fit.is_alive());
  clickInView(transformPoint(fit.get<WorldTransform2D>().matrix, fit.get<LayoutRect>().size * 0.5F));
  frame();
  // Fitted into the panel, which grew with the window: larger than before, the card inside.
  const glm::mat3 refitted = *dev::renderViewTransform(ui);
  EXPECT_GT(refitted[0][0], fitted[0][0]);
  const flecs::entity panel = dev::renderView(ui);
  const glm::vec2 panelMin = transformPoint(panel.get<WorldTransform2D>().matrix, {0, 0});
  const glm::vec2 panelMax = panelMin + panel.get<LayoutRect>().size;
  for (const glm::vec2 cardCorner : {glm::vec2{300, 200}, glm::vec2{500, 300}}) {
    const glm::vec2 drawn = transformPoint(refitted, cardCorner);
    EXPECT_TRUE(glm::all(glm::greaterThanEqual(drawn, panelMin - 0.5F)) && glm::all(glm::lessThanEqual(drawn, panelMax + 0.5F)))
        << drawn.x << ", " << drawn.y;
  }
  EXPECT_FALSE(showsText("Fit"));
  // A new entity shown is fitted, whatever the view was before.
  wheelInView(shown({400, 250}), {0, -1});
  EXPECT_NE(*dev::renderViewTransform(ui), refitted);
  dev::select(ui, other);
  frame();
  frame();
  EXPECT_EQ((*dev::renderViewTransform(ui))[0][0], 4.0F);
  EXPECT_FALSE(showsText("Fit"));
}

TEST_F(RenderViewTest, AfterAClickArrowKeysMoveTheSelectionAndEscapeCancelsADrag) {
  const flecs::entity card = spawn(root, Transform2D{.position = {300, 200}}, BoxVisual{.size = {200, 100}, .pivot = {0, 0}});
  selectAndShow(card);
  const auto key = [&](Key k) {
    system.made.front()->events = {KeyEvent{.key = k, .action = KeyAction::Press}};
    frame();
    system.made.front()->events.clear();
    frame();
  };
  clickInView(viewHandle(dev::Handle::Move) + glm::vec2{20, 10});
  key(Key::Down);
  EXPECT_EQ(card.get<Transform2D>().position, (glm::vec2{300, 201}));
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Move Box");
  dev::undoStack(ui)->undo();
  frame();
  frame();
  const glm::mat3 view = *dev::renderViewTransform(ui);

  const glm::vec2 right = viewHandle(dev::Handle::Right);
  inView(right, true);
  inView(right + glm::vec2{30, 0}, true);
  EXPECT_GT(card.get<Transform2D>().scale.x, 1.0F);
  EXPECT_TRUE(dev::handleReadout(ui).contains("%")) << dev::handleReadout(ui);
  key(Key::Escape);
  EXPECT_EQ(card.get<Transform2D>().scale, (glm::vec2{1, 1}));
  inView(right + glm::vec2{60, 0}, true);
  inView(right + glm::vec2{60, 0}, false);
  EXPECT_EQ(card.get<Transform2D>().scale, (glm::vec2{1, 1}));
  EXPECT_FALSE(dev::undoStack(ui)->canUndo().get());
  frame();
  EXPECT_EQ(*dev::renderViewTransform(ui), view) << "fitted again";
  key(Key::Down);  // the focus stayed
  EXPECT_EQ(card.get<Transform2D>().position, (glm::vec2{300, 201}));
}

TEST_F(RenderViewTest, ThePointerShowsWhatAHandleDoesInTheView) {
  const flecs::entity card = spawn(root, Transform2D{.position = {300, 200}, .rotation = 0.785F}, BoxVisual{.size = {100, 100}});
  selectAndShow(card);
  // The panel says it after the frame that saw the pointer there; the next one shows it.
  const auto shapeAt = [&](glm::vec2 at) {
    inView(at, false);
    EXPECT_LE(UiSystem::nextFrameIn(world), 0.0F);
    inView(at, false);
    return system.made.front()->pointerShape;
  };
  EXPECT_EQ(shapeAt(viewHandle(dev::Handle::Right)), PointerShape::ResizeDownRight);
  EXPECT_EQ(shapeAt(viewHandle(dev::Handle::Rotate)), PointerShape::Crosshair);
  EXPECT_EQ(shapeAt(viewHandle(dev::Handle::Pivot)), PointerShape::Move);
  const glm::vec2 corner = viewHandle(dev::Handle::BottomRight);
  EXPECT_EQ(shapeAt(corner), PointerShape::ResizeVertical);
  inView(corner, true);
  inView(corner + glm::vec2{0, 20}, true);
  inView(corner + glm::vec2{0, 20}, true);
  EXPECT_EQ(system.made.front()->pointerShape, PointerShape::ResizeVertical);
  inView(corner + glm::vec2{0, 20}, false);
  inView({5, 5}, false);
  EXPECT_EQ(system.made.front()->pointerShape, PointerShape::Arrow);
}

TEST_F(RenderViewTest, TheMiddleButtonAndSpacePanTheViewByADrag) {
  const flecs::entity card = spawn(root, Transform2D{.position = {300, 200}}, BoxVisual{.size = {200, 100}, .pivot = {0, 0}});
  const flecs::entity inner = spawn(card, Transform2D{.position = {20, 20}}, BoxVisual{.size = {40, 30}, .pivot = {0, 0}});
  selectAndShow(card);
  const auto panned = [&](glm::mat3 from) { return glm::vec2{(*dev::renderViewTransform(ui))[2]} - glm::vec2{from[2]}; };
  testing_support::FakeWindow& window = *system.made.front();
  const auto middle = [&](glm::vec2 at, bool down) {
    window.pointerState = {.position = at, .middleDown = down, .inside = true};
    frame();
  };
  wheelInView(shown({400, 250}), {0.1F, 0});  // now the Fit button is there, which moves the panel
  frame();
  frame();
  glm::mat3 before = *dev::renderViewTransform(ui);
  const glm::vec2 on = shown({340, 235});  // on the inner box
  middle(on, false);
  middle(on, true);
  middle(on + glm::vec2{20, 0}, true);
  middle(on + glm::vec2{30, -12}, true);
  EXPECT_NEAR(glm::distance(panned(before), glm::vec2{30, -12}), 0.0F, 1.0e-3F);
  middle(on + glm::vec2{30, -12}, false);
  middle(on + glm::vec2{80, 0}, false);
  EXPECT_EQ(dev::selected(ui), card) << "it selects nothing";
  // Pressed elsewhere and moved onto the view: nothing.
  frame();
  before = *dev::renderViewTransform(ui);
  middle({5, 5}, true);
  middle(on, true);
  middle(on + glm::vec2{10, 10}, true);
  middle(on, false);
  EXPECT_NEAR(glm::distance(panned(before), glm::vec2{0, 0}), 0.0F, 1.0e-3F);

  // Space held after a click in the view: a drag pans, and neither selects nor moves.
  clickInView(shown({450, 280}));  // the card, beside the inner box
  ASSERT_EQ(dev::selected(ui), card);
  frame();
  before = *dev::renderViewTransform(ui);
  window.events = {KeyEvent{.key = Key::Space, .action = KeyAction::Press}};
  frame();
  window.events.clear();
  const glm::vec2 onInner = shown({340, 235});
  dragInView(onInner, onInner + glm::vec2{-24, 16});
  EXPECT_NEAR(glm::distance(panned(before), glm::vec2{-24, 16}), 0.0F, 1.0e-3F);
  EXPECT_EQ(dev::selected(ui), card);
  EXPECT_EQ(card.get<Transform2D>().position, (glm::vec2{300, 200}));
  window.events = {KeyEvent{.key = Key::Space, .action = KeyAction::Release}};
  frame();
  window.events.clear();
  clickInView(shown({340, 235}));  // a click again
  EXPECT_EQ(dev::selected(ui), inner);
}

TEST_F(RenderViewTest, SmallChangesOfWhatIsDrawnKeepTheFit) {
  const flecs::entity card = spawn(root, Transform2D{.position = {300, 200}}, BoxVisual{.size = {200, 100}, .pivot = {0, 0}});
  const flecs::entity caret = spawn(card, Transform2D{.position = {199, 10}}, BoxVisual{.size = {2, 16}, .pivot = {0, 0}});
  selectAndShow(card);
  const glm::mat3 fitted = *dev::renderViewTransform(ui);
  // Something at the edge that comes and goes by a pixel (a caret): the view stays put.
  for (int i = 0; i < 4; ++i) {
    caret.set<BoxVisual>({.size = {i % 2 == 0 ? 3.0F : 2.0F, 16}, .pivot = {0, 0}});
    frame();
    EXPECT_EQ(*dev::renderViewTransform(ui), fitted);
  }
  // Grown well past the card: fitted anew.
  caret.set<BoxVisual>({.size = {2, 150}, .pivot = {0, 0}});
  frame();
  EXPECT_LT((*dev::renderViewTransform(ui))[0][0], fitted[0][0] * 0.9F);
}

TEST_F(RenderViewTest, TheAddComponentListScrollsByTheWheel) {
  const flecs::entity box = spawn(root, Transform2D{.position = {100, 100}}, BoxVisual{.size = {30, 30}});
  selectAndShow(box);
  const flecs::entity add =
      findInInspector<Dropdown>(ui, [](const Dropdown& d) { return d.placeholder == "Add component"; });
  ASSERT_TRUE(add.is_valid());
  clickInView(transformPoint(add.get<WorldTransform2D>().matrix, add.get<LayoutRect>().size * 0.5F));
  frame();
  ASSERT_TRUE(add.get<DropdownState>().open);
  const flecs::entity popup = add.get<DropdownState>().popup;
  ASSERT_TRUE(popup.is_alive());
  ASSERT_TRUE(popup.has<ScrollContainer>());
  const glm::vec2 middle = transformPoint(popup.get<WorldTransform2D>().matrix, popup.get<LayoutRect>().size * 0.5F);
  inView(middle, false);
  wheelInView(middle, {0, -2});
  frame();
  frame();
  // Two steps of 48 px, although the highlighted first option is out of view now.
  EXPECT_FLOAT_EQ(popup.get<ScrollState>().offset.y, 96.0F) << "the wheel over the list scrolls it";
}

// The Inspector's dock: its stacks (Tabs) by their labels, and its windows.
std::vector<flecs::entity> inspectorStacks(const UiSystem& ui) {
  std::vector<flecs::entity> stacks;
  dev::inspectorWindow(ui).world().each([&](flecs::entity e, const Tabs&) { stacks.push_back(e); });
  return stacks;
}
flecs::entity stackWith(const UiSystem& ui, std::string_view label) {
  for (const flecs::entity stack : inspectorStacks(ui)) {
    if (std::ranges::contains(stack.get<Tabs>().labels, std::string{label})) {
      return stack;
    }
  }
  return {};
}
int inspectorWindows(const UiSystem& ui) {
  int count = 0;
  dev::inspectorWindow(ui).world().each([&](const NativeWindow&) { ++count; });
  return count;
}

TEST_F(RenderViewTest, TheMiddleButtonPansTheViewInAWindowOfItsOwnToo) {
  const flecs::entity card = spawn(root, Transform2D{.position = {300, 200}}, BoxVisual{.size = {200, 100}, .pivot = {0, 0}});
  selectAndShow(card);
  ASSERT_TRUE(detachTab(stackWith(ui, "Render"), 0, {900, 100}).is_valid());
  frame();
  frame();
  ASSERT_EQ(system.made.size(), 2U);
  testing_support::FakeWindow& window = *system.made.back();
  const glm::vec2 on = shown({400, 250});
  const auto middle = [&](glm::vec2 at, bool down) {
    window.pointerState = {.position = at, .middleDown = down, .inside = true};
    frame();
  };
  middle(on, false);
  const glm::mat3 before = *dev::renderViewTransform(ui);
  middle(on, true);
  middle(on + glm::vec2{30, -12}, true);
  const glm::vec2 panned = glm::vec2{(*dev::renderViewTransform(ui))[2]} - glm::vec2{before[2]};
  EXPECT_NEAR(glm::distance(panned, glm::vec2{30, -12}), 0.0F, 1.0e-3F);
  middle(on + glm::vec2{30, -12}, false);
}

TEST_F(RenderViewTest, InANarrowPaneTheViewStaysInIt) {
  const auto font = std::make_shared<SlugFont>(FontFace{std::filesystem::path{PLUM_TEST_ASSETS_DIR} / "fonts/Inter-Regular.ttf"},
                                               U"Render view: Box #0123456789% Unpin");
  ON_CALL(renderer, font(_)).WillByDefault(::testing::Return(font));  // the header needs room
  const flecs::entity box = spawn(root, Transform2D{.position = {100, 100}}, BoxVisual{.size = {30, 30}});
  const flecs::entity other = spawn(root, Transform2D{.position = {200, 100}}, BoxVisual{.size = {30, 30}});
  selectAndShow(box);
  system.made.front()->setSize({1100, 680});  // room for both beside the view
  frame();
  frame();
  dev::pin(ui, box, dev::PinKind::Render);
  dev::pin(ui, other, dev::PinKind::Render);
  frame();
  frame();
  const auto stackOf = [&](std::size_t pin) { return dev::pinned(ui).at(pin).page.parent(); };
  const flecs::entity window = detachTab(stackOf(0), 0, {900, 100});
  frame();
  ASSERT_TRUE(dockTab(stackOf(1), 0, stackOf(0), DockSide::Right));
  frame();
  frame();
  ASSERT_EQ(system.made.size(), 2U);
  std::vector<Box> drawn;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const Box& b) {
    if (b.z >= 1.0e4F && current == lastSurface) {  // the views' in the small window
      drawn.push_back(b);
    }
  });
  system.made[1]->setSize({120, 300});
  frame();
  frame();
  drawn.clear();
  frame();
  ASSERT_EQ(windowRootOf(stackOf(1)), window);
  const auto edges = [](flecs::entity e) {
    const float left = e.get<WorldTransform2D>().matrix[2].x;
    return glm::vec2{left, left + e.get<LayoutRect>().size.x};
  };
  const glm::vec2 first = edges(stackOf(0));
  const glm::vec2 second = edges(stackOf(1));
  ASSERT_GT(stackOf(0).get<LayoutRect>().contentMin.x, first.y - first.x) << "too narrow for its header";
  for (const Box& b : drawn) {
    ASSERT_TRUE(b.clip.has_value());
    const bool inFirst = b.clip->min.x >= first.x - 0.5F && b.clip->max.x <= first.y + 0.5F;
    const bool inSecond = b.clip->min.x >= second.x - 0.5F && b.clip->max.x <= second.y + 0.5F;
    EXPECT_TRUE(inFirst || inSecond) << b.clip->min.x << " to " << b.clip->max.x;
  }
  EXPECT_FALSE(drawn.empty());
}

TEST_F(RenderViewTest, ThePanelsAreTabsOfADockAndTheRenderViewFollowsItsTab) {
  const flecs::entity box = spawn(root, Transform2D{.position = {100, 100}}, BoxVisual{.size = {30, 30}});
  selectAndShow(box);
  // Three stacks of one panel each, in a dock space.
  const flecs::entity entities = stackWith(ui, "Entities");
  const flecs::entity details = stackWith(ui, "Details");
  const flecs::entity render = stackWith(ui, "Render");
  ASSERT_TRUE(entities.is_valid() && details.is_valid() && render.is_valid());
  EXPECT_EQ(inspectorStacks(ui).size(), 3U);
  EXPECT_TRUE(dev::renderViewTransform(ui).has_value());

  // Docked into the Details stack: in the background there, the view is neither fitted
  // nor drawn; its tab chosen, it shows again.
  ASSERT_TRUE(dockTab(render, 0, details, DockSide::Center));
  frame();
  frame();
  ASSERT_EQ(details.get<Tabs>().labels, (std::vector<std::string>{"Details", "Render"}));
  details.ensure<Tabs>().selected = 0;
  details.modified<Tabs>();
  frame();
  frame();
  EXPECT_FALSE(dev::renderViewTransform(ui).has_value()) << "the Render tab is in the background";
  details.ensure<Tabs>().selected = 1;
  details.modified<Tabs>();
  frame();
  frame();
  EXPECT_TRUE(dev::renderViewTransform(ui).has_value());

  // Torn off into a window of its own, it draws into that window's surface.
  ASSERT_EQ(inspectorWindows(ui), 1);
  const flecs::entity torn = detachTab(details, 1, {900, 100});
  ASSERT_TRUE(torn.is_valid());
  frame();
  frame();
  ASSERT_EQ(inspectorWindows(ui), 2);
  ASSERT_EQ(system.made.size(), 2U);
  EXPECT_EQ(windowRootOf(dev::renderView(ui)), torn);
  EXPECT_TRUE(dev::renderViewTransform(ui).has_value());
  frame();
  EXPECT_GT(viewBoxes[lastSurface], 0) << "the view's backdrop in the torn-off window";
  EXPECT_EQ(viewBoxes[static_cast<SurfaceId>(indexOf(lastSurface) - 1)], 0) << "not in the Inspector's window";

  // Its close button docks it back (the panels are never closed).
  system.made[1]->closeRequested = true;
  frame();
  frame();
  frame();
  EXPECT_EQ(inspectorWindows(ui), 1);
  EXPECT_TRUE(stackWith(ui, "Render").is_valid());
  EXPECT_NE(windowRootOf(dev::renderView(ui)), torn);

  // Torn off again, it closes with the Inspector.
  detachTab(stackWith(ui, "Render"), 0, {900, 100});
  frame();
  frame();
  ASSERT_EQ(inspectorWindows(ui), 2);
  const flecs::world inspector = dev::inspectorWindow(ui).world();
  dev::setEnabled(ui, false);
  frame();
  frame();
  int left = 0;
  inspector.each([&](const NativeWindow&) { ++left; });
  EXPECT_EQ(left, 0);
}

TEST_F(RenderViewTest, TheDockKeepsItsArrangementWhenTheInspectorOpensAgain) {
  SettingsStore store;
  ui.setSettings(&store, "window/main");
  dev::setEnabled(ui, true);
  frame();
  frame();
  ASSERT_TRUE(dockTab(stackWith(ui, "Render"), 0, stackWith(ui, "Entities"), DockSide::Bottom));
  frame();
  frame();
  ASSERT_TRUE(store.get<std::vector<std::string>>("plum-dev/dock/layout").has_value());
  dev::setEnabled(ui, false);
  frame();

  dev::setEnabled(ui, true);  // opened again (or in the next run): as it was arranged
  frame();
  frame();
  EXPECT_EQ(inspectorStacks(ui).size(), 3U);
  const flecs::entity entities = stackWith(ui, "Entities");
  const flecs::entity render = stackWith(ui, "Render");
  ASSERT_TRUE(entities.is_valid() && render.is_valid());
  EXPECT_EQ(entities.parent(), render.parent()) << "in one split, the Render panel below the tree";
  EXPECT_TRUE(render.parent().get<SplitPane>().vertical);
}

}  // namespace
}  // namespace plum

#endif
