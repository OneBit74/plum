// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "ui_fixture.hpp"

namespace {

using plum::ContextMenu;
using plum::ContextMenuItem;
using plum::ContextMenuPopup;
using plum::InputEvent;
using plum::Key;
using plum::KeyAction;
using plum::KeyEvent;
using plum::MenuChosen;
using plum::Transform2D;
using ::testing::Return;

class ContextMenuTest : public plum::testing_support::UiFixture {
 protected:
  void SetUp() override {
    // A row with the menu; its label is what the pointer hits.
    row = box({200, 200}, {200, 30}, root)
              .add<plum::Focusable>()
              .set<ContextMenu>({.items = {{"Open"}, {"Rename", false}, {"Delete"}}});
    row.observe<MenuChosen>([this](MenuChosen& chosen) { chosen_.push_back(chosen.index); });
    other = box({200, 400}, {100, 30}, root).add<plum::Focusable>();
    frame();
  }

  flecs::entity box(glm::vec2 at, glm::vec2 size, flecs::entity parent) {
    return world.entity().child_of(parent)
        .set<Transform2D>({.position = at})
        .set<plum::BoxVisual>({.size = size})
        .add<plum::Interactive>();
  }
  void frame(plum::PointerState pointer = {}, std::vector<InputEvent> events = {}) {
    pointer.inside = true;
    seconds += 1.0F / 60.0F;
    ui.update(root, {.pointer = pointer, .events = events, .seconds = seconds}, renderer);
  }
  void rightClick(glm::vec2 at) { frame({.position = at, .secondaryPresses = {at}}); }
  void click(glm::vec2 at) {
    frame({.position = at, .primaryDown = true});
    frame({.position = at});
  }
  void press(Key key, bool shift = false) {
    frame({}, {KeyEvent{.key = key, .action = KeyAction::Press, .modifiers = {.shift = shift}}});
  }
  flecs::entity popup() { return row.get<plum::ContextMenuState>().popup; }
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
    return glm::vec2{e.get<plum::WorldTransform2D>().matrix * glm::vec3{e.get<plum::LayoutRect>().size * 0.5F, 1.0F}};
  }

  flecs::entity row, other;
  std::vector<int> chosen_;
  float seconds = 1.0F;
};

TEST_F(ContextMenuTest, ARightClickOpensItThereWithDisabledItemsDim) {
  rightClick({210, 205});
  frame();
  ASSERT_TRUE(popup().is_valid());
  EXPECT_EQ(popup().get<ContextMenuPopup>().owner, row);
  EXPECT_EQ(popup().get<Transform2D>().position, glm::vec2(210, 205));  // its top-left at the pointer
  EXPECT_TRUE(item(0).has<plum::Interactive>());
  EXPECT_FALSE(item(1).has<plum::Interactive>());  // disabled
  EXPECT_EQ(ui.focus().focused(), popup());           // it takes the keyboard
}

TEST_F(ContextMenuTest, CtrlClickOpensItWithTheMacStyleAndClicksNothing) {
  int clicks = 0;
  row.observe<plum::Click>([&](plum::Click&) { ++clicks; });
  const plum::KeyModifiers ctrl{.control = true};
  auto ctrlClick = [&](glm::vec2 at) {
    // Press and hold a frame, then release: the way a real click arrives.
    frame({.position = at, .primaryDown = true, .buttonEvents = {{true, at, ctrl}}, .modifiers = ctrl});
    frame({.position = at, .primaryDown = true, .modifiers = ctrl});
    frame({.position = at, .buttonEvents = {{false, at, ctrl}}});
  };
  // Standard style: an ordinary click (with Ctrl held).
  plum::setShortcutStyle(world, plum::ShortcutStyle::Standard);
  ctrlClick({210, 205});
  EXPECT_EQ(clicks, 1);
  EXPECT_FALSE(popup().is_valid());
  // Mac style: a context request at the press, no press, no click.
  plum::setShortcutStyle(world, plum::ShortcutStyle::Mac);
  ctrlClick({220, 206});
  frame();
  EXPECT_EQ(clicks, 1);
  EXPECT_FALSE(row.has<plum::Pressed>());
  ASSERT_TRUE(popup().is_valid());
  EXPECT_EQ(popup().get<Transform2D>().position, glm::vec2(220, 206));
  // A plain click still chooses an item.
  click(centerOf(item(2)));
  EXPECT_EQ(chosen_, std::vector<int>{2});
}

TEST(ContextClicksTest, OnlyCtrlPressesAndTheirReleasesAreTaken) {
  plum::ContextClicks filter;
  const plum::KeyModifiers ctrl{.control = true};
  using plum::PointerState;
  // A Ctrl press, then a plain click, in one frame.
  PointerState in{.position = {5, 5},
                  .buttonEvents = {{true, {1, 1}, ctrl}, {false, {1, 1}, {}}, {true, {3, 3}, {}}, {false, {3, 3}, {}}}};
  PointerState out = filter.filter(in, plum::ShortcutStyle::Mac);
  EXPECT_EQ(out.secondaryPresses, std::vector<glm::vec2>{glm::vec2(1, 1)});
  ASSERT_EQ(out.buttonEvents.size(), 2U);
  EXPECT_EQ(out.buttonEvents[0].position, glm::vec2(3, 3));
  // A hand-built held Ctrl press (no events): the button counts as up until released.
  out = filter.filter({.primaryDown = true, .modifiers = ctrl}, plum::ShortcutStyle::Mac);
  EXPECT_FALSE(out.primaryDown);
  EXPECT_EQ(out.secondaryPresses.size(), 1U);
  out = filter.filter({.primaryDown = true}, plum::ShortcutStyle::Mac);
  EXPECT_FALSE(out.primaryDown);
  EXPECT_TRUE(out.secondaryPresses.empty());
  out = filter.filter({}, plum::ShortcutStyle::Mac);
  EXPECT_TRUE(out.buttonEvents.empty());
  out = filter.filter({.primaryDown = true}, plum::ShortcutStyle::Mac);
  EXPECT_TRUE(out.primaryDown);  // a plain press goes through
  // Other styles: untouched.
  out = filter.filter({.buttonEvents = {{true, {1, 1}, ctrl}}}, plum::ShortcutStyle::Standard);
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
  EXPECT_EQ(row.get<plum::ContextMenuState>().highlighted, 0);
  press(Key::Down);
  EXPECT_EQ(row.get<plum::ContextMenuState>().highlighted, 2);  // Rename is disabled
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
      .set<plum::BoxVisual>({.size = {100, 100}})
      .set<plum::Modal>({});
  frame();
  rightClick({210, 205});
  frame();
  EXPECT_FALSE(popup().is_valid());
}

// What is typed in the frame that opens the menu: its popup, and with it the focus, comes later.
TEST_F(ContextMenuTest, KeysOfTheFrameThatOpensItAreItsOwn) {
  using plum::TextEvent;
  std::vector<Key> heard;
  std::vector<char32_t> typed;
  other.observe<plum::KeyInput>([&](plum::KeyInput& input) { heard.push_back(input.event.key); });
  other.observe<plum::TextInput>([&](plum::TextInput& input) { typed.push_back(input.codepoint); });
  std::vector<Key> atRoot;
  root.observe<plum::KeyInput>([&](plum::KeyInput& input) { atRoot.push_back(input.event.key); });
  const auto pressed = [](Key key) { return InputEvent{KeyEvent{.key = key, .action = KeyAction::Press}}; };
  ui.focus().focus(other);
  row.remove<plum::Focusable>();
  row.add<plum::KeepsFocus>();
  frame({.position = {210, 205}, .secondaryPresses = {{210, 205}}},
        {pressed(Key::Down), TextEvent{U'x'}, pressed(Key::Tab), pressed(Key::Down), pressed(Key::S),
         KeyEvent{.key = Key::A, .action = KeyAction::Release}});
  EXPECT_EQ(ui.focus().focused(), other) << "Tab moved nothing";
  EXPECT_EQ(heard, std::vector{Key::A}) << "only what it had heard pressed";
  EXPECT_TRUE(typed.empty());
  EXPECT_EQ(atRoot, (std::vector{Key::S, Key::A})) << "what a menu has no use for goes on as from its popup";
  EXPECT_EQ(row.get<plum::ContextMenuState>().highlighted, 2);  // past the disabled one
  frame();
  EXPECT_EQ(ui.focus().focused(), popup());
  press(Key::Escape);
  frame();
  EXPECT_EQ(ui.focus().focused(), other);
  // Chosen before there was a popup.
  frame({.position = {210, 205}, .secondaryPresses = {{210, 205}}}, {pressed(Key::Down), pressed(Key::Enter), pressed(Key::Z)});
  EXPECT_EQ(chosen_, std::vector{0});
  EXPECT_EQ(heard, (std::vector{Key::A, Key::Z})) << "and the keyboard is back";
  frame();
  EXPECT_FALSE(popup().is_valid());
  EXPECT_EQ(ui.focus().focused(), other);
}

TEST_F(ContextMenuTest, HidingItsOwnerOrWhatIsAroundItClosesIt) {
  const flecs::entity panel = world.entity().child_of(root).set<Transform2D>({});
  row.child_of(panel);
  for (const flecs::entity hidden : {row, panel}) {
    plum::openContextMenu(row, {120, 120});
    frame();
    ASSERT_TRUE(popup().is_alive());
    const flecs::entity shown = popup();
    hidden.add<plum::Hidden>();
    frame();
    EXPECT_FALSE(shown.is_alive());
    EXPECT_FALSE(row.get<plum::ContextMenuState>().open);
    hidden.remove<plum::Hidden>();
    frame();
    EXPECT_FALSE(row.get<plum::ContextMenuState>().open) << "shown again it stays closed";
  }
}

}  // namespace

// --- Separators and submenus ---

class SubmenuTest : public ContextMenuTest {
 protected:
  void SetUp() override {
    ContextMenuTest::SetUp();
    // Open | --- | Share > (Mail, Link > (Copy, QR)) | Delete
    plum::MenuItem share{.label = "Share",
                           .submenu = {{.label = "Mail"}, {.label = "Link", .submenu = {{.label = "Copy"}, {.label = "QR"}}}}};
    row.set<ContextMenu>({.items = {{.label = "Open"}, {.separator = true}, share, {.label = "Delete"}}});
    row.observe<MenuChosen>([this](MenuChosen& chosen) { paths_.push_back(chosen.path); });
    frame();
  }
  flecs::entity popupAt(int level) {
    const plum::ContextMenuState& m = row.get<plum::ContextMenuState>();
    if (level == 0) {
      return m.popup;
    }
    return static_cast<std::size_t>(level) <= m.submenus.size() ? m.submenus[static_cast<std::size_t>(level - 1)].popup
                                                               : flecs::entity{};
  }
  flecs::entity rowIn(flecs::entity popup, int index) {
    flecs::entity found;
    popup.children([&](flecs::entity c) {
      if (const ContextMenuItem* i = c.try_get<ContextMenuItem>(); i != nullptr && i->index == index) {
        found = c;
      }
    });
    return found;
  }
  void hover(glm::vec2 at) {
    frame({.position = at});  // Hovered is set at the end of this frame
    frame({.position = at});  // the menu follows it in this one
    rest(at);
  }
  // Waits past the submenu delay without moving.
  void rest(glm::vec2 at) {
    seconds += 0.3F;
    frame({.position = at});  // the delay is over: submenus switch
    frame({.position = at});  // the new popup is laid out and placed
  }
  glm::vec2 topRight(flecs::entity popup) {
    return glm::vec2{popup.get<plum::WorldTransform2D>().matrix *
                     glm::vec3{popup.get<plum::LayoutRect>().size.x, 0.0F, 1.0F}};
  }
  std::vector<std::vector<int>> paths_;
};

TEST_F(SubmenuTest, SeparatorsAreLinesTheKeyboardAndPointerPassOver) {
  rightClick({210, 205});
  frame();
  const flecs::entity separator = rowIn(popupAt(0), 1);
  ASSERT_TRUE(separator.has<plum::MenuSeparator>());
  EXPECT_FALSE(separator.has<plum::Interactive>());
  press(Key::Down);
  press(Key::Down);
  EXPECT_EQ(row.get<plum::ContextMenuState>().highlighted, 2);  // past the separator
  press(Key::Up);
  EXPECT_EQ(row.get<plum::ContextMenuState>().highlighted, 0);
}

TEST_F(SubmenuTest, HoverOpensASubmenuBesideItsRowAndAClickChoosesInIt) {
  rightClick({210, 205});
  frame();
  const flecs::entity top = popupAt(0);
  hover(centerOf(rowIn(top, 2)));
  const flecs::entity share = popupAt(1);
  ASSERT_TRUE(share.is_valid());
  EXPECT_EQ(share.get<ContextMenuPopup>().level, 1);
  // To the right of the top menu, its first row level with the Share row.
  const glm::vec2 topRight = glm::vec2{top.get<plum::WorldTransform2D>().matrix *
                                       glm::vec3{top.get<plum::LayoutRect>().size.x, 0.0F, 1.0F}};
  EXPECT_NEAR(share.get<Transform2D>().position.x, topRight.x - 2.0F, 0.01F);
  EXPECT_NEAR(centerOf(rowIn(share, 0)).y, centerOf(rowIn(top, 2)).y, 0.5F);
  // Into the submenu and on to Link's submenu.
  hover(centerOf(rowIn(share, 1)));
  ASSERT_TRUE(popupAt(2).is_valid());
  EXPECT_EQ(ui.focus().focused(), top);  // the top menu keeps the keyboard
  click(centerOf(rowIn(popupAt(2), 1)));
  EXPECT_EQ(paths_, (std::vector<std::vector<int>>{{2, 1, 1}}));
  EXPECT_EQ(chosen_, std::vector<int>{1});  // index: within its own menu
  frame();
  EXPECT_FALSE(popupAt(0).is_valid());
  std::size_t popups = 0;
  world.each([&](flecs::entity, const ContextMenuPopup&) { ++popups; });
  EXPECT_EQ(popups, 0U);
}

TEST_F(SubmenuTest, HoveringAPlainItemClosesTheSubmenu) {
  rightClick({210, 205});
  frame();
  hover(centerOf(rowIn(popupAt(0), 2)));
  ASSERT_TRUE(popupAt(1).is_valid());
  const flecs::entity share = popupAt(1);
  hover(centerOf(rowIn(popupAt(0), 3)));
  EXPECT_TRUE(row.get<plum::ContextMenuState>().submenus.empty());
  EXPECT_FALSE(share.is_alive());
  EXPECT_EQ(row.get<plum::ContextMenuState>().highlighted, 3);
}

TEST_F(SubmenuTest, KeysOpenAndCloseSubmenus) {
  ui.focus().focus(row);
  press(Key::F10, true);
  frame();
  press(Key::Down);
  press(Key::Down);  // Share
  press(Key::Right);
  frame();
  ASSERT_EQ(row.get<plum::ContextMenuState>().submenus.size(), 1U);
  EXPECT_EQ(row.get<plum::ContextMenuState>().submenus[0].highlighted, 0);  // Mail
  press(Key::Down);
  press(Key::Enter);  // Link: opens its submenu
  frame();
  ASSERT_EQ(row.get<plum::ContextMenuState>().submenus.size(), 2U);
  press(Key::Left);
  EXPECT_EQ(row.get<plum::ContextMenuState>().submenus.size(), 1U);
  press(Key::Escape);  // closes the submenu, not the menu
  frame();
  EXPECT_TRUE(row.get<plum::ContextMenuState>().submenus.empty());
  EXPECT_TRUE(popupAt(0).is_valid());
  press(Key::Down);
  press(Key::Space);  // Delete
  EXPECT_EQ(paths_, (std::vector<std::vector<int>>{{3}}));
  frame();
  frame();
  EXPECT_EQ(ui.focus().focused(), row);
}

TEST_F(SubmenuTest, ASubmenuOpensToTheLeftWithoutRoomOnTheRight) {
  ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{240, 600}));
  rightClick({210, 205});
  frame();
  frame();
  const flecs::entity top = popupAt(0);
  hover(centerOf(rowIn(top, 2)));
  const flecs::entity share = popupAt(1);
  ASSERT_TRUE(share.is_valid());
  const float topLeft = top.get<plum::WorldTransform2D>().matrix[2].x;
  EXPECT_NEAR(share.get<Transform2D>().position.x + share.get<plum::LayoutRect>().size.x, topLeft + 2.0F, 0.01F);
}

TEST_F(SubmenuTest, ASubmenuOpensOnlyAfterThePointerRestedOnItsRow) {
  rightClick({210, 205});
  frame();
  const glm::vec2 at = centerOf(rowIn(popupAt(0), 2));
  frame({.position = at});
  frame({.position = at});
  EXPECT_EQ(row.get<plum::ContextMenuState>().highlighted, 2);  // the highlight moves at once
  EXPECT_TRUE(row.get<plum::ContextMenuState>().submenus.empty());
  EXPECT_NEAR(plum::takeFrameDemand(world), 0.25F, 0.001F);  // a frame at the deadline
  seconds += 0.2F;
  frame({.position = at});
  EXPECT_TRUE(row.get<plum::ContextMenuState>().submenus.empty());
  seconds += 0.1F;
  frame({.position = at});
  ASSERT_EQ(row.get<plum::ContextMenuState>().submenus.size(), 1U);
  EXPECT_EQ(row.get<plum::ContextMenuState>().submenus[0].item, 2);
}

TEST_F(SubmenuTest, AClickOnASubmenuRowOpensItAtOnce) {
  rightClick({210, 205});
  frame();
  click(centerOf(rowIn(popupAt(0), 2)));
  ASSERT_EQ(row.get<plum::ContextMenuState>().submenus.size(), 1U);
  EXPECT_EQ(row.get<plum::ContextMenuState>().submenus[0].highlighted, 0);
}

TEST_F(SubmenuTest, CrossingARowOnTheWayIntoTheSubmenuKeepsItOpen) {
  rightClick({210, 205});
  frame();
  const flecs::entity top = popupAt(0);
  hover(centerOf(rowIn(top, 2)));
  const flecs::entity share = popupAt(1);
  ASSERT_TRUE(share.is_valid());
  // Diagonally down over Delete, towards the submenu's left edge.
  const glm::vec2 overDelete{topRight(top).x - 4.0F, centerOf(rowIn(top, 3)).y};
  frame({.position = overDelete});
  frame({.position = overDelete});
  EXPECT_EQ(row.get<plum::ContextMenuState>().highlighted, 2);  // Share stays highlighted
  // On into the submenu, well within the delay: nothing switches.
  const glm::vec2 mail = centerOf(rowIn(share, 0));
  frame({.position = mail});
  frame({.position = mail});
  rest(mail);
  ASSERT_EQ(row.get<plum::ContextMenuState>().submenus.size(), 1U);
  EXPECT_TRUE(share.is_alive());
  EXPECT_EQ(row.get<plum::ContextMenuState>().highlighted, 2);
  EXPECT_EQ(row.get<plum::ContextMenuState>().submenus[0].highlighted, 0);
}

TEST_F(SubmenuTest, RestingOnACrossedRowSwitchesAfterTheDelay) {
  rightClick({210, 205});
  frame();
  const flecs::entity top = popupAt(0);
  hover(centerOf(rowIn(top, 2)));
  const glm::vec2 overDelete{topRight(top).x - 4.0F, centerOf(rowIn(top, 3)).y};
  frame({.position = overDelete});
  frame({.position = overDelete});
  ASSERT_EQ(row.get<plum::ContextMenuState>().submenus.size(), 1U);
  rest(overDelete);
  EXPECT_TRUE(row.get<plum::ContextMenuState>().submenus.empty());
  EXPECT_EQ(row.get<plum::ContextMenuState>().highlighted, 3);
}

TEST_F(SubmenuTest, MovingAwayFromTheSubmenuHighlightsAtOnce) {
  rightClick({210, 205});
  frame();
  const flecs::entity top = popupAt(0);
  hover(centerOf(rowIn(top, 2)));
  // Down and to the left: away from the submenu.
  const glm::vec2 delete_{centerOf(rowIn(top, 3)).x - 30.0F, centerOf(rowIn(top, 3)).y};
  frame({.position = delete_});
  frame({.position = delete_});
  EXPECT_EQ(row.get<plum::ContextMenuState>().highlighted, 3);
  EXPECT_EQ(row.get<plum::ContextMenuState>().submenus.size(), 1U);  // closes after the delay
  rest(delete_);
  EXPECT_TRUE(row.get<plum::ContextMenuState>().submenus.empty());
}

TEST_F(SubmenuTest, ASubmenuStaysInFrontOfItsMenuWhenTheMenuHasFocusOrIsPressed) {
  rightClick({210, 205});
  frame();
  const flecs::entity top = popupAt(0);
  hover(centerOf(rowIn(top, 2)));
  const flecs::entity share = popupAt(1);
  ASSERT_TRUE(share.is_valid());
  ASSERT_EQ(ui.focus().focused(), top);
  // The top menu took focus when it opened (after the submenu opened, the stacking
  // ranks are rebuilt); the submenu must still be in front.
  const auto inFront = [&] {
    const flecs::entity sub = popupAt(1);
    return sub.is_valid() && sub.is_alive() &&
           plum::effectiveDrawOrder(sub).stack > plum::effectiveDrawOrder(top).stack;
  };
  EXPECT_TRUE(inFront());
  frame({.position = centerOf(rowIn(top, 0)), .primaryDown = true});  // a press on the menu
  EXPECT_TRUE(inFront());
}
