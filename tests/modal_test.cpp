#include <gtest/gtest.h>

#include <tuple>
#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "mocks.hpp"

namespace {

using plum::BoxVisual;
using plum::CloseReason;
using plum::CloseRequested;
using plum::DrawOrder;
using plum::Key;
using plum::KeyAction;
using plum::KeyEvent;
using plum::Modal;
using plum::StackingContext;
using plum::Transform2D;
using ::testing::NiceMock;
using ::testing::Return;

// Boxes are centered on their position (nothing here is laid out).
class ModalTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
    // A window on layer 3 with a button, behind the modal.
    behind = windowAt({200, 200}, 3);
    behindButton = button(behind, {0, 0});
    // The modal, built on layer 0: it must still come in front.
    dialog = windowAt({600, 200}, 0).set<Modal>({});
    first = button(dialog, {0, -30});
    second = button(dialog, {0, 30});
    root.observe<plum::KeyInput>([this](plum::KeyInput&) { ++rootKeys; });
    frame();
  }

  flecs::entity windowAt(glm::vec2 position, std::uint8_t layer) {
    return world.entity().child_of(root)
        .set<Transform2D>({.position = position})
        .set<BoxVisual>({.size = {160, 160}})
        .set<DrawOrder>({.layer = layer})
        .set<StackingContext>({});
  }
  flecs::entity button(flecs::entity parent, glm::vec2 offset) {
    flecs::entity b = world.entity().child_of(parent)
                          .set<Transform2D>({.position = offset})
                          .set<BoxVisual>({.size = {100, 40}})
                          .add<plum::Interactive>()
                          .add<plum::Focusable>();
    b.observe<plum::Click>([this, b](plum::Click&) { clicked.push_back(b); });
    return b;
  }
  glm::vec2 centerOf(flecs::entity e) { return glm::vec2{e.get<plum::WorldTransform2D>().matrix[2]}; }

  void frame(plum::PointerState pointer = {}, std::vector<plum::InputEvent> events = {}) {
    pointer.inside = true;
    ui.update(root, {.pointer = pointer, .events = events}, renderer);
  }
  void clickAt(glm::vec2 at) {
    frame({.position = at, .primaryDown = true});
    frame({.position = at});
  }
  void press(Key key) { frame({}, {KeyEvent{.key = key, .action = KeyAction::Press}}); }

  flecs::world world;
  plum::UiSystem ui{world};
  NiceMock<plum::testing_support::MockRenderer> renderer;
  flecs::entity root = world.entity().set<Transform2D>({});
  flecs::entity behind, behindButton, dialog, first, second;
  std::vector<flecs::entity> clicked;
  int rootKeys = 0;
};

TEST_F(ModalTest, ComesInFrontOnTheTopLayer) {
  EXPECT_EQ(dialog.get<DrawOrder>().layer, 3);
  EXPECT_EQ(plum::activeModal(root), dialog);
  EXPECT_TRUE(plum::blockedByModal(behindButton, dialog));
  EXPECT_FALSE(plum::blockedByModal(first, dialog));
}

TEST_F(ModalTest, BlocksThePointerBehindIt) {
  const glm::vec2 at = centerOf(behindButton);
  frame({.position = at});
  EXPECT_FALSE(behindButton.has<plum::Hovered>());
  clickAt(at);
  EXPECT_TRUE(clicked.empty());
  EXPECT_FALSE(behindButton.has<plum::Pressed>());
  EXPECT_LT(behind.get<StackingContext>().order, dialog.get<StackingContext>().order);  // not raised
  clickAt(centerOf(first));
  EXPECT_EQ(clicked, std::vector<flecs::entity>{first});
}

TEST_F(ModalTest, FocusMovesInAndTabStaysInside) {
  EXPECT_EQ(ui.focus().focused(), first);
  press(Key::Tab);
  EXPECT_EQ(ui.focus().focused(), second);
  press(Key::Tab);
  EXPECT_EQ(ui.focus().focused(), first);  // wraps inside the modal
  // Focusing something behind it from code does not stick.
  ui.focus().focus(behindButton);
  frame();
  EXPECT_EQ(ui.focus().focused(), first);
  // A blocked press keeps focus where it is.
  clickAt(centerOf(behindButton));
  EXPECT_EQ(ui.focus().focused(), first);
}

TEST_F(ModalTest, KeysStopAtTheModal) {
  int modalKeys = 0;
  dialog.observe<plum::KeyInput>([&](plum::KeyInput&) { ++modalKeys; });
  press(Key::A);
  EXPECT_EQ(modalKeys, 1);
  EXPECT_EQ(rootKeys, 0);  // global shortcuts do not fire under a modal
  // Enter still activates the focused button inside.
  press(Key::Enter);
  EXPECT_EQ(clicked, std::vector<flecs::entity>{first});
}

TEST_F(ModalTest, EscapeAndOutsideClicksCloseNothingByDefault) {
  std::vector<CloseReason> requests;
  dialog.observe<CloseRequested>([&](CloseRequested& r) { requests.push_back(r.reason); });
  press(Key::Escape);
  clickAt({20, 580});  // empty space
  clickAt(centerOf(behindButton));
  EXPECT_TRUE(requests.empty());
  EXPECT_EQ(ui.focus().focused(), first);  // Escape did not drop focus either
  EXPECT_EQ(plum::activeModal(root), dialog);
}

TEST_F(ModalTest, FlagsTurnEscapeAndOutsideClicksIntoCloseRequests) {
  dialog.set<Modal>({.closeOnEscape = true, .closeOnOutsideClick = true});
  std::vector<CloseReason> requests;
  // The application's close action.
  dialog.observe<CloseRequested>([&](flecs::entity self, CloseRequested& r) {
    requests.push_back(r.reason);
    if (r.reason == CloseReason::OutsideClick) {
      self.add<plum::Hidden>();
    }
  });
  clickAt(centerOf(first));  // inside: no request
  press(Key::Escape);
  EXPECT_EQ(requests, std::vector<CloseReason>{CloseReason::Escape});
  EXPECT_EQ(plum::activeModal(root), dialog);  // the observer chose to keep it open
  clickAt({20, 580});
  EXPECT_EQ(requests, (std::vector<CloseReason>{CloseReason::Escape, CloseReason::OutsideClick}));
  EXPECT_FALSE(plum::activeModal(root).is_valid());
}

TEST_F(ModalTest, ClosingItGivesInputBack) {
  dialog.add<plum::Hidden>();
  frame();
  clickAt(centerOf(behindButton));
  EXPECT_EQ(clicked, std::vector<flecs::entity>{behindButton});
  EXPECT_EQ(ui.focus().focused(), behindButton);
  press(Key::A);
  EXPECT_EQ(rootKeys, 1);  // keys bubble past the window to the root again
}

TEST_F(ModalTest, ContextsOpenedInFrontOfItStayUsable) {
  // Like a dropdown's popup: opened after the modal, on its layer.
  const flecs::entity popup = windowAt({600, 400}, 3);
  const flecs::entity option = button(popup, {0, 0});
  frame();
  clickAt(centerOf(option));
  EXPECT_EQ(clicked, std::vector<flecs::entity>{option});
}

TEST_F(ModalTest, TheWheelDoesNotScrollBehindIt) {
  const flecs::entity list = world.entity().child_of(behind)
                                 .set<plum::LayoutContainer>({})
                                 .set<plum::LayoutItem>({plum::SizeRule::fixed(100), plum::SizeRule::fixed(50)})
                                 .set<plum::ScrollContainer>({.smooth = false});
  for (int i = 0; i < 5; ++i) {
    world.entity().child_of(list).set<plum::LayoutItem>({plum::SizeRule::fixed(100), plum::SizeRule::fixed(40)});
  }
  frame();
  const glm::vec2 inside = centerOf(list) + glm::vec2{50, 25};
  frame({.position = inside, .wheel = {0, -1}});
  EXPECT_EQ(list.get<plum::ScrollContainer>().offset.y, 0.0F);
  dialog.add<plum::Hidden>();
  frame();
  frame({.position = inside, .wheel = {0, -1}});
  EXPECT_GT(list.get<plum::ScrollContainer>().offset.y, 0.0F);
}

}  // namespace

namespace {

// Opening a dialog with buttons from a Click and closing it from its own button: both need
// afterEvents() (flecs cannot create Click observers or delete the clicked button's window
// while it delivers the Click). Many Click observers exist, as in a real app, so the
// observer list would have to grow.
TEST(AfterEventsTest, ADialogOpensFromAClickAndClosesFromItsOwnButton) {
  flecs::world world;
  plum::UiSystem ui{world};
  NiceMock<plum::testing_support::MockRenderer> renderer;
  ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
  const flecs::entity root = world.entity().set<Transform2D>({});
  for (int i = 0; i < 200; ++i) {
    world.entity().child_of(root).observe<plum::Click>([](plum::Click&) {});
  }
  const flecs::entity opener = world.entity().child_of(root)
                                   .set<Transform2D>({.position = {100, 100}})
                                   .set<BoxVisual>({.size = {100, 40}})
                                   .add<plum::Interactive>();
  flecs::entity dialog;
  flecs::entity ok;
  opener.observe<plum::Click>([&, root](plum::Click&) {
    plum::afterEvents(root.world(), [&, root] {
      dialog = world.entity().child_of(root)
                   .set<Transform2D>({.position = {400, 300}})
                   .set<BoxVisual>({.size = {200, 100}})
                   .set<Modal>({});
      ok = world.entity().child_of(dialog)
               .set<Transform2D>({})
               .set<BoxVisual>({.size = {80, 30}})
               .add<plum::Interactive>();
      for (int i = 0; i < 100; ++i) {  // grows the Click observer list
        world.entity().child_of(dialog).observe<plum::Click>([](plum::Click&) {});
      }
      ok.observe<plum::Click>([&](plum::Click&) {
        plum::afterEvents(dialog.world(), [&] { dialog.destruct(); });
      });
    });
  });
  const auto click = [&](glm::vec2 at) {
    ui.update(root, {.pointer = {.position = at, .primaryDown = true, .inside = true}}, renderer);
    ui.update(root, {.pointer = {.position = at, .inside = true}}, renderer);
  };
  click({100, 100});
  ASSERT_TRUE(dialog.is_valid());  // opened at the end of the update that delivered the click
  EXPECT_EQ(plum::activeModal(root), dialog);
  ui.update(root, {}, renderer);
  click({400, 300});
  EXPECT_FALSE(dialog.is_alive());
  EXPECT_FALSE(plum::activeModal(root).is_valid());
}

TEST(AfterEventsTest, RunsQueuedActionsInOrderAtTheEndOfTheUpdate) {
  flecs::world world;
  plum::UiSystem ui{world};
  NiceMock<plum::testing_support::MockRenderer> renderer;
  const flecs::entity root = world.entity().set<Transform2D>({});
  std::vector<int> ran;
  plum::afterEvents(world, [&] {
    ran.push_back(1);
    plum::afterEvents(world, [&] { ran.push_back(3); });  // queued by an action: same call
  });
  plum::afterEvents(world, [&] { ran.push_back(2); });
  EXPECT_TRUE(ran.empty());
  ui.update(root, {}, renderer);
  EXPECT_EQ(ran, (std::vector<int>{1, 2, 3}));
  ui.update(root, {}, renderer);
  EXPECT_EQ(ran.size(), 3U);  // each action once
}

// --- Focus after closing, backdrop ---

class ModalFocusTest : public ModalTest {
 protected:
  void SetUp() override {
    ModalTest::SetUp();
    dialog.destruct();  // start without a modal
    frame();
    clickAt(centerOf(behindButton));
    ASSERT_EQ(ui.focus().focused(), behindButton);
  }
  flecs::entity openDialog() {
    const flecs::entity d = windowAt({600, 400}, 0).set<Modal>({});
    button(d, {0, 0});
    frame();
    return d;
  }
};

TEST_F(ModalFocusTest, FocusGoesBackWhenTheModalCloses) {
  const flecs::entity d = openDialog();
  ASSERT_NE(ui.focus().focused(), behindButton);  // inside the modal now
  d.destruct();
  frame();
  EXPECT_EQ(ui.focus().focused(), behindButton);

  // Hiding it counts as closing too.
  const flecs::entity hidden = openDialog();
  hidden.add<plum::Hidden>();
  frame();
  EXPECT_EQ(ui.focus().focused(), behindButton);
}

TEST_F(ModalFocusTest, ClosingANestedModalGivesFocusBackToTheOneBelow) {
  const flecs::entity outer = openDialog();
  const flecs::entity inOuter = ui.focus().focused();
  ASSERT_TRUE(inOuter.is_valid());
  const flecs::entity inner = openDialog();
  ASSERT_NE(ui.focus().focused(), inOuter);
  inner.destruct();
  frame();
  EXPECT_EQ(ui.focus().focused(), inOuter);
  outer.destruct();
  frame();
  EXPECT_EQ(ui.focus().focused(), behindButton);
}

TEST_F(ModalFocusTest, NothingComesBackWhenSomethingElseTookFocusOrItIsGone) {
  const flecs::entity other = button(behind, {0, 50});
  flecs::entity d = openDialog();
  d.destruct();
  ui.focus().focus(other);  // the app chose
  frame();
  EXPECT_EQ(ui.focus().focused(), other);

  d = openDialog();
  other.destruct();
  d.destruct();
  frame();
  EXPECT_FALSE(ui.focus().focused().is_valid());
}

TEST_F(ModalTest, DimDrawsABackdropOverTheWindowJustBelowTheModal) {
  std::vector<plum::Box> boxes;
  ON_CALL(renderer, drawBox(::testing::_)).WillByDefault([&](const plum::Box& box) { boxes.push_back(box); });
  const auto backdrop = [&]() -> const plum::Box* {
    for (const plum::Box& box : boxes) {
      if (box.size == glm::vec2(800, 600)) {
        return &box;
      }
    }
    return nullptr;
  };
  ui.draw(root, renderer);
  EXPECT_EQ(backdrop(), nullptr);  // off by default

  dialog.ensure<Modal>().dim = 0.4F;
  boxes.clear();
  ui.draw(root, renderer);
  const plum::Box* dim = backdrop();
  ASSERT_NE(dim, nullptr);
  EXPECT_EQ(dim->color, glm::vec4(0, 0, 0, 0.4F));
  EXPECT_EQ(dim->center, glm::vec2(400, 300));
  const plum::EffectiveDrawOrder order = plum::effectiveDrawOrder(dialog);
  EXPECT_EQ(dim->layer, order.layer);
  EXPECT_EQ(dim->stack, order.stack);
  for (const plum::Box& box : boxes) {
    if (&box != dim && box.layer == dim->layer && box.stack == dim->stack) {
      EXPECT_LT(dim->z, box.z);  // under the modal's own boxes
    }
  }
  const plum::EffectiveDrawOrder behindOrder = plum::effectiveDrawOrder(behindButton);
  EXPECT_LT(std::tie(behindOrder.layer, behindOrder.stack), std::tie(dim->layer, dim->stack));  // over the rest

  // Presses on it are presses outside: blocked, and they can ask to close.
  dialog.ensure<Modal>().closeOnOutsideClick = true;
  int requests = 0;
  dialog.observe<CloseRequested>([&requests](CloseRequested&) { ++requests; });
  clickAt(centerOf(behindButton));
  EXPECT_EQ(requests, 1);
  EXPECT_TRUE(clicked.empty());
}

TEST_F(ModalTest, PickVisualReachesWhatTheModalCovers) {
  // Tools (the Inspector's select mode) select behind a dialog; the application cannot.
  EXPECT_NE(plum::pick(root, centerOf(behindButton)), behindButton);
  EXPECT_EQ(plum::pickVisual(root, centerOf(behindButton)), behindButton);
}

}  // namespace
