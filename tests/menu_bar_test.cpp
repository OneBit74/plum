// SPDX-License-Identifier: MPL-2.0
// MenuBar in the window (pointer, keyboard, shortcuts, edit commands) and in the system's menu
// bar (a fake one; the real one is in gpu/window_system_test.cpp).
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/clone.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/ui_texture.hpp"
#include "plum/ecs/widgets.hpp"
#include "fake_system_menu.hpp"
#include "fake_windows.hpp"
#include "ui_fixture.hpp"

namespace {

using namespace plum;

constexpr KeyModifiers kControl{.control = true};
constexpr KeyModifiers kCommand{.super = true};

// The window: tells whether it was asked to close.
class ClosableWindow final : public IWindow {
 public:
  void pollEvents() override {}
  [[nodiscard]] std::span<const InputEvent> inputEvents() const override { return {}; }
  [[nodiscard]] bool hadInput() const override { return false; }
  bool takeContentLost() override { return false; }
  [[nodiscard]] bool shouldClose() const override { return asked; }
  [[nodiscard]] bool isVisible() const override { return true; }
  [[nodiscard]] bool isFocused() const override { return focused; }
  void waitEvents(double /*timeoutSeconds*/) override {}
  void wake() override {}
  [[nodiscard]] FramebufferSize framebufferSize() const override { return {800, 600}; }
  [[nodiscard]] float contentScale() const override { return 1.0F; }
  [[nodiscard]] PointerState pointer() const override { return {}; }
  [[nodiscard]] NativeWindowHandle nativeHandle() const override { return {}; }
  void requestClose() override { asked = true; }

  bool asked{false};
  bool focused{true};
};

class MenuBarTest : public testing_support::UiFixture {
 protected:
  explicit MenuBarTest(IClipboard* clipboardUsed = nullptr) : UiFixture({800, 600}, clipboardUsed) {}
  void SetUp() override {
    setShortcutStyle(world, ShortcutStyle::Standard);
    bar = spawn(root, MenuBar{.menus = {
                                  {.label = "File", .submenu = {{.label = "New", .shortcut = {.key = Key::N}, .id = "new"}, {.label = "Save", .enabled = false, .shortcut = {.key = Key::S}, .id = "save"}, {.label = "Recent", .submenu = {{.label = "a.txt", .id = "a"}, {.label = "b.txt", .id = "b"}}}, {.separator = true}, {.label = "Quit", .id = "quit", .role = MenuRole::Quit}}},
                                  editMenu(),
                                  {.label = "Off", .enabled = false, .submenu = {{.label = "Never", .shortcut = {.key = Key::K}, .id = "never"}}},
                                  {.label = "View", .submenu = {{.label = "Grid", .checked = true, .shortcut = {.key = Key::F5, .primary = false}, .id = "grid"}}}}});
    bar.observe<MenuChosen>([this](MenuChosen& choice) {
      chosen.push_back(choice.id.empty() ? "role " + std::to_string(static_cast<int>(choice.role)) : choice.id);
      path = choice.path;
      choice.handled = handles;
    });
    frame();
    frame();
  }

  void uiFrame(std::vector<InputEvent> events = {}, PointerState pointer = {}) {
    pointer.inside = true;
    ui.update(root, {.pointer = std::move(pointer), .events = events, .seconds = 0.0F, .window = &window}, renderer);
  }
  flecs::entity title(int index) { return bar.get<MenuBarState>().titles.at(static_cast<std::size_t>(index)); }
  const ContextMenuState& menu(int index) { return title(index).get<ContextMenuState>(); }
  // Which menus are open.
  std::vector<int> open() {
    std::vector<int> found;
    for (int i = 0; i < static_cast<int>(bar.get<MenuBarState>().titles.size()); ++i) {
      if (menu(i).open) {
        found.push_back(i);
      }
    }
    return found;
  }
  flecs::entity row(flecs::entity popup, int index) {
    flecs::entity found;
    popup.children([&](flecs::entity child) {
      if (const auto* item = child.try_get<ContextMenuItem>(); item != nullptr && item->index == index) {
        found = child;
      }
    });
    return found;
  }
  flecs::entity field(const std::string& text) {
    const flecs::entity made = spawn(root, Transform2D{.position = {100, 300}}, TextField{});
    made.ensure<TextField>().text = text;
    frame();
    requestFocus(world, made);
    frame();
    EXPECT_TRUE(made.has<Focused>());
    return made;
  }
  std::size_t popups() {
    std::size_t count = 0;
    world.each([&count](const ContextMenuPopup&) { ++count; });
    return count;
  }

  ClosableWindow window;
  flecs::entity bar;
  std::vector<std::string> chosen;
  std::vector<int> path;
  bool handles{false};
};

TEST(ShortcutTest, IsWrittenAndMatchedInBothStyles) {
  const Shortcut save{.key = Key::S, .shift = true};
  EXPECT_EQ(shortcutText(save, ShortcutStyle::Standard), "Ctrl+Shift+S");
  EXPECT_EQ(shortcutText(save, ShortcutStyle::Mac), "\u21E7\u2318S");
  EXPECT_EQ(shortcutText({.key = Key::F5, .primary = false}, ShortcutStyle::Standard), "F5");
  EXPECT_EQ(shortcutText({.key = Key::Num0}, ShortcutStyle::Standard), "Ctrl+0");
  EXPECT_EQ(shortcutText({.key = Key::Minus, .alt = true}, ShortcutStyle::Standard), "Ctrl+Alt+-");
  EXPECT_EQ(shortcutText({}, ShortcutStyle::Mac), "");
  for (const ShortcutStyle style : {ShortcutStyle::Standard, ShortcutStyle::Mac}) {
    EXPECT_TRUE(matchesShortcut(save, keyOf(save, style), style));
    EXPECT_FALSE(matchesShortcut({.key = Key::S}, keyOf(save, style), style));  // Shift is held
    KeyEvent both = keyOf(save, style);
    both.modifiers.control = both.modifiers.super = true;
    EXPECT_FALSE(matchesShortcut(save, both, style));
  }
  EXPECT_FALSE(matchesShortcut({}, {}, ShortcutStyle::Standard));
}

TEST_F(MenuBarTest, AClickOpensAMenuBelowItsTitleAndAnotherClosesIt) {
  EXPECT_FLOAT_EQ(bar.get<LayoutRect>().size.x, 800.0F);  // as wide as the window
  click(center(title(0)));
  frame();
  ASSERT_EQ(open(), std::vector{0});
  const flecs::entity popup = menu(0).popup;
  const glm::vec2 below = transformPoint(title(0).get<WorldTransform2D>().matrix, {0.0F, title(0).get<LayoutRect>().size.y});
  EXPECT_EQ(transformPoint(popup.get<WorldTransform2D>().matrix, {0, 0}), below);
  EXPECT_EQ(menu(0).highlighted, -1);  // the pointer opened it
  click(center(title(0)));
  frame();
  EXPECT_TRUE(open().empty());
  EXPECT_EQ(popups(), 0U);
  // A click elsewhere closes it too.
  click(center(title(0)));
  frame();
  click({700, 500});
  frame();
  EXPECT_TRUE(open().empty());
  EXPECT_TRUE(chosen.empty());
}

TEST_F(MenuBarTest, HoveringMovesBetweenMenusOnlyWhileOneIsOpen) {
  frame({.position = center(title(1))});
  frame({.position = center(title(1))});
  EXPECT_TRUE(open().empty());
  click(center(title(0)));
  frame({.position = center(title(0))});
  frame({.position = center(title(1))});
  frame({.position = center(title(1))});
  EXPECT_EQ(open(), std::vector{1});
  EXPECT_EQ(popups(), 1U);
  // A disabled menu does not open; the open one stays.
  frame({.position = center(title(2))});
  frame({.position = center(title(2))});
  EXPECT_EQ(open(), std::vector{1});
}

TEST_F(MenuBarTest, WorksTurnedAndScaled) {
  bar.set<LayoutItem>({});
  bar.set<Transform2D>({.position = {400, 300}, .rotation = 2.0F, .scale = {1.5F, 1.5F}});
  frame();
  frame();
  // Beside the titles, but inside their upright bounds.
  const glm::vec2 size = bar.get<LayoutRect>().size;
  click(transformPoint(bar.get<WorldTransform2D>().matrix, {size.x * 0.5F, size.y + 6.0F}));
  frame();
  EXPECT_TRUE(open().empty());
  click(center(title(0)));
  frame();
  EXPECT_EQ(open(), std::vector{0});
  frame({.position = center(title(3))});
  frame({.position = center(title(3))});
  EXPECT_EQ(open(), std::vector{3});
}

TEST_F(MenuBarTest, AClickOnAnItemChoosesItWithItsPathAndId) {
  click(center(title(0)));
  frame();
  click(center(row(menu(0).popup, 0)));
  EXPECT_EQ(chosen, std::vector<std::string>{"new"});
  EXPECT_EQ(path, (std::vector{0, 0}));
  frame();
  EXPECT_TRUE(open().empty());
}

TEST_F(MenuBarTest, TheKeyboardGoesToTheTitlesAndBack) {
  const flecs::entity before = field("text");
  press(Key::F10);
  frame();
  EXPECT_TRUE(title(0).has<Focused>());
  EXPECT_TRUE(open().empty());
  press(Key::Left);  // wraps
  frame();
  EXPECT_TRUE(title(3).has<Focused>());
  press(Key::Left);  // past the disabled one
  frame();
  EXPECT_TRUE(title(1).has<Focused>());
  press(Key::Escape);
  frame();
  EXPECT_TRUE(before.has<Focused>());
  press(Key::F10);
  frame();
  press(Key::Down);
  frame();
  EXPECT_EQ(open(), std::vector{0});
  EXPECT_EQ(menu(0).highlighted, 0);
  press(Key::F10);  // leaves an open menu too
  frame();
  frame();
  EXPECT_TRUE(open().empty());
  EXPECT_TRUE(before.has<Focused>());
}

TEST_F(MenuBarTest, ArrowsMoveBetweenOpenMenusAndIntoSubmenus) {
  const flecs::entity before = field("text");
  press(Key::F10);
  frame();
  press(Key::Enter);
  frame();
  press(Key::Right);
  frame();
  EXPECT_EQ(open(), std::vector{1});
  press(Key::Right);  // past the disabled menu
  frame();
  EXPECT_EQ(open(), std::vector{3});
  press(Key::Right);
  frame();
  ASSERT_EQ(open(), std::vector{0});
  press(Key::Down);  // past the disabled Save
  EXPECT_EQ(menu(0).highlighted, 2);
  press(Key::Right);
  EXPECT_EQ(menu(0).submenus.size(), 1U);
  press(Key::Left);  // the submenu first
  EXPECT_TRUE(menu(0).submenus.empty());
  EXPECT_EQ(open(), std::vector{0});
  press(Key::Right);
  frame();
  press(Key::Right);  // a plain item in a submenu: the next menu
  frame();
  EXPECT_EQ(open(), std::vector{1});
  press(Key::Left);
  frame();
  press(Key::End);
  press(Key::Up);
  press(Key::Right);
  press(Key::Down);
  press(Key::Enter);
  EXPECT_EQ(chosen, std::vector<std::string>{"b"});
  EXPECT_EQ(path, (std::vector{0, 2, 1}));
  frame();
  EXPECT_TRUE(before.has<Focused>());  // through all the menus
  EXPECT_EQ(popups(), 0U);
}

TEST_F(MenuBarTest, KeysOfOneFrameFollowTheOpenMenu) {
  press(Key::F10);
  frame();
  press(Key::Enter);
  frame();
  // To View, whose popup is not there yet, and its first item.
  const auto key = [](Key k) { return InputEvent{KeyEvent{.key = k, .action = KeyAction::Press}}; };
  frame({}, {key(Key::Left), key(Key::Enter)});
  EXPECT_EQ(chosen, std::vector<std::string>{"grid"});
}

TEST_F(MenuBarTest, KeysOfTheFrameThatOpensAMenuFromItsTitleAreTheMenus) {
  const flecs::entity before = field("text");
  press(Key::F10);
  frame();
  const auto key = [](Key k) { return InputEvent{KeyEvent{.key = k, .action = KeyAction::Press}}; };
  frame({}, {key(Key::Enter), key(Key::Down), key(Key::Right), key(Key::Enter)});  // Recent > a.txt
  EXPECT_EQ(chosen, std::vector<std::string>{"a"});
  frame();
  EXPECT_TRUE(before.has<Focused>()) << "not the title";
}

TEST_F(MenuBarTest, ATapOfAltGoesThereUnlessSomethingCameBetween) {
  const auto alt = [](KeyAction action) {
    return InputEvent{KeyEvent{.key = Key::LeftAlt, .action = action, .modifiers = {.alt = action == KeyAction::Press}}};
  };
  field("a field does not keep it");
  uiFrame({alt(KeyAction::Press)});
  uiFrame({alt(KeyAction::Release)});
  uiFrame();
  EXPECT_TRUE(title(0).has<Focused>());
  press(Key::Escape);
  frame();

  uiFrame({alt(KeyAction::Press), KeyEvent{.key = Key::X, .modifiers = {.alt = true}}});
  uiFrame({alt(KeyAction::Release)});
  uiFrame();
  EXPECT_FALSE(title(0).has<Focused>());
  uiFrame({alt(KeyAction::Press)});
  uiFrame({}, {.position = {700, 500}, .primaryDown = true});  // Alt+drag
  uiFrame({alt(KeyAction::Release)});
  uiFrame();
  EXPECT_FALSE(title(0).has<Focused>());
  // Alt+Tab: the window system lets go of the key as the window loses the keyboard.
  uiFrame({alt(KeyAction::Press)});
  window.focused = false;
  uiFrame({alt(KeyAction::Release)});
  uiFrame();
  EXPECT_FALSE(title(0).has<Focused>());
  // Not on a Mac, where Option types characters; Ctrl+F2 there.
  window.focused = true;
  setShortcutStyle(world, ShortcutStyle::Mac);
  uiFrame({alt(KeyAction::Press), alt(KeyAction::Release)});
  uiFrame();
  EXPECT_FALSE(title(0).has<Focused>());
  press(Key::F2, kControl);
  frame();
  EXPECT_TRUE(title(0).has<Focused>());
}

TEST_F(MenuBarTest, ShortcutsChooseWhereverTheFocusIs) {
  press(Key::N, kControl);
  EXPECT_EQ(chosen, std::vector<std::string>{"new"});
  field("text");
  press(Key::N, kControl);
  press(Key::F5);
  EXPECT_EQ(chosen, (std::vector<std::string>{"new", "new", "grid"}));
  press(Key::S, kControl);  // disabled
  press(Key::K, kControl);  // in a disabled menu
  press(Key::N, {.shift = true, .control = true});
  frame({}, {KeyEvent{.key = Key::N, .action = KeyAction::Repeat, .modifiers = kControl}});
  frame({}, {KeyEvent{.key = Key::N, .action = KeyAction::Release, .modifiers = kControl}});
  EXPECT_EQ(chosen.size(), 3U);
  // The program's own handler of the key comes first.
  root.observe<KeyInput>([](KeyInput& input) { input.handled = input.event.key == Key::N; });
  press(Key::N, kControl);
  EXPECT_EQ(chosen.size(), 3U);
}

TEST_F(MenuBarTest, NoShortcutsOfAHiddenBarOrFromBehindAModal) {
  bar.add<Hidden>();
  press(Key::N, kControl);
  EXPECT_TRUE(chosen.empty());
  bar.remove<Hidden>();
  const flecs::entity dialog = makeWindow(root, {.position = {200, 200}});
  dialog.set<Modal>({});
  frame();
  press(Key::N, kControl);
  press(Key::F10);
  frame();
  EXPECT_TRUE(chosen.empty());
  EXPECT_FALSE(title(0).has<Focused>());
  click(center(title(0)));
  frame();
  EXPECT_TRUE(open().empty());
}

// A bar with room for `count` of its four titles (each as wide as its padding: the renderer has
// no fonts) and the one for the others, as wide.
class NarrowMenuBarTest : public MenuBarTest {
 protected:
  void SetUp() override {
    MenuBarTest::SetUp();
    padding = bar.get<LayoutContainer>().padding.x * 2.0F;
    step = title(0).get<LayoutRect>().size.x + bar.get<LayoutContainer>().gap;
  }
  void makeRoomFor(int count) {
    bar.set<LayoutItem>({SizeRule::fixed(padding + (step * static_cast<float>(count + 1)) - 2.0F), SizeRule::fit()});
    frame();
  }
  const MenuBarState& state() { return bar.get<MenuBarState>(); }
  std::vector<bool> shown() {
    std::vector<bool> found;
    for (const flecs::entity t : state().titles) {
      found.push_back(!t.has<Hidden>());
    }
    return found;
  }
  std::uint64_t layouts() { return world.get<LayoutCacheStats>().laidOut; }

  float padding{0.0F};
  float step{0.0F};
};

TEST_F(NarrowMenuBarTest, MenusThatDoNotFitAreInALastOneAndKeepTheirPaths) {
  EXPECT_FALSE(state().more.is_valid()) << "nothing is made while all fit";
  makeRoomFor(2);
  EXPECT_EQ(shown(), (std::vector{true, true, false, false}));
  EXPECT_EQ(state().shown, 2);
  const flecs::entity more = state().more;
  ASSERT_TRUE(more.is_valid() && !more.has<Hidden>());
  const float right = transformPoint(more.get<WorldTransform2D>().matrix, more.get<LayoutRect>().size).x;
  EXPECT_LE(right, bar.get<LayoutRect>().size.x);
  EXPECT_GT(more.get<Transform2D>().position.x, title(1).get<Transform2D>().position.x);
  click(center(more));
  frame();
  ASSERT_TRUE(more.get<ContextMenuState>().open);
  const flecs::entity popup = more.get<ContextMenuState>().popup;
  EXPECT_FALSE(row(popup, 0).has<Interactive>()) << "Off is disabled there too";
  click(center(row(popup, 1)));
  frame();
  ASSERT_EQ(more.get<ContextMenuState>().submenus.size(), 1U);
  click(center(row(more.get<ContextMenuState>().submenus[0].popup, 0)));
  EXPECT_EQ(chosen, std::vector<std::string>{"grid"});
  EXPECT_EQ(path, (std::vector{3, 0}));
  // The first ones as before, and shortcuts of all.
  click(center(title(0)));
  frame();
  click(center(row(menu(0).popup, 0)));
  EXPECT_EQ(path, (std::vector{0, 0}));
  frame();
  press(Key::F5);
  EXPECT_EQ(chosen, (std::vector<std::string>{"grid", "new", "grid"}));
  EXPECT_EQ(path, (std::vector{3, 0}));
}

TEST_F(NarrowMenuBarTest, EveryWidthIsDecidedAtOnceAndStays) {
  const float all = padding + (step * 4.0F) - bar.get<LayoutContainer>().gap;
  for (float width = all + 5.0F; width > 0.0F; width -= 1.0F) {
    SCOPED_TRACE(width);
    bar.set<LayoutItem>({SizeRule::fixed(width), SizeRule::fit()});
    frame();
    const int fitting = state().shown;
    EXPECT_EQ(fitting < 4, width < all - 0.5F);
    const std::uint64_t before = layouts();
    frame();
    frame();
    EXPECT_EQ(state().shown, fitting);
    EXPECT_EQ(layouts(), before) << "nothing left to lay out";
    if (width > padding + step) {
      EXPECT_FLOAT_EQ(bar.get<LayoutRect>().size.x, width);
    }
  }
  bar.set<LayoutItem>({SizeRule::grow(), SizeRule::fit()});
  frame();
  EXPECT_EQ(shown(), std::vector<bool>(4, true));
  EXPECT_TRUE(state().more.has<Hidden>());
}

TEST_F(NarrowMenuBarTest, ABarInAPanelIsAsNarrowAsThePanel) {
  const flecs::entity panel = spawn(root, LayoutContainer{.align = LayoutAlign::Stretch},
                                    LayoutItem{SizeRule::fixed(padding + (step * 3.0F)), SizeRule::fit()});
  const flecs::entity inside = spawn(panel, MenuBar{.menus = bar.get<MenuBar>().menus});
  frame();
  EXPECT_FLOAT_EQ(inside.get<LayoutRect>().size.x, padding + (step * 3.0F));
  EXPECT_EQ(inside.get<MenuBarState>().shown, 2);
  // Beside the titles something of the program's, which keeps its room.
  const flecs::entity extra = spawn(inside, LayoutItem{.width = SizeRule::fixed(step), .height = SizeRule::fixed(4), .pushToEnd = true});
  frame();
  EXPECT_EQ(inside.get<MenuBarState>().shown, 1);
  EXPECT_LE(extra.get<Transform2D>().position.x + step, inside.get<LayoutRect>().size.x);
  // One that wraps has room below.
  inside.ensure<LayoutContainer>().wrap = true;
  frame();
  frame();
  EXPECT_EQ(inside.get<MenuBarState>().shown, 4);
}

TEST_F(NarrowMenuBarTest, TheKeyboardGoesThereToo) {
  const flecs::entity before = field("text");
  makeRoomFor(1);
  press(Key::F10);
  frame();
  press(Key::Left);  // wraps to the last title
  frame();
  EXPECT_TRUE(state().more.has<Focused>());
  press(Key::Right);
  frame();
  EXPECT_TRUE(title(0).has<Focused>());
  press(Key::End);
  frame();
  press(Key::Enter);
  frame();
  ASSERT_TRUE(state().more.get<ContextMenuState>().open);
  press(Key::Left);  // the menu before it
  frame();
  EXPECT_EQ(open(), std::vector{0});
  press(Key::Left);
  frame();
  press(Key::End);  // View, past the disabled one
  press(Key::Right);
  press(Key::Enter);
  EXPECT_EQ(chosen, std::vector<std::string>{"grid"});
  EXPECT_EQ(path, (std::vector{3, 0}));
  frame();
  EXPECT_TRUE(before.has<Focused>());
}

TEST_F(NarrowMenuBarTest, HoveringMovesToItAndBackAlsoInATurnedBar) {
  bar.set<Transform2D>({.position = {400, 300}, .rotation = 2.0F, .scale = {1.5F, 1.5F}});
  makeRoomFor(1);
  click(center(title(0)));
  frame();
  ASSERT_EQ(open(), std::vector{0});
  frame({.position = center(state().more)});
  frame({.position = center(state().more)});
  EXPECT_TRUE(open().empty());
  EXPECT_TRUE(state().more.get<ContextMenuState>().open);
  frame({.position = center(title(0))});
  frame({.position = center(title(0))});
  EXPECT_EQ(open(), std::vector{0});
  EXPECT_FALSE(state().more.get<ContextMenuState>().open);
}

TEST_F(NarrowMenuBarTest, ResizingClosesAMenuThatMovesAndKeepsTheKeyboard) {
  const flecs::entity before = field("text");
  click(center(title(3)));
  frame();
  ASSERT_EQ(open(), std::vector{3});
  makeRoomFor(2);
  frame();
  EXPECT_TRUE(open().empty());
  EXPECT_EQ(popups(), 0U);
  EXPECT_TRUE(before.has<Focused>());
  // A focused title goes into the last one, and comes back out of the bar with it.
  press(Key::F10);
  frame();
  press(Key::Right);
  frame();
  ASSERT_TRUE(title(1).has<Focused>());
  makeRoomFor(1);
  frame();
  EXPECT_TRUE(state().more.has<Focused>());
  makeRoomFor(4);
  frame();
  EXPECT_TRUE(before.has<Focused>());
}

TEST_F(NarrowMenuBarTest, ItFollowsChangesOfTheMenus) {
  makeRoomFor(2);
  const flecs::entity more = state().more;
  bar.ensure<MenuBar>().menus[3].submenu[0].label = "Raster";
  bar.ensure<MenuBar>().menus[2].enabled = true;
  bar.modified<MenuBar>();
  frame();
  const std::vector<MenuItem>& items = more.get<ContextMenu>().items;
  ASSERT_EQ(items.size(), 2U);
  EXPECT_TRUE(items[0].enabled);
  EXPECT_EQ(items[1].submenu[0].label, "Raster");
  bar.ensure<MenuBar>().menus.push_back({.label = "Empty"});
  bar.modified<MenuBar>();
  frame();
  ASSERT_EQ(more.get<ContextMenu>().items.size(), 3U);
  EXPECT_FALSE(more.get<ContextMenu>().items[2].enabled) << "a menu without items is no command";
  EXPECT_EQ(more.get<MenuBarTitle>().index, 5);
  bar.ensure<MenuBar>().menus.resize(2);
  bar.modified<MenuBar>();
  frame();
  EXPECT_TRUE(more.has<Hidden>());
  bar.ensure<MenuBar>().menus.clear();
  bar.modified<MenuBar>();
  frame();
  frame();
  EXPECT_TRUE(state().titles.empty());
}

TEST_F(NarrowMenuBarTest, ACopyHasALastTitleOfItsOwn) {
  makeRoomFor(1);
  const flecs::entity copy = cloneSubtree(bar, root);
  frame();
  const MenuBarState& own = copy.get<MenuBarState>();
  EXPECT_EQ(own.shown, 1);
  EXPECT_NE(own.more, state().more);
  EXPECT_EQ(own.more.parent(), copy);
  int titles = 0;
  copy.children([&](flecs::entity child) { titles += child.has<MenuBarTitle>() ? 1 : 0; });
  EXPECT_EQ(titles, 5);
}

TEST_F(NarrowMenuBarTest, DeletingTheLastTitleOrItsLabelIsNoCrash) {
  makeRoomFor(2);
  state().more.destruct();
  frame();
  frame();
  ASSERT_TRUE(state().more.is_alive()) << "made again";
  EXPECT_EQ(state().shown, 2);
  state().more.children([](flecs::entity label) { label.destruct(); });
  title(0).children([](flecs::entity label) { label.destruct(); });
  frame();
  makeRoomFor(4);
  EXPECT_EQ(state().shown, 4);
}

TEST_F(NarrowMenuBarTest, ScreenReadersHearMoreAndNotWhatIsLeftOut) {
  makeRoomFor(1);
  std::vector<std::string> names;
  for (const AccessNode& node : buildAccessTree(root, 1.0F, {})) {
    if (node.role == AccessRole::MenuItem) {
      names.push_back(node.name);
    }
  }
  EXPECT_EQ(names, (std::vector<std::string>{"File", "More"}));
}

class MenuBarEditTest : public MenuBarTest {
 protected:
  MenuBarEditTest() : MenuBarTest(&clipboard) {}
  void choose(int item) {
    click(center(title(1)));
    frame();
    click(center(row(menu(1).popup, item)));
    frame();
  }
  testing_support::FakeClipboard clipboard;
};

TEST_F(MenuBarEditTest, EditCommandsAreTheKeysForWhatHasTheFocus) {
  const flecs::entity text = field("hello");
  choose(7);  // Select All
  choose(4);  // Copy
  EXPECT_EQ(clipboard.text, "hello");
  EXPECT_TRUE(text.has<Focused>());
  choose(3);  // Cut
  EXPECT_EQ(text.get<TextField>().text, "");
  choose(5);  // Paste
  EXPECT_EQ(text.get<TextField>().text, "hello");
  choose(5);
  EXPECT_EQ(text.get<TextField>().text, "hellohello");  // once each
  choose(0);  // Undo
  EXPECT_EQ(text.get<TextField>().text, "hello");
  choose(1);  // Redo
  EXPECT_EQ(text.get<TextField>().text, "hellohello");
  press(Key::V, kControl);
  EXPECT_EQ(text.get<TextField>().text, "hellohellohello");
  EXPECT_TRUE(chosen.empty());  // the field used them all
}

TEST_F(MenuBarEditTest, TheProgramGetsEditCommandsNothingUsed) {
  std::vector<Key> keys;
  root.observe<KeyInput>([&keys](KeyInput& input) { keys.push_back(input.event.key); });
  choose(4);
  ASSERT_EQ(chosen, std::vector<std::string>{"role " + std::to_string(static_cast<int>(MenuRole::Copy))});
  EXPECT_EQ(path, (std::vector{1, 4}));
  EXPECT_EQ(keys, std::vector{Key::C});
  press(Key::C, kControl);
  EXPECT_EQ(chosen.size(), 2U);
  EXPECT_EQ(keys.size(), 2U);
}

TEST_F(MenuBarTest, QuitClosesTheWindowUnlessTheProgramHandlesIt) {
  handles = true;
  uiFrame({KeyEvent{.key = Key::Q, .modifiers = kControl}});
  EXPECT_EQ(chosen, std::vector<std::string>{"quit"});
  EXPECT_FALSE(window.asked);
  handles = false;
  uiFrame({KeyEvent{.key = Key::Q, .modifiers = kControl}});
  EXPECT_TRUE(window.asked);
}

TEST_F(MenuBarTest, DisablingAnOpenMenuClosesIt) {
  const flecs::entity typing = field("abc");
  click(center(title(0)));
  frame();
  ASSERT_EQ(open(), std::vector<int>{0});
  bar.ensure<MenuBar>().menus[0].enabled = false;
  frame();
  frame();
  EXPECT_TRUE(open().empty());
  EXPECT_EQ(popups(), 0U);
  EXPECT_TRUE(typing.has<Focused>()) << "the keyboard goes back";
  click(center(title(0)));
  frame();
  EXPECT_TRUE(open().empty());
  bar.ensure<MenuBar>().menus[0].enabled = true;
  frame();
  click(center(title(0)));
  frame();
  EXPECT_EQ(open(), std::vector<int>{0});
}

TEST_F(MenuBarTest, MenusChangeWhileTheProgramRuns) {
  click(center(title(3)));
  frame();
  const flecs::entity popup = menu(3).popup;
  // A check mark changes in place.
  findMenuItem(bar.ensure<MenuBar>().menus, "grid")->checked = false;
  bar.modified<MenuBar>();
  frame();
  EXPECT_EQ(menu(3).popup, popup);
  EXPECT_FALSE(title(3).get<ContextMenu>().items[0].checked);
  // Another row: the popup is made again, open all the time.
  bar.ensure<MenuBar>().menus[3].submenu.push_back({.label = "Rulers", .id = "rulers"});
  bar.modified<MenuBar>();
  frame();
  frame();
  ASSERT_EQ(open(), std::vector{3});
  EXPECT_NE(menu(3).popup, popup);
  EXPECT_EQ(popups(), 1U);
  click(center(row(menu(3).popup, 1)));
  EXPECT_EQ(chosen, std::vector<std::string>{"rulers"});
  // Fewer and more menus.
  bar.ensure<MenuBar>().menus.resize(1);
  bar.modified<MenuBar>();
  frame();
  EXPECT_EQ(bar.get<MenuBarState>().titles.size(), 1U);
  bar.ensure<MenuBar>().menus.push_back({.label = "Help", .submenu = {{.label = "About"}}});
  bar.modified<MenuBar>();
  frame();
  EXPECT_EQ(bar.get<MenuBarState>().titles.size(), 2U);
  bar.destruct();
  frame();
  press(Key::N, kControl);
  EXPECT_EQ(chosen.size(), 1U);
}

TEST_F(MenuBarTest, ACopyHasTitlesOfItsOwn) {
  const flecs::entity copy = cloneSubtree(bar, root);
  frame();
  ASSERT_EQ(copy.get<MenuBarState>().titles.size(), 4U);
  EXPECT_NE(copy.get<MenuBarState>().titles[0], title(0));
  EXPECT_EQ(copy.get<MenuBarState>().titles[0].parent(), copy);
}

TEST_F(MenuBarTest, FieldsAreReachedByName) {
  registerReflection(world);
  EXPECT_TRUE(readField<MenuBar>(bar, "menus")->contains(R"("shortcut":{"key":"F5", "primary":false, "shift":false, "alt":false})"));
  const auto menus = bar.get<MenuBar>().menus;
  EXPECT_TRUE(writeField<MenuBar>(bar, "menus", *readField<MenuBar>(bar, "menus")));
  EXPECT_EQ(bar.get<MenuBar>().menus, menus);
  EXPECT_TRUE(writeField<MenuBar>(bar, "menus", R"([{"label":"Go", "submenu":[{"label":"On", "shortcut":{"key":"G"}, "id":"on", "role":"Copy"}]}])"));
  EXPECT_EQ(bar.get<MenuBar>().menus,
            (std::vector<MenuItem>{{.label = "Go", .submenu = {{.label = "On", .shortcut = {.key = Key::G}, .id = "on", .role = MenuRole::Copy}}}}));
  EXPECT_TRUE(writeField<MenuBar>(bar, "inWindow", "true"));
  EXPECT_TRUE(bar.get<MenuBar>().inWindow);
}

// --- The system's menu bar ---

class SystemMenuTest : public MenuBarTest {
 protected:
  void SetUp() override {
    MenuBarTest::SetUp();
    setShortcutStyle(world, ShortcutStyle::Mac);
    ui.setSystemMenu(&system);
    uiFrame();
  }
  testing_support::FakeSystemMenu system;
};

TEST_F(SystemMenuTest, ShowsTheMenusInsteadOfTheWindow) {
  EXPECT_TRUE(bar.has<Hidden>());
  EXPECT_EQ(system.menus, bar.get<MenuBar>().menus);
  const int before = system.sent;
  uiFrame();
  EXPECT_EQ(system.sent, before);  // only changes
  findMenuItem(bar.ensure<MenuBar>().menus, "grid")->checked = false;
  uiFrame();
  EXPECT_EQ(system.sent, before + 1);
  EXPECT_FALSE(system.menus[3].submenu[0].checked);

  bar.ensure<MenuBar>().inWindow = true;
  uiFrame();
  EXPECT_FALSE(bar.has<Hidden>());
  EXPECT_TRUE(system.menus.empty());
  bar.ensure<MenuBar>().inWindow = false;
  uiFrame();
  EXPECT_TRUE(bar.has<Hidden>());
  EXPECT_FALSE(system.menus.empty());
  bar.destruct();
  uiFrame();
  EXPECT_TRUE(system.menus.empty());
}

TEST_F(SystemMenuTest, ChoicesReachTheSameHandler) {
  system.choices = {{0, 0}, {0, 2, 1}};
  uiFrame();
  EXPECT_EQ(chosen, (std::vector<std::string>{"new", "b"}));
  EXPECT_EQ(path, (std::vector{0, 2, 1}));
  EXPECT_FALSE(window.asked);
  system.choices = {{0, 4}};
  uiFrame();
  EXPECT_TRUE(window.asked);
  // Not something else than what was seen, nor what is no longer there or disabled.
  chosen.clear();
  bar.ensure<MenuBar>().menus[0].submenu[0] = {.label = "Delete all", .id = "delete"};
  system.choices = {{0, 0}, {0, 1}, {7, 7}, {}};
  uiFrame();
  EXPECT_TRUE(chosen.empty());
}

TEST_F(SystemMenuTest, OneKeyPressDoesOneThing) {
  // With Cmd the system chooses. Such a key that still comes is no shortcut, or a disabled one.
  uiFrame({KeyEvent{.key = Key::N, .modifiers = kCommand}});
  EXPECT_TRUE(chosen.empty());
  // Keys the system's bar does not take come here only.
  uiFrame({KeyEvent{.key = Key::F5}});
  EXPECT_EQ(chosen, std::vector<std::string>{"grid"});
  // Edit commands come as keys: to the field, else to the program.
  uiFrame({KeyEvent{.key = Key::C, .modifiers = kCommand}});
  EXPECT_EQ(chosen.size(), 2U);
  field("text");
  uiFrame({KeyEvent{.key = Key::C, .modifiers = kCommand}});
  EXPECT_EQ(chosen.size(), 2U);
}

TEST_F(SystemMenuTest, BehindAModalOnlyEditingAndQuitWork) {
  const flecs::entity dialog = makeWindow(root, {.position = {200, 200}});
  dialog.set<Modal>({});
  uiFrame();
  EXPECT_FALSE(system.menus[0].submenu[0].enabled);
  EXPECT_FALSE(system.menus[0].submenu[2].submenu[0].enabled);
  EXPECT_TRUE(system.menus[0].submenu[4].enabled);
  EXPECT_TRUE(system.menus[1].submenu[4].enabled);
  system.choices = {{0, 0}};
  uiFrame();
  EXPECT_TRUE(chosen.empty());
  dialog.destruct();
  uiFrame();
  EXPECT_TRUE(system.menus[0].submenu[0].enabled);
}

TEST_F(SystemMenuTest, FollowsTheWindowWithTheKeyboard) {
  testing_support::FakeWindowSystem windows{1.0F};
  ui.setWindowSystem(&windows, &window);
  const flecs::entity document = spawn(world.entity(), NativeWindow{.title = "Document"}, LayoutContainer{});
  const flecs::entity other = spawn(document, MenuBar{.menus = {{.label = "Other", .submenu = {{.label = "x"}}}}});
  const flecs::entity tool = spawn(world.entity(), NativeWindow{.title = "Tool"}, LayoutContainer{});
  uiFrame();
  ASSERT_EQ(windows.made.size(), 2U);
  auto* documentWindow = static_cast<testing_support::FakeWindow*>(ui.nativeWindow(document));
  auto* toolWindow = static_cast<testing_support::FakeWindow*>(ui.nativeWindow(tool));
  const auto focus = [&](int which) {
    window.focused = which == 0;
    documentWindow->hasFocus = which == 1;
    toolWindow->hasFocus = which == 2;
    uiFrame();
    return system.menus.front().label;
  };
  EXPECT_EQ(focus(0), "File");
  EXPECT_EQ(focus(1), "Other");
  EXPECT_EQ(focus(2), "Other");  // a tool window has none: as it was
  EXPECT_EQ(focus(0), "File");
  EXPECT_EQ(focus(3), "File");  // another program is in front
  EXPECT_TRUE(other.has<Hidden>());
  EXPECT_TRUE(bar.has<Hidden>());
  ui.setWindowSystem(nullptr, nullptr);
}

TEST_F(SystemMenuTest, TheFirstBarOfAWindowGoesThereOthersStay) {
  const flecs::entity second = spawn(root, MenuBar{.menus = {{.label = "Second", .submenu = {{.label = "x"}}}}});
  uiFrame();
  EXPECT_FALSE(second.has<Hidden>());
  EXPECT_EQ(system.menus.front().label, "File");
  // A bar the program hides is nowhere.
  second.add<Hidden>();
  bar.destruct();
  uiFrame();
  EXPECT_TRUE(system.menus.empty());
  EXPECT_TRUE(second.has<Hidden>());
}

TEST_F(SystemMenuTest, ABarInATextureStaysThere) {
  ON_CALL(renderer, addTextureSurface(::testing::_)).WillByDefault(::testing::Return(TextureSurface{.surface = SurfaceId{1}, .image = ImageId{101}}));
  bar.destruct();
  const flecs::entity screen = compose(world.entity(), UiTexture{.size = {200, 100}}, LayoutContainer{});
  const flecs::entity inside = spawn(screen, MenuBar{.menus = {{.label = "Screen", .submenu = {{.label = "x"}}}}});
  uiFrame();
  uiFrame();
  ASSERT_TRUE(ui.textureSurface(screen).has_value());
  EXPECT_FALSE(inside.has<Hidden>());
  EXPECT_TRUE(system.menus.empty());
}

TEST_F(SystemMenuTest, ACopyOfABarInTheSystemsMenuIsNotHidden) {
  const flecs::entity copy = cloneSubtree(bar, root);
  uiFrame();
  uiFrame();
  EXPECT_FALSE(copy.has<Hidden>());
  EXPECT_TRUE(bar.has<Hidden>());
}

TEST_F(SystemMenuTest, WithoutASystemMenuTheWindowsShortcutsAreTold) {
  system.isAvailable = false;
  uiFrame();
  EXPECT_FALSE(bar.has<Hidden>());
  // Not those of edit commands, which a browser has to see, nor of what is disabled.
  EXPECT_EQ(system.windowShortcuts, (std::vector<Shortcut>{{.key = Key::N}, {.key = Key::Q}, {.key = Key::F5, .primary = false}}));
}

TEST_F(MenuBarTest, ContextMenusHaveEditCommandsToo) {
  const flecs::entity text = field("some words");
  text.set<ContextMenu>({.items = {{.label = "Select All", .role = MenuRole::SelectAll}, {.label = "Own", .id = "own"}}});
  std::string own;
  text.observe<MenuChosen>([&own](MenuChosen& choice) { own = choice.id; });
  frame();
  openContextMenu(text, {10, 100});
  frame();
  frame();
  press(Key::Down);
  press(Key::Enter);
  EXPECT_TRUE(text.get<TextFieldState>().editor.hasSelection());
  EXPECT_EQ(own, "");
  frame();
  openContextMenu(text, {10, 100});
  frame();
  frame();
  press(Key::End);
  press(Key::Enter);
  EXPECT_EQ(own, "own");
}

}  // namespace
