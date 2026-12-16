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
