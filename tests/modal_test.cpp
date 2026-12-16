#include <gtest/gtest.h>

#include <vector>

#include "engine/ecs/components.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/modal.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/ui.hpp"
#include "mocks.hpp"

namespace {

using engine::BoxVisual;
using engine::CloseReason;
using engine::CloseRequested;
using engine::DrawOrder;
using engine::Key;
using engine::KeyAction;
using engine::KeyEvent;
using engine::Modal;
using engine::StackingContext;
using engine::Transform2D;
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
    root.observe<engine::KeyInput>([this](engine::KeyInput&) { ++rootKeys; });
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
                          .add<engine::Interactive>()
                          .add<engine::Focusable>();
    b.observe<engine::Click>([this, b](engine::Click&) { clicked.push_back(b); });
    return b;
  }
  glm::vec2 centerOf(flecs::entity e) { return glm::vec2{e.get<engine::WorldTransform2D>().matrix[2]}; }

  void frame(engine::PointerState pointer = {}, std::vector<engine::InputEvent> events = {}) {
    pointer.inside = true;
    ui.update(root, {.pointer = pointer, .events = events}, renderer);
  }
  void clickAt(glm::vec2 at) {
    frame({.position = at, .primaryDown = true});
    frame({.position = at});
  }
  void press(Key key) { frame({}, {KeyEvent{.key = key, .action = KeyAction::Press}}); }

  flecs::world world;
  engine::UiSystem ui{world};
  NiceMock<engine::testing_support::MockRenderer> renderer;
  flecs::entity root = world.entity().set<Transform2D>({});
  flecs::entity behind, behindButton, dialog, first, second;
  std::vector<flecs::entity> clicked;
  int rootKeys = 0;
};

TEST_F(ModalTest, ComesInFrontOnTheTopLayer) {
  EXPECT_EQ(dialog.get<DrawOrder>().layer, 3);
  EXPECT_EQ(engine::activeModal(root), dialog);
  EXPECT_TRUE(engine::blockedByModal(behindButton, dialog));
  EXPECT_FALSE(engine::blockedByModal(first, dialog));
}

TEST_F(ModalTest, BlocksThePointerBehindIt) {
  const glm::vec2 at = centerOf(behindButton);
  frame({.position = at});
  EXPECT_FALSE(behindButton.has<engine::Hovered>());
  clickAt(at);
  EXPECT_TRUE(clicked.empty());
  EXPECT_FALSE(behindButton.has<engine::Pressed>());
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
  dialog.observe<engine::KeyInput>([&](engine::KeyInput&) { ++modalKeys; });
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
  EXPECT_EQ(engine::activeModal(root), dialog);
}

TEST_F(ModalTest, FlagsTurnEscapeAndOutsideClicksIntoCloseRequests) {
  dialog.set<Modal>({.closeOnEscape = true, .closeOnOutsideClick = true});
  std::vector<CloseReason> requests;
  // The application's close action.
  dialog.observe<CloseRequested>([&](flecs::entity self, CloseRequested& r) {
    requests.push_back(r.reason);
    if (r.reason == CloseReason::OutsideClick) {
      self.add<engine::Hidden>();
    }
  });
  clickAt(centerOf(first));  // inside: no request
  press(Key::Escape);
  EXPECT_EQ(requests, std::vector<CloseReason>{CloseReason::Escape});
  EXPECT_EQ(engine::activeModal(root), dialog);  // the observer chose to keep it open
  clickAt({20, 580});
  EXPECT_EQ(requests, (std::vector<CloseReason>{CloseReason::Escape, CloseReason::OutsideClick}));
  EXPECT_FALSE(engine::activeModal(root).is_valid());
}

TEST_F(ModalTest, ClosingItGivesInputBack) {
  dialog.add<engine::Hidden>();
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
                                 .set<engine::LayoutContainer>({})
                                 .set<engine::LayoutItem>({engine::SizeRule::fixed(100), engine::SizeRule::fixed(50)})
                                 .set<engine::ScrollContainer>({.smooth = false});
  for (int i = 0; i < 5; ++i) {
    world.entity().child_of(list).set<engine::LayoutItem>({engine::SizeRule::fixed(100), engine::SizeRule::fixed(40)});
  }
  frame();
  const glm::vec2 inside = centerOf(list) + glm::vec2{50, 25};
  frame({.position = inside, .wheel = {0, -1}});
  EXPECT_EQ(list.get<engine::ScrollContainer>().offset.y, 0.0F);
  dialog.add<engine::Hidden>();
  frame();
  frame({.position = inside, .wheel = {0, -1}});
  EXPECT_GT(list.get<engine::ScrollContainer>().offset.y, 0.0F);
}

}  // namespace
