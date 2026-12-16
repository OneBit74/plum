#include <gtest/gtest.h>

#include <vector>

#include "engine/ecs/components.hpp"
#include "engine/ecs/modal.hpp"
#include "engine/ecs/ui.hpp"
#include "engine/ecs/widgets.hpp"
#include "mocks.hpp"

namespace {

using engine::ContextMenu;
using engine::ContextMenuItem;
using engine::ContextMenuPopup;
using engine::InputEvent;
using engine::Key;
using engine::KeyAction;
using engine::KeyEvent;
using engine::MenuChosen;
using engine::Transform2D;
using ::testing::NiceMock;
using ::testing::Return;

class ContextMenuTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
    // A row with the menu; its label is what the pointer hits.
    row = box({200, 200}, {200, 30}, root)
              .add<engine::Focusable>()
              .set<ContextMenu>({.items = {{"Open"}, {"Rename", false}, {"Delete"}}});
    row.observe<MenuChosen>([this](MenuChosen& chosen) { chosen_.push_back(chosen.index); });
    other = box({200, 400}, {100, 30}, root).add<engine::Focusable>();
    frame();
  }

  flecs::entity box(glm::vec2 at, glm::vec2 size, flecs::entity parent) {
    return world.entity().child_of(parent)
        .set<Transform2D>({.position = at})
        .set<engine::BoxVisual>({.size = size})
        .add<engine::Interactive>();
  }
  void frame(engine::PointerState pointer = {}, std::vector<InputEvent> events = {}) {
    pointer.inside = true;
    ui.update(root, {.pointer = pointer, .events = events}, renderer);
  }
  void rightClick(glm::vec2 at) { frame({.position = at, .secondaryPresses = {at}}); }
  void click(glm::vec2 at) {
    frame({.position = at, .primaryDown = true});
    frame({.position = at});
  }
  void press(Key key, bool shift = false) {
    frame({}, {KeyEvent{.key = key, .action = KeyAction::Press, .modifiers = {.shift = shift}}});
  }
  flecs::entity popup() { return row.get<ContextMenu>().popup; }
  flecs::entity item(int index) {
    flecs::entity found;
    popup().children([&](flecs::entity c) {
      if (const ContextMenuItem* i = c.try_get<ContextMenuItem>(); i != nullptr && i->index == index) {
        found = c;
      }
    });
    return found;
  }
  glm::vec2 centerOf(flecs::entity e) {
    return glm::vec2{e.get<engine::WorldTransform2D>().matrix * glm::vec3{e.get<engine::LayoutRect>().size * 0.5F, 1.0F}};
  }

  flecs::world world;
  engine::UiSystem ui{world};
  NiceMock<engine::testing_support::MockRenderer> renderer;
  flecs::entity root = world.entity().set<Transform2D>({});
  flecs::entity row, other;
  std::vector<int> chosen_;
};

TEST_F(ContextMenuTest, ARightClickOpensItThereWithDisabledItemsDim) {
  rightClick({210, 205});
  frame();
  ASSERT_TRUE(popup().is_valid());
  EXPECT_EQ(popup().get<ContextMenuPopup>().owner, row);
  EXPECT_EQ(popup().get<Transform2D>().position, glm::vec2(210, 205));  // its top-left at the pointer
  EXPECT_TRUE(item(0).has<engine::Interactive>());
  EXPECT_FALSE(item(1).has<engine::Interactive>());  // disabled
  EXPECT_EQ(ui.focus().focused(), popup());           // it takes the keyboard
}

TEST_F(ContextMenuTest, CtrlClickOpensItWithTheMacStyleAndClicksNothing) {
  int clicks = 0;
  row.observe<engine::Click>([&](engine::Click&) { ++clicks; });
  const engine::KeyModifiers ctrl{.control = true};
  auto ctrlClick = [&](glm::vec2 at) {
    // Press and hold a frame, then release: the way a real click arrives.
    frame({.position = at, .primaryDown = true, .buttonEvents = {{true, at, ctrl}}, .modifiers = ctrl});
    frame({.position = at, .primaryDown = true, .modifiers = ctrl});
    frame({.position = at, .buttonEvents = {{false, at, ctrl}}});
  };
  // Standard style: an ordinary click (with Ctrl held).
  engine::setShortcutStyle(world, engine::ShortcutStyle::Standard);
  ctrlClick({210, 205});
  EXPECT_EQ(clicks, 1);
  EXPECT_FALSE(popup().is_valid());
  // Mac style: a context request at the press, no press, no click.
  engine::setShortcutStyle(world, engine::ShortcutStyle::Mac);
  ctrlClick({220, 206});
  frame();
  EXPECT_EQ(clicks, 1);
  EXPECT_FALSE(row.has<engine::Pressed>());
  ASSERT_TRUE(popup().is_valid());
  EXPECT_EQ(popup().get<Transform2D>().position, glm::vec2(220, 206));
  // A plain click still chooses an item.
  click(centerOf(item(2)));
  EXPECT_EQ(chosen_, std::vector<int>{2});
}

TEST(ContextClicksTest, OnlyCtrlPressesAndTheirReleasesAreTaken) {
  engine::ContextClicks filter;
  const engine::KeyModifiers ctrl{.control = true};
  using engine::PointerState;
  // A Ctrl press, then a plain click, in one frame.
  PointerState in{.position = {5, 5},
                  .buttonEvents = {{true, {1, 1}, ctrl}, {false, {1, 1}, {}}, {true, {3, 3}, {}}, {false, {3, 3}, {}}}};
  PointerState out = filter.filter(in, engine::ShortcutStyle::Mac);
  EXPECT_EQ(out.secondaryPresses, std::vector<glm::vec2>{glm::vec2(1, 1)});
  ASSERT_EQ(out.buttonEvents.size(), 2U);
  EXPECT_EQ(out.buttonEvents[0].position, glm::vec2(3, 3));
  // A hand-built held Ctrl press (no events): the button counts as up until released.
  out = filter.filter({.primaryDown = true, .modifiers = ctrl}, engine::ShortcutStyle::Mac);
  EXPECT_FALSE(out.primaryDown);
  EXPECT_EQ(out.secondaryPresses.size(), 1U);
  out = filter.filter({.primaryDown = true}, engine::ShortcutStyle::Mac);
  EXPECT_FALSE(out.primaryDown);
  EXPECT_TRUE(out.secondaryPresses.empty());
  out = filter.filter({}, engine::ShortcutStyle::Mac);
  EXPECT_TRUE(out.buttonEvents.empty());
  out = filter.filter({.primaryDown = true}, engine::ShortcutStyle::Mac);
  EXPECT_TRUE(out.primaryDown);  // a plain press goes through
  // Other styles: untouched.
  out = filter.filter({.buttonEvents = {{true, {1, 1}, ctrl}}}, engine::ShortcutStyle::Standard);
  EXPECT_TRUE(out.secondaryPresses.empty());
  EXPECT_EQ(out.buttonEvents.size(), 1U);
}

TEST_F(ContextMenuTest, ClickingAnItemChoosesItAndClosesTheMenu) {
  rightClick({210, 205});
  frame();
  click(centerOf(item(1)));  // disabled: nothing
  EXPECT_TRUE(chosen_.empty());
  EXPECT_TRUE(popup().is_valid());
  click(centerOf(item(2)));
  EXPECT_EQ(chosen_, std::vector<int>{2});
  frame();
  EXPECT_FALSE(popup().is_valid());
}

TEST_F(ContextMenuTest, KeysMoveSkippingDisabledItemsAndFocusComesBack) {
  ui.focus().focus(row);
  press(Key::F10, true);  // Shift+F10: for the focused entity
  frame();
  ASSERT_TRUE(popup().is_valid());
  EXPECT_EQ(ui.focus().focused(), popup());
  press(Key::Down);
  EXPECT_EQ(row.get<ContextMenu>().highlighted, 0);
  press(Key::Down);
  EXPECT_EQ(row.get<ContextMenu>().highlighted, 2);  // Rename is disabled
  press(Key::Enter);
  EXPECT_EQ(chosen_, std::vector<int>{2});
  frame();
  frame();
  EXPECT_EQ(ui.focus().focused(), row);  // back where it was
}

TEST_F(ContextMenuTest, EscapeClosesAndAClickElsewhereClosesWithoutTakingFocusBack) {
  ui.focus().focus(row);
  rightClick({210, 205});
  frame();
  press(Key::Escape);
  frame();
  frame();
  EXPECT_FALSE(popup().is_valid());
  EXPECT_EQ(ui.focus().focused(), row);
  rightClick({210, 205});
  frame();
  ASSERT_TRUE(popup().is_valid());
  click({200, 400});  // the other focusable
  frame();
  frame();
  EXPECT_FALSE(popup().is_valid());
  EXPECT_EQ(ui.focus().focused(), other);
  EXPECT_TRUE(chosen_.empty());
}

TEST_F(ContextMenuTest, ItIsAskedForFromInsideAndNotFromBehindAModal) {
  const flecs::entity label = box({0, 0}, {50, 20}, row);  // a child: the request bubbles up
  (void)label;
  rightClick({200, 200});
  frame();
  EXPECT_TRUE(popup().is_valid());
  press(Key::Escape);
  frame();
  world.entity().child_of(root)
      .set<Transform2D>({.position = {600, 500}})
      .set<engine::BoxVisual>({.size = {100, 100}})
      .set<engine::Modal>({});
  frame();
  rightClick({210, 205});
  frame();
  EXPECT_FALSE(popup().is_valid());
}

}  // namespace
