// SPDX-License-Identifier: MPL-2.0
// NativeWindow entities through UiSystem: each gets an OS window (a fake here) and a render
// surface, is laid out at its window's size, takes its own window's pointer and keys, is
// drawn into its own surface, and reports its close button.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <glm/gtc/constants.hpp>

#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/render/affine2d.hpp"
#include "ids.hpp"
#include "fake_windows.hpp"
#include "mocks.hpp"

namespace {

using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;

using plum::testing_support::FakeAccess;
using plum::testing_support::FakeWindow;
using plum::testing_support::FakeWindowSystem;

class NativeWindowTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
    ON_CALL(renderer, contentScale()).WillByDefault(Return(1.0F));
    ON_CALL(renderer, addSurface(_)).WillByDefault([this](plum::IWindow&) { return plum::testing_support::next(lastSurface); });
    ON_CALL(renderer, currentSurface()).WillByDefault([this] { return current; });
    ON_CALL(renderer, beginSurface(_, _, _)).WillByDefault([this](plum::SurfaceId id, plum::FramebufferSize, float) {
      current = id;
    });
    ON_CALL(renderer, drawBox(_)).WillByDefault([this](const plum::Box&) { ++boxes[current]; });
    ui.setWindowSystem(&system, &mainWindow);
  }

  void frame(std::vector<plum::InputEvent> events = {}, plum::PointerState pointer = {}) {
    ui.update(root, {.pointer = std::move(pointer), .events = events}, renderer);
  }
  static plum::InputEvent press(plum::Key key) {
    return plum::KeyEvent{.key = key, .action = plum::KeyAction::Press};
  }

  flecs::world world;
  plum::UiSystem ui{world};
  NiceMock<plum::testing_support::MockRenderer> renderer;
  NiceMock<plum::testing_support::MockWindow> mainWindow;
  FakeWindowSystem system;
  plum::SurfaceId lastSurface{0};
  plum::SurfaceId current{plum::kMainSurface};
  std::map<plum::SurfaceId, int> boxes;
  flecs::entity root = world.entity().set<plum::Transform2D>({});
};

TEST_F(NativeWindowTest, AnEntityGetsAWindowLaidOutAtItsSizeAndDrawnIntoItsOwnSurface) {
  const flecs::entity tool = plum::makeNativeWindow(world, {.title = "Tool", .size = {300, 200}});
  const flecs::entity button = plum::makeButton(tool, "Apply");
  EXPECT_CALL(renderer, addSurface(_)).Times(1);
  frame();
  ASSERT_EQ(system.made.size(), 1U);
  const plum::WindowConfig& config = system.made[0]->config;
  EXPECT_EQ(config.title, "Tool");
  EXPECT_EQ(config.width, 300);
  EXPECT_EQ(config.owner, &mainWindow);  // belongs to the main window
  EXPECT_EQ(ui.nativeWindow(tool), system.made[0]);
  // Its scene fills its window (logical size = framebuffer / scale), not the main window.
  EXPECT_EQ(tool.get<plum::WindowViewport>().size, glm::vec2(300, 200));
  EXPECT_EQ(tool.get<plum::LayoutRect>().size, glm::vec2(300, 200));
  EXPECT_EQ(root.get<plum::WindowViewport>().size, glm::vec2(800, 600));
  EXPECT_TRUE(button.has<plum::LayoutRect>());

  // Drawn into its own surface; the main window's draws stay in the main surface.
  plum::makeButton(plum::makeWindow(root), "Main");
  frame();
  boxes.clear();
  ui.draw(root, renderer);
  EXPECT_EQ(current, plum::kMainSurface);  // back to the main window afterwards
  EXPECT_GE(boxes[plum::SurfaceId{1}], 2);                     // the tool window's background and button
  EXPECT_GE(boxes[plum::kMainSurface], 2);  // the main window and its button
}

TEST_F(NativeWindowTest, EachWindowTakesItsOwnPointerAndKeys) {
  const flecs::entity mainButton = plum::makeButton(plum::makeWindow(root), "Main");
  mainButton.add<plum::Focusable>();
  const flecs::entity tool = plum::makeNativeWindow(world, {.title = "Tool", .size = {300, 200}});
  const flecs::entity first = plum::makeButton(tool, "First").add<plum::Focusable>();
  const flecs::entity second = plum::makeButton(tool, "Second").add<plum::Focusable>();
  int mainClicks = 0;
  int toolClicks = 0;
  mainButton.observe<plum::Click>([&](plum::Click&) { ++mainClicks; });
  first.observe<plum::Click>([&](plum::Click&) { ++toolClicks; });
  frame();
  frame();
  FakeWindow& window = *system.made.at(0);

  // A click in the tool window at its first button (in the tool window's coordinates).
  const plum::LayoutRect& rect = first.get<plum::LayoutRect>();
  const glm::vec2 at = glm::vec2{first.get<plum::WorldTransform2D>().matrix * glm::vec3{rect.size * 0.5F, 1.0F}};
  window.pointerState = {.position = at, .primaryDown = true, .inside = true};
  frame();
  window.pointerState = {.position = at, .inside = true};
  frame();
  EXPECT_EQ(toolClicks, 1);
  EXPECT_EQ(mainClicks, 0);  // the same point in the main window was not clicked
  EXPECT_TRUE(first.has<plum::Focused>());

  // Tab in the tool window moves its focus; the main window's focus is its own.
  window.pointerState = {.position = at, .inside = true};
  window.events = {press(plum::Key::Tab)};
  frame();
  window.events.clear();
  EXPECT_TRUE(second.has<plum::Focused>());
  EXPECT_EQ(ui.focus(tool)->focused(), second);
  EXPECT_FALSE(ui.focus().focused().is_valid());
  frame({press(plum::Key::Tab)});  // Tab in the main window
  EXPECT_EQ(ui.focus().focused(), mainButton);
  EXPECT_TRUE(second.has<plum::Focused>());  // each window remembers its focus
}

TEST_F(NativeWindowTest, InputMethodsAreOnInTheWindowWhoseTextFieldHasFocus) {
  const flecs::entity tool = plum::makeNativeWindow(world, {.title = "Tool", .size = {300, 200}});
  const flecs::entity field = plum::spawn(tool, plum::TextField{});
  const flecs::entity button = plum::makeButton(tool, "Apply").add<plum::Focusable>();
  frame();
  frame();
  FakeWindow& window = *system.made.at(0);
  EXPECT_FALSE(window.textInput.has_value());
  EXPECT_CALL(mainWindow, setTextInput(_)).Times(0);  // told once that it is off, then left alone
  ui.focus(tool)->focus(field);
  frame();
  ASSERT_TRUE(window.textInput.has_value());
  window.events = {plum::CompositionEvent{"ni", 2}};
  frame();
  EXPECT_EQ(field.get<plum::TextFieldState>().composition, "ni");
  window.events.clear();
  ui.focus(tool)->focus(button);
  frame();
  EXPECT_FALSE(window.textInput.has_value());
  EXPECT_EQ(window.cancelled, 1);  // the field kept "ni"; the input method starts anew
  EXPECT_EQ(field.get<plum::TextField>().text, "ni");
}

TEST_F(NativeWindowTest, TheCloseButtonAsksAndDeletingTheEntityClosesTheWindow) {
  const flecs::entity tool = plum::makeNativeWindow(world, {.title = "Tool"});
  int asked = 0;
  tool.observe<plum::CloseRequested>([&](plum::CloseRequested& request) {
    EXPECT_EQ(request.reason, plum::CloseReason::WindowButton);
    ++asked;
  });
  frame();
  system.made.at(0)->closeRequested = true;
  frame();
  EXPECT_EQ(asked, 1);
  EXPECT_TRUE(tool.is_alive());  // nothing closes by itself
  EXPECT_FALSE(system.destroyed());

  EXPECT_CALL(renderer, removeSurface(plum::SurfaceId{1})).Times(1);
  tool.destruct();
  frame();
  EXPECT_TRUE(system.destroyed());
  EXPECT_EQ(ui.nativeWindow(tool), nullptr);
}

TEST_F(NativeWindowTest, TitleAndSizeFollowTheComponentAndAUserResizeReachesIt) {
  const flecs::entity tool = plum::makeNativeWindow(world, {.title = "Tool", .size = {300, 200}});
  frame();
  FakeWindow& window = *system.made.at(0);
  tool.ensure<plum::NativeWindow>().title = "Renamed";
  tool.ensure<plum::NativeWindow>().size = {320, 240};
  frame();
  EXPECT_EQ(window.config.title, "Renamed");
  EXPECT_EQ(window.size.width, 640);
  EXPECT_EQ(tool.get<plum::LayoutRect>().size, glm::vec2(320, 240));
  window.size = {800, 500};  // the user drags the window's edge
  frame();
  EXPECT_EQ(tool.get<plum::NativeWindow>().size, glm::vec2(400, 250));
  EXPECT_EQ(tool.get<plum::LayoutRect>().size, glm::vec2(400, 250));
}

TEST_F(NativeWindowTest, PositionFollowsTheComponentAndAUserMoveReachesIt) {
  system.opensAt = glm::vec2{100, 100};
  const flecs::entity tool = plum::makeNativeWindow(world, {.title = "Tool"});
  frame();
  frame();
  FakeWindow& window = *system.made.at(0);
  EXPECT_EQ(tool.get<plum::NativeWindow>().position, glm::vec2(100, 100));  // where it opened
  tool.ensure<plum::NativeWindow>().position = glm::vec2{40, 60};
  frame();
  EXPECT_EQ(window.place, glm::vec2(40, 60));
  window.place = {300, 220};  // the user drags its title bar
  frame();
  EXPECT_EQ(tool.get<plum::NativeWindow>().position, glm::vec2(300, 220));
  frame();
  EXPECT_EQ(window.place, glm::vec2(300, 220));  // and it is not moved back
}

// Two monitors side by side: a 2x one with a menu bar, a 1x one to its right.
std::vector<plum::Monitor> twoDisplays() {
  return {{.name = "Built-in", .position = {0, 0}, .size = {1500, 1000}, .workPosition = {0, 25}, .workSize = {1500, 975}, .contentScale = 2.0F, .primary = true},
          {.name = "External", .position = {1500, 0}, .size = {2000, 1200}, .workPosition = {1500, 0}, .workSize = {2000, 1200}, .contentScale = 1.0F, .primary = false}};
}

TEST_F(NativeWindowTest, AMonitorWithAnotherScaleKeepsTheLogicalSize) {
  const flecs::entity tool = plum::makeNativeWindow(world, {.title = "Tool", .size = {301, 201}});
  frame();
  FakeWindow& window = *system.made.at(0);
  for (const float scale : {1.0F, 1.25F, 1.5F, 2.0F}) {
    window.moveToScale(scale);
    frame();
    frame();
    EXPECT_EQ(window.contentScale(), scale);
    EXPECT_EQ(tool.get<plum::NativeWindow>().size, glm::vec2(301, 201)) << scale;
    // Laid out for the pixels the window has there.
    EXPECT_EQ(tool.get<plum::WindowViewport>().size, window.logicalSize()) << scale;
  }
}

TEST_F(NativeWindowTest, SizeAndScaleThatDisagreeForAFrameAreNoResize) {
  const flecs::entity tool = plum::makeNativeWindow(world, {.title = "Tool", .size = {300, 200}});
  frame();
  (void)ui.nextFrameIn(world);
  FakeWindow& window = *system.made.at(0);
  window.scale = 1.0F;  // 600 x 400 pixels still: twice as large for a moment
  frame();
  EXPECT_EQ(tool.get<plum::NativeWindow>().size, glm::vec2(300, 200));
  EXPECT_EQ(ui.nextFrameIn(world), 0.0F);  // looks again without input
  window.setSize({300, 200});
  frame();
  EXPECT_EQ(tool.get<plum::NativeWindow>().size, glm::vec2(300, 200));
  EXPECT_EQ(window.size, (plum::FramebufferSize{300, 200}));
  // The system gave it another size there: that is its size now.
  window.scale = 2.0F;
  frame();
  frame();
  EXPECT_EQ(tool.get<plum::NativeWindow>().size, glm::vec2(150, 100));
  // A size set by code goes to the window at the new scale at once.
  window.scale = 1.0F;
  tool.ensure<plum::NativeWindow>().size = {320, 240};
  frame();
  EXPECT_EQ(window.size, (plum::FramebufferSize{320, 240}));
}

TEST_F(NativeWindowTest, WindowsOnAnUnpluggedMonitorComeBackOnceTheyAreLetGo) {
  FakeWindow main{{.width = 800, .height = 600, .position = glm::vec2{2000, 100}}, 1.0F};
  ui.setWindowSystem(&system, &main);
  system.setDisplays(twoDisplays());
  const flecs::entity tool = plum::makeNativeWindow(
      world, {.title = "Tool", .size = {300, 200}, .position = glm::vec2{2500, 300}});
  frame();
  FakeWindow& window = *system.made.at(0);
  frame();
  EXPECT_EQ(window.movedOntoScreen + main.movedOntoScreen, 0);

  window.held = true;
  (void)ui.nextFrameIn(world);
  system.setDisplays({twoDisplays().front()});
  frame();
  EXPECT_EQ(main.place, glm::vec2(1500 - 800, 100));
  EXPECT_EQ(window.place, glm::vec2(2500, 300));  // not out of the user's hand
  EXPECT_LE(ui.nextFrameIn(world), 0.25F);         // asks again: letting go may be no event
  window.held = false;
  frame();
  EXPECT_EQ(window.place, glm::vec2(1500 - 300, 300));
  EXPECT_EQ(tool.get<plum::NativeWindow>().position, glm::vec2(1500 - 300, 300));  // the component follows
  EXPECT_EQ(tool.get<plum::NativeWindow>().size, glm::vec2(300, 200));
  frame();
  EXPECT_EQ(window.movedOntoScreen, 1);  // once per change
  EXPECT_EQ(main.movedOntoScreen, 1);
}

TEST_F(NativeWindowTest, DisplaysThatOnlySleptMoveNoWindow) {
  system.setDisplays(twoDisplays());
  plum::makeNativeWindow(world, {.title = "Tool", .size = {300, 200}, .position = glm::vec2{400, 300}});
  frame();
  FakeWindow& window = *system.made.at(0);
  window.place = {-200, 900};  // partly off screen on purpose
  frame();
  system.setDisplays({});  // asleep
  frame();
  system.setDisplays(twoDisplays());
  frame();
  frame();
  EXPECT_EQ(window.place, glm::vec2(-200, 900));
  EXPECT_EQ(window.movedOntoScreen, 0);
  system.setDisplays({});
  frame();
  system.setDisplays({twoDisplays().back()});  // woke up without the one it was on
  frame();
  EXPECT_EQ(window.place, glm::vec2(1500, 900));
}

TEST_F(NativeWindowTest, AWindowPushedPartlyOffScreenStaysUnlessItsTitleBarIsGone) {
  system.setDisplays(twoDisplays());
  plum::makeNativeWindow(world, {.title = "Tool", .size = {300, 200}, .position = glm::vec2{400, 300}});
  frame();
  FakeWindow& window = *system.made.at(0);
  window.place = {-200, 900};  // on purpose: most of it hidden, its title bar in reach
  frame();
  EXPECT_EQ(window.place, glm::vec2(-200, 900));
  window.held = true;
  window.place = {400, 20};  // the title bar under the menu bar, still held
  frame();
  EXPECT_EQ(window.place, glm::vec2(400, 20));
  window.held = false;
  frame();
  EXPECT_EQ(window.place, glm::vec2(400, 25 + FakeWindow::kTitleBar));
  // Maximized, full screen or minimized the system has it; back from there it is looked at.
  window.maximized = true;
  window.place = {400, 0};
  frame();
  EXPECT_EQ(window.place, glm::vec2(400, 0));
  window.maximized = false;
  frame();
  EXPECT_EQ(window.place, glm::vec2(400, 25 + FakeWindow::kTitleBar));
}

TEST_F(NativeWindowTest, MaximizedAndFullscreenFollowBothWays) {
  const flecs::entity tool = plum::makeNativeWindow(world, {.title = "Tool"});
  frame();
  FakeWindow& window = *system.made.at(0);
  tool.ensure<plum::NativeWindow>().maximized = true;
  frame();
  EXPECT_TRUE(window.maximized);
  window.maximized = false;  // the user restores it
  window.fullscreen = true;  // ... and makes it full screen
  frame();
  EXPECT_FALSE(tool.get<plum::NativeWindow>().maximized);
  EXPECT_TRUE(tool.get<plum::NativeWindow>().fullscreen);
  frame();
  EXPECT_FALSE(window.maximized);
  EXPECT_TRUE(window.fullscreen);
  tool.ensure<plum::NativeWindow>().fullscreen = false;
  frame();
  EXPECT_FALSE(window.fullscreen);
}

// A document window takes its tool windows with it: deleting other windows directly in a
// close handler is allowed (only the emitting entity itself needs afterEvents).
TEST_F(NativeWindowTest, ACloseHandlerMayDeleteOtherWindows) {
  const flecs::entity before = plum::makeNativeWindow(world, {.title = "Before"});
  const flecs::entity document = plum::makeNativeWindow(world, {.title = "Document"});
  const flecs::entity after = plum::makeNativeWindow(world, {.title = "After"});
  document.observe<plum::CloseRequested>([before, after](plum::CloseRequested&) {
    before.destruct();
    after.destruct();
  });
  frame();
  ASSERT_EQ(system.made.size(), 3U);
  system.made.at(1)->closeRequested = true;
  EXPECT_CALL(renderer, removeSurface(_)).Times(2);
  frame();
  ui.draw(root, renderer);
  frame();
  EXPECT_FALSE(before.is_alive());
  EXPECT_FALSE(after.is_alive());
  EXPECT_NE(ui.nativeWindow(document), nullptr);
  EXPECT_EQ(world.count<plum::WindowViewport>(), 2);  // the main window's and the document's
}

TEST_F(NativeWindowTest, AClickInOneWindowMayDeleteAnother) {
  const flecs::entity tool = plum::makeNativeWindow(world, {.title = "Tool"});
  plum::makeButton(tool, "Apply");
  const flecs::entity window = plum::makeWindow(root, {});
  const flecs::entity button = plum::makeButton(window, "Close the tool");
  button.observe<plum::Click>([tool](plum::Click&) { tool.destruct(); });
  frame();
  frame();
  const glm::vec2 at = plum::transformPoint(button.get<plum::WorldTransform2D>().matrix, {4, 4});
  // The tool has input of its own in the same frame.
  system.made.at(0)->pointerState = {.position = {20, 20}, .primaryDown = true, .inside = true};
  system.made.at(0)->events = {press(plum::Key::Tab)};
  frame({}, {.position = at, .primaryDown = true, .inside = true});
  EXPECT_CALL(renderer, removeSurface(plum::SurfaceId{1})).Times(1);
  frame({}, {.position = at, .inside = true});
  EXPECT_FALSE(tool.is_alive());
  ui.draw(root, renderer);
  frame();
  EXPECT_TRUE(system.destroyed());
  EXPECT_EQ(world.count<plum::WindowViewport>(), 1);
}

TEST_F(NativeWindowTest, PopupsAreKeptInsideTheirOwnWindow) {
  // A dropdown near the bottom of a small tool window opens upward, although the main
  // window would have room below it.
  const flecs::entity tool = plum::makeNativeWindow(world, {.title = "Tool", .size = {300, 120}});
  world.entity().child_of(tool).set<plum::LayoutItem>({plum::SizeRule::grow(), plum::SizeRule::grow()});
  const flecs::entity dropdown =
      world.entity().child_of(tool).set<plum::Dropdown>({.options = {"One", "Two", "Three", "Four"}});
  frame();
  frame();
  dropdown.ensure<plum::DropdownState>().open = true;
  dropdown.modified<plum::DropdownState>();
  frame();
  frame();
  const flecs::entity popup = dropdown.get<plum::DropdownState>().popup;
  ASSERT_TRUE(popup.is_alive());
  EXPECT_EQ(popup.parent(), tool);  // in the tool window's scene
  const float top = popup.get<plum::Transform2D>().position.y;
  const float control = dropdown.get<plum::WorldTransform2D>().matrix[2].y;
  // Flipped: entirely above the control (not just pushed back into the window).
  EXPECT_LE(top + popup.get<plum::LayoutRect>().size.y, control + 0.5F);
  EXPECT_GE(top, 0.0F);
}

TEST_F(NativeWindowTest, AModalWindowBlocksTheOtherWindowsUntilItCloses) {
  const flecs::entity mainButton = plum::makeButton(plum::makeWindow(root), "Main").add<plum::Focusable>();
  int mainClicks = 0;
  mainButton.observe<plum::Click>([&](plum::Click&) { ++mainClicks; });
  frame();
  frame();
  const plum::LayoutRect& rect = mainButton.get<plum::LayoutRect>();
  const glm::vec2 at =
      glm::vec2{mainButton.get<plum::WorldTransform2D>().matrix * glm::vec3{rect.size * 0.5F, 1.0F}};
  const auto click = [&] {
    frame({}, {.position = at, .primaryDown = true, .inside = true});
    frame({}, {.position = at, .inside = true});
  };
  click();
  EXPECT_EQ(mainClicks, 1);

  const flecs::entity dialog = plum::makeNativeWindow(world, {.title = "Confirm", .size = {240, 120}});
  dialog.add<plum::Modal>();
  plum::makeButton(dialog, "OK").add<plum::Focusable>();
  frame();
  FakeWindow& window = *system.made.at(0);
  frame({}, {.position = at, .primaryDown = true, .inside = true});
  frame({}, {.position = at, .primaryDown = true, .inside = true});  // held: one press only
  frame({}, {.position = at, .inside = true});
  // The main window takes no clicks; the press brought the dialog forward (once).
  EXPECT_EQ(mainClicks, 1);
  EXPECT_FALSE(mainButton.has<plum::Hovered>());
  EXPECT_EQ(window.focused, 1);
  int keys = 0;
  mainButton.observe<plum::KeyInput>([&](plum::KeyInput&) { ++keys; });
  frame({press(plum::Key::Escape)});  // nor keys (the button has the main window's focus)
  EXPECT_EQ(keys, 0);
  EXPECT_EQ(ui.focus().focused(), mainButton);

  EXPECT_CALL(mainWindow, focus()).Times(1);  // closing gives the focus back
  dialog.destruct();
  frame();
  click();
  EXPECT_EQ(mainClicks, 2);
}

TEST_F(NativeWindowTest, EachWindowHasItsOwnScreenReaderTree) {
  FakeAccess access;
  ui.setAccessibility(&access);
  plum::makeButton(plum::makeWindow(root), "Main");
  const flecs::entity tool = plum::makeNativeWindow(world, {.title = "Tool"});
  const flecs::entity apply = plum::makeButton(tool, "Apply").add<plum::Focusable>();
  int clicks = 0;
  apply.observe<plum::Click>([&](plum::Click&) { ++clicks; });
  frame();
  frame();
  ASSERT_EQ(access.others.size(), 1U);
  FakeAccess& toolAccess = *access.others[0];
  EXPECT_EQ(toolAccess.title, "Tool");
  const auto has = [](const std::vector<std::string>& names, const char* name) {
    return std::ranges::find(names, name) != names.end();
  };
  EXPECT_TRUE(has(access.names, "Main"));
  EXPECT_FALSE(has(access.names, "Apply"));
  EXPECT_TRUE(has(toolAccess.names, "Apply"));
  EXPECT_FALSE(has(toolAccess.names, "Main"));
  // A screen reader presses the button in the tool window.
  toolAccess.actions.push_back({.action = plum::AccessAction::Click, .target = apply.id()});
  frame();
  EXPECT_EQ(clicks, 1);
}

TEST_F(NativeWindowTest, ATabTornOffItsBarGetsAWindowAndCanBeDraggedBack) {
  const flecs::entity mainWindowEntity = plum::makeWindow(root, {.width = plum::SizeRule::fixed(400)});
  const flecs::entity tabs = world.entity().child_of(mainWindowEntity).set<plum::Tabs>(
      {.labels = {"One", "Two", "Three"}, .detachable = true, .group = "docs"});
  for (const char* name : {"page one", "page two", "page three"}) {
    plum::makeLabel(tabs, name);
  }
  std::vector<plum::TabDetachRequested> detaches;
  std::vector<plum::TabMoveRequested> moves;
  flecs::entity detached;
  // One set of handlers on the original Tabs: requests of torn-off tabs come here too.
  tabs.observe<plum::TabDetachRequested>([&](plum::TabDetachRequested& r) {
    detaches.push_back(r);
    detached = plum::detachTab(r.tabs, r.index, r.screenPosition);
  });
  tabs.observe<plum::TabMoveRequested>([&](plum::TabMoveRequested& r) {
    moves.push_back(r);
    plum::moveTab(r.tabs, r.index, r.to, r.at);
  });
  frame();
  frame();
  const auto tabEntities = [&](flecs::entity owner) {
    std::vector<flecs::entity> found;
    owner.children([&](flecs::entity bar) {
      if (bar.has<plum::TabBar>()) {
        bar.children([&](flecs::entity tab) {
          if (tab.has<plum::Tab>()) {
            found.push_back(tab);
          }
        });
      }
    });
    return found;
  };
  const auto center = [](flecs::entity e) {
    return glm::vec2{e.get<plum::WorldTransform2D>().matrix * glm::vec3{e.get<plum::LayoutRect>().size * 0.5F, 1.0F}};
  };
  // Drag "Two" 150 px down, out of the bar (the tab itself stays on the bar's axis).
  const flecs::entity two = tabEntities(tabs).at(1);
  const glm::vec2 from = center(two);
  const glm::vec2 out = from + glm::vec2{0, 150};
  frame({}, {.position = from, .primaryDown = true, .inside = true});
  frame({}, {.position = from + glm::vec2{0, 20}, .primaryDown = true, .inside = true});
  frame({}, {.position = out, .primaryDown = true, .inside = true});
  frame({}, {.position = out, .primaryDown = true, .inside = true});
  EXPECT_TRUE(two.has<plum::TearingOff>());  // outlined while that far out
  frame({}, {.position = out, .inside = true});
  ASSERT_EQ(detaches.size(), 1U);
  EXPECT_EQ(detaches[0].index, 1);
  EXPECT_EQ(detaches[0].tabs, tabs);
  EXPECT_EQ(detaches[0].screenPosition, out);  // the main window maps 1:1 here
  EXPECT_EQ(tabs.get<plum::Tabs>().labels, (std::vector<std::string>{"One", "Three"}));
  ASSERT_TRUE(detached.is_valid());
  EXPECT_TRUE(detached.has<plum::DetachedTabsWindow>());
  EXPECT_EQ(detached.get<plum::NativeWindow>().title, "Two");
  frame();
  frame();
  ASSERT_EQ(system.made.size(), 1U);  // its own OS window
  flecs::entity copy;
  detached.children([&](flecs::entity c) {
    if (c.has<plum::Tabs>()) {
      copy = c;
    }
  });
  ASSERT_TRUE(copy.is_valid());
  EXPECT_EQ(copy.get<plum::Tabs>().labels, std::vector<std::string>{"Two"});
  bool pageMoved = false;
  copy.children([&](flecs::entity c) {
    pageMoved = pageMoved || (c.has<plum::TextVisual>() && c.get<plum::TextVisual>().text == "page two");
  });
  EXPECT_TRUE(pageMoved);

  // Drag it back from its window onto the main bar, after "One": the main window's
  // point, seen from the detached window (screen = its position + local).
  FakeWindow& window = *system.made[0];
  const flecs::entity lone = tabEntities(copy).at(0);
  const glm::vec2 grab = center(lone);
  const std::vector<flecs::entity> mainTabs = tabEntities(tabs);
  const glm::vec2 target = center(mainTabs[0]) + glm::vec2{mainTabs[0].get<plum::LayoutRect>().size.x * 0.4F, 0};
  const glm::vec2 there = target - window.screenPosition();  // in the detached window's space
  window.pointerState = {.position = grab, .primaryDown = true, .inside = true};
  frame();
  window.pointerState = {.position = grab + glm::vec2{20, 20}, .primaryDown = true, .inside = true};
  frame();
  window.pointerState = {.position = there, .primaryDown = true, .inside = false};
  frame();
  window.pointerState = {.position = there, .inside = false};
  frame();
  ASSERT_EQ(moves.size(), 1U);
  EXPECT_EQ(moves[0].tabs, copy);  // about the torn-off Tabs, delivered to the original
  EXPECT_EQ(moves[0].to, tabs);
  EXPECT_EQ(moves[0].at, 1);
  EXPECT_EQ(tabs.get<plum::Tabs>().labels, (std::vector<std::string>{"One", "Two", "Three"}));
  EXPECT_EQ(tabs.get<plum::Tabs>().selected, 1);
  frame();
  EXPECT_FALSE(detached.is_alive());  // the emptied window closed
  frame();
  EXPECT_TRUE(system.destroyed());
}

// Dragged from its own window over the main one, a torn-off tab shows where it would land:
// a marker in the gap of the bar under the pointer, or over the whole of a Tabs whose bar
// was emptied (which takes the drop there).
TEST_F(NativeWindowTest, ATabDraggedFromItsWindowShowsWhereItLandsAlsoInAnEmptiedBar) {
  const flecs::entity mainWindowEntity = plum::makeWindow(root, {.width = plum::SizeRule::fixed(400)});
  const flecs::entity tabs = world.entity().child_of(mainWindowEntity).set<plum::Tabs>(
      {.labels = {"One", "Two", "Three"}, .detachable = true, .group = "docs"});
  for (const char* name : {"page one", "page two", "page three"}) {
    plum::makeLabel(tabs, name).set<plum::LayoutItem>({plum::SizeRule::fixed(300), plum::SizeRule::fixed(120)});
  }
  int moves = 0;
  tabs.observe<plum::TabMoveRequested>([&](plum::TabMoveRequested& r) {
    ++moves;
    plum::moveTab(r.tabs, r.index, r.to, r.at);
  });
  frame();
  frame();
  const auto tabEntities = [](flecs::entity owner) {
    std::vector<flecs::entity> found;
    owner.children([&](flecs::entity bar) {
      if (bar.has<plum::TabBar>()) {
        bar.children([&](flecs::entity tab) {
          if (tab.has<plum::Tab>()) {
            found.push_back(tab);
          }
        });
      }
    });
    return found;
  };
  const auto center = [](flecs::entity e) {
    return glm::vec2{e.get<plum::WorldTransform2D>().matrix * glm::vec3{e.get<plum::LayoutRect>().size * 0.5F, 1.0F}};
  };
  const auto tornCopy = [](flecs::entity window) {
    flecs::entity found;
    window.children([&](flecs::entity c) {
      if (c.has<plum::Tabs>()) {
        found = c;
      }
    });
    return found;
  };
  const auto marker = [&] {
    flecs::entity found;
    world.each([&found](flecs::entity e, const plum::BoxVisual&) {
      if (e.has<plum::WidgetPart>() && e.has<plum::Floating>() && e.parent().is_valid() &&
          (e.parent().has<plum::TabBar>() || e.parent().has<plum::Tabs>()) && e.get<plum::DrawOrder>().z == 100.0F) {
        found = e;
      }
    });
    return found;
  };
  // "Two" in a window of its own; dragged back over the main bar's gap after "One".
  const flecs::entity detached = plum::detachTab(tabs, 1, {600, 300});
  frame();
  frame();
  ASSERT_EQ(system.made.size(), 1U);
  FakeWindow& window = *system.made[0];
  const flecs::entity lone = tabEntities(tornCopy(detached)).at(0);
  const glm::vec2 grab = center(lone);
  const std::vector<flecs::entity> mainTabs = tabEntities(tabs);
  const glm::vec2 target = center(mainTabs[0]) + glm::vec2{mainTabs[0].get<plum::LayoutRect>().size.x * 0.4F, 0};
  const glm::vec2 there = target - window.screenPosition();
  window.pointerState = {.position = grab, .primaryDown = true, .inside = true};
  frame();
  window.pointerState = {.position = grab + glm::vec2{20, 20}, .primaryDown = true, .inside = true};
  frame();
  // Over the main window now: there the pointer is inside.
  window.pointerState = {.position = there, .primaryDown = true, .inside = false};
  frame({}, {.position = target, .inside = true});
  frame({}, {.position = target, .inside = true});
  EXPECT_TRUE(lone.has<plum::TearingOff>()) << "out of its window: torn off";
  const flecs::entity shown = marker();
  ASSERT_TRUE(shown.is_valid());
  EXPECT_FALSE(shown.has<plum::Hidden>());
  EXPECT_TRUE(shown.parent().has<plum::TabBar>());
  // In the gap between "One" and "Three", across the bar.
  const float gapX = mainTabs[1].get<plum::Transform2D>().position.x;  // "Three" now second
  EXPECT_NEAR(shown.get<plum::Transform2D>().position.x + 1.5F, gapX - 2.0F, 1.0F);
  window.pointerState = {.position = there, .inside = false};
  frame({}, {.position = target, .inside = true});
  frame({}, {.position = target, .inside = true});
  EXPECT_EQ(moves, 1);
  EXPECT_EQ(tabs.get<plum::Tabs>().labels, (std::vector<std::string>{"One", "Two", "Three"}));
  EXPECT_TRUE(shown.has<plum::Hidden>());

  // Every tab torn off: the emptied Tabs takes a drop anywhere on it, highlighted whole.
  const flecs::entity last = plum::detachTab(tabs, 2, {600, 100});
  frame();
  plum::detachTab(tabs, 1, {600, 500});
  frame();
  plum::detachTab(tabs, 0, {600, 700});
  for (int i = 0; i < 3; ++i) {
    frame();
  }
  ASSERT_TRUE(tabs.get<plum::Tabs>().labels.empty());
  FakeWindow& third = *system.made.at(1);  // "Three"'s window
  const flecs::entity three = tabEntities(tornCopy(last)).at(0);
  const glm::vec2 grip = center(three);
  const glm::vec2 onTabs = center(tabs);
  third.pointerState = {.position = grip, .primaryDown = true, .inside = true};
  frame();
  third.pointerState = {.position = grip + glm::vec2{20, 20}, .primaryDown = true, .inside = true};
  frame();
  third.pointerState = {.position = onTabs - third.screenPosition(), .primaryDown = true, .inside = false};
  frame({}, {.position = onTabs, .inside = true});
  frame({}, {.position = onTabs, .inside = true});
  const flecs::entity whole = marker();
  ASSERT_TRUE(whole.is_valid());
  EXPECT_FALSE(whole.has<plum::Hidden>());
  EXPECT_EQ(whole.parent(), tabs);
  EXPECT_EQ(whole.get<plum::BoxVisual>().size, tabs.get<plum::LayoutRect>().size);
  third.pointerState = {.position = onTabs - third.screenPosition(), .inside = false};
  frame({}, {.position = onTabs, .inside = true});
  frame({}, {.position = onTabs, .inside = true});
  EXPECT_EQ(moves, 2);
  EXPECT_EQ(tabs.get<plum::Tabs>().labels, std::vector<std::string>{"Three"});
}

// As on Wayland: every window says it is at (0, 0), and there is no place to give it.
TEST_F(NativeWindowTest, WithoutPlacesWindowsAreNeitherPlacedNorReadBack) {
  system.places = false;
  system.opensAt = glm::vec2{0, 0};
  system.setDisplays({{.name = "one", .size = {1000, 800}, .workSize = {1000, 800}, .primary = true}});
  const flecs::entity saved = plum::makeNativeWindow(world, {.title = "Saved", .size = {300, 200}, .position = glm::vec2{700, 80}});
  const flecs::entity fresh = plum::makeNativeWindow(world, {.title = "Fresh", .size = {300, 200}});
  frame();
  frame();
  ASSERT_EQ(system.made.size(), 2U);
  EXPECT_FALSE(system.made[0]->config.position);
  EXPECT_FALSE(system.made[1]->config.position);
  EXPECT_EQ(saved.get<plum::NativeWindow>().position, glm::vec2(700, 80));  // for a run that has places
  EXPECT_FALSE(fresh.get<plum::NativeWindow>().position);
  saved.ensure<plum::NativeWindow>().position = glm::vec2{5, 6};
  system.setDisplays({{.name = "other", .size = {500, 400}, .workSize = {500, 400}, .primary = true}});
  frame();
  for (const FakeWindow* window : system.made) {
    EXPECT_EQ(window->place, glm::vec2(0, 0));
    EXPECT_EQ(window->movedOntoScreen, 0);
  }
  // The rest follows as everywhere.
  system.made[0]->setSize({400, 300});
  frame();
  EXPECT_EQ(saved.get<plum::NativeWindow>().size, glm::vec2(400, 300));
  // A point of one window lies in no other.
  const glm::vec2 point = plum::toScreen(saved, {30, 40});
  EXPECT_EQ(plum::fromScreen(saved, point), glm::vec2(30, 40));
  EXPECT_GT(glm::distance(plum::fromScreen(fresh, point), glm::vec2(0)), 10000.0F);
  EXPECT_GT(glm::distance(plum::fromScreen(root, point), glm::vec2(0)), 10000.0F);
}

TEST_F(NativeWindowTest, WithoutPlacesATornOffTabIsNotDroppedOnAnotherWindow) {
  system.places = false;
  system.opensAt = glm::vec2{0, 0};
  const flecs::entity tabs = plum::spawn(plum::makeWindow(root, {.width = plum::SizeRule::fixed(400)}),
                                         plum::Tabs{.labels = {"One", "Two"}, .detachable = true, .group = "docs"});
  plum::makeLabel(tabs, "page one");
  plum::makeLabel(tabs, "page two");
  int detaches = 0;
  int moves = 0;
  tabs.observe<plum::TabDetachRequested>([&](plum::TabDetachRequested&) { ++detaches; });
  tabs.observe<plum::TabMoveRequested>([&](plum::TabMoveRequested&) { ++moves; });
  frame();
  const flecs::entity detached = plum::detachTab(tabs, 1, {300, 300});
  frame();
  frame();
  ASSERT_EQ(system.made.size(), 1U);
  const auto firstTab = [this](flecs::entity window) {
    flecs::entity found;
    world.each([&](flecs::entity tab, const plum::Tab&) {
      if (!found.is_valid() && plum::windowRootOf(tab) == window) {
        found = tab;
      }
    });
    return found;
  };
  const auto center = [](flecs::entity e) {
    return glm::vec2{e.get<plum::WorldTransform2D>().matrix * glm::vec3{e.get<plum::LayoutRect>().size * 0.5F, 1.0F}};
  };
  // From its window to where the main window's bar would be if both began at the same place,
  // by way of far below: that is far enough from its own bar in any case.
  FakeWindow& window = *system.made[0];
  const glm::vec2 grab = center(firstTab(detached));
  const glm::vec2 out = center(firstTab(root)) + glm::vec2{0, 0};
  const glm::vec2 target = glm::distance(out, grab) > 60.0F ? out : grab + glm::vec2{0, 200};
  window.pointerState = {.position = grab, .primaryDown = true, .inside = true};
  frame();
  window.pointerState = {.position = grab + glm::vec2{20, 20}, .primaryDown = true, .inside = true};
  frame();
  window.pointerState = {.position = target, .primaryDown = true, .inside = true};
  frame();
  frame();
  window.pointerState = {.position = target, .inside = true};
  frame();
  EXPECT_EQ(moves, 0);
  EXPECT_EQ(detaches, 1);
}

TEST_F(NativeWindowTest, AWindowIsKeptAtLeastAsLargeAsItsContentNeeds) {
  const flecs::entity tool = plum::makeNativeWindow(world, {.title = "Tool", .size = {300, 50}});
  world.entity().child_of(tool).set<plum::LayoutItem>(
      {plum::SizeRule::fixed(120), plum::SizeRule::fixed(90)});
  frame();
  frame();
  FakeWindow& window = *system.made.at(0);
  const glm::vec2 needs{120 + 24, 90 + 24};  // the box and the window's default padding
  EXPECT_EQ(window.minimum, needs);  // the OS stops resizes below it
  EXPECT_EQ(tool.get<plum::NativeWindow>().size, glm::vec2(300, 114));  // grown where too small
  frame();
  EXPECT_EQ(window.size.height, 114 * 2);  // and the OS window with it (a 2x screen)
}

TEST_F(NativeWindowTest, ClosingTheWindowWithTheKeyboardFocusGivesItToTheMainWindow) {
  const flecs::entity behind = plum::makeNativeWindow(world, {.title = "Behind"});
  const flecs::entity front = plum::makeNativeWindow(world, {.title = "Front"});
  frame();
  ASSERT_EQ(system.made.size(), 2U);
  system.made[0]->hasFocus = false;  // "Behind"
  EXPECT_CALL(mainWindow, focus()).Times(0);
  behind.destruct();
  frame();
  ::testing::Mock::VerifyAndClearExpectations(&mainWindow);
  EXPECT_CALL(mainWindow, focus()).Times(1);  // macOS would leave no window with the keys
  front.destruct();
  frame();
}

TEST_F(NativeWindowTest, TheCloseButtonOfATornOffWindowAsksToCloseEachOfItsTabs) {
  const flecs::entity tabs = world.entity().child_of(plum::makeWindow(root)).set<plum::Tabs>(
      {.labels = {"One", "Two", "Three"}, .detachable = true});
  for (const char* name : {"page one", "page two", "page three"}) {
    plum::makeLabel(tabs, name);
  }
  std::vector<std::pair<flecs::entity, int>> asked;
  bool agree = false;
  tabs.observe<plum::TabCloseRequested>([&](plum::TabCloseRequested& r) {
    asked.emplace_back(r.tabs, r.index);
    if (agree) {
      plum::closeTab(r.tabs, r.index);
    }
  });
  frame();
  const flecs::entity window = plum::detachTab(tabs, 1, {300, 200});
  flecs::entity copy;
  window.children([&](flecs::entity c) {
    if (c.has<plum::Tabs>()) {
      copy = c;
    }
  });
  ASSERT_TRUE(copy.is_valid());
  ASSERT_TRUE(plum::moveTab(tabs, 0, copy, 1));  // "Two", "One" in the torn-off window
  frame();
  frame();
  ASSERT_EQ(system.made.size(), 1U);

  // The app says no: everything stays.
  system.made[0]->closeRequested = true;
  frame();
  const std::vector<std::pair<flecs::entity, int>> lastFirst{{copy, 1}, {copy, 0}};
  EXPECT_EQ(asked, lastFirst);  // about the torn-off Tabs, at the Tabs they came from
  EXPECT_TRUE(window.is_alive());
  EXPECT_EQ(copy.get<plum::Tabs>().labels, (std::vector<std::string>{"Two", "One"}));

  // The app agrees: the tabs close, then the emptied window.
  asked.clear();
  agree = true;
  system.made[0]->closeRequested = true;
  frame();
  EXPECT_EQ(asked, lastFirst);
  EXPECT_EQ(tabs.get<plum::Tabs>().labels, std::vector<std::string>{"Three"});
  frame();
  EXPECT_FALSE(window.is_alive());
  frame();
  EXPECT_TRUE(system.destroyed());
}

TEST_F(NativeWindowTest, ATabCountsAsTornOffByItsDistanceFromTheTurnedBar) {
  const flecs::entity holder = plum::makeWindow(root, {.width = plum::SizeRule::fixed(300)});
  holder.ensure<plum::Transform2D>() = {.position = {300, 150}, .rotation = glm::quarter_pi<float>()};
  const flecs::entity tabs = world.entity().child_of(holder).set<plum::Tabs>(
      {.labels = {"One", "Two", "Three"}, .detachable = true});
  for (const char* name : {"page one", "page two", "page three"}) {
    plum::makeLabel(tabs, name);
  }
  frame();
  frame();
  flecs::entity bar;
  std::vector<flecs::entity> tabEntities;
  tabs.children([&](flecs::entity c) {
    if (c.has<plum::TabBar>()) {
      bar = c;
    }
  });
  bar.children([&](flecs::entity t) {
    if (t.has<plum::Tab>()) {
      tabEntities.push_back(t);
    }
  });
  const flecs::entity two = tabEntities.at(1);
  const glm::mat3 barWorld = bar.get<plum::WorldTransform2D>().matrix;
  const glm::vec2 barSize = bar.get<plum::LayoutRect>().size;
  const auto onBar = [&](glm::vec2 local) { return glm::vec2{barWorld * glm::vec3{local, 1.0F}}; };
  const glm::vec2 grab =
      glm::vec2{two.get<plum::WorldTransform2D>().matrix * glm::vec3{two.get<plum::LayoutRect>().size * 0.5F, 1.0F}};
  // 60 px from the bar's middle along its normal (out of its lower edge): inside the bar's upright
  // bounding box, but well past the 40 px.
  const glm::vec2 far = onBar({barSize.x * 0.5F, barSize.y + 60.0F});
  const plum::ClipRect bounds = plum::transformedBounds(barWorld, {0, 0}, barSize);
  EXPECT_TRUE(far.x > bounds.min.x && far.x < bounds.max.x && far.y > bounds.min.y && far.y < bounds.max.y);
  const glm::vec2 near = onBar({barSize.x * 0.5F, barSize.y + 20.0F});
  frame({}, {.position = grab, .primaryDown = true, .inside = true});
  frame({}, {.position = near, .primaryDown = true, .inside = true});
  frame({}, {.position = near, .primaryDown = true, .inside = true});
  EXPECT_FALSE(two.has<plum::TearingOff>());  // 20 px out
  frame({}, {.position = far, .primaryDown = true, .inside = true});
  frame({}, {.position = far, .primaryDown = true, .inside = true});
  EXPECT_TRUE(two.has<plum::TearingOff>());  // 60 px out
  frame({}, {.position = far, .inside = true});
}

TEST_F(NativeWindowTest, ADropMeetsATurnedBarInTheBarsOwnCoordinates) {
  const flecs::entity holder = plum::makeWindow(root, {.width = plum::SizeRule::fixed(300)});
  holder.ensure<plum::Transform2D>() = {.position = {500, 60}, .rotation = glm::half_pi<float>()};
  const flecs::entity tabs = world.entity().child_of(holder).set<plum::Tabs>(
      {.labels = {"One", "Two", "Three"}, .detachable = true, .group = "docs"});
  for (const char* name : {"page one", "page two", "page three"}) {
    plum::makeLabel(tabs, name);
  }
  int moves = 0;
  tabs.observe<plum::TabMoveRequested>([&](plum::TabMoveRequested& r) {
    ++moves;
    plum::moveTab(r.tabs, r.index, r.to, r.at);
  });
  const auto barOf = [](flecs::entity owner) {
    flecs::entity found;
    owner.children([&](flecs::entity c) {
      if (c.has<plum::TabBar>()) {
        found = c;
      }
    });
    return found;
  };
  const auto tabsOf = [](flecs::entity bar) {
    std::vector<flecs::entity> found;
    bar.children([&](flecs::entity tab) {
      if (tab.has<plum::Tab>()) {
        found.push_back(tab);
      }
    });
    return found;
  };
  const auto inWorld = [](flecs::entity e, glm::vec2 local) {
    return glm::vec2{e.get<plum::WorldTransform2D>().matrix * glm::vec3{local, 1.0F}};
  };
  // Drags the torn-off tab of the newest window to a point of the main window (1:1 screen).
  const auto dragBack = [&](glm::vec2 screen) {
    FakeWindow& window = *system.made.back();
    flecs::entity copy;
    world.each([&](flecs::entity e, const plum::TabsOrigin&) { copy = e; });
    const flecs::entity lone = tabsOf(barOf(copy)).at(0);
    const glm::vec2 grab = inWorld(lone, lone.get<plum::LayoutRect>().size * 0.5F);
    const glm::vec2 there = screen - window.screenPosition();
    window.pointerState = {.position = grab, .primaryDown = true, .inside = true};
    frame();
    window.pointerState = {.position = grab + glm::vec2{20, 20}, .primaryDown = true, .inside = true};
    frame();
    window.pointerState = {.position = there, .primaryDown = true, .inside = false};
    frame();
    window.pointerState = {.position = there, .inside = false};
    frame();
    window.pointerState = {};
    frame();
  };
  frame();
  plum::detachTab(tabs, 2, {600, 400});  // "Three" into a window of its own
  frame();
  frame();

  // Turned a quarter: on screen the tabs run downwards. Between "One" and "Two" along the bar.
  {
    const flecs::entity bar = barOf(tabs);
    const std::vector<flecs::entity> two = tabsOf(bar);
    ASSERT_EQ(two.size(), 2U);
    const glm::vec2 one = inWorld(two[0], two[0].get<plum::LayoutRect>().size * 0.5F);
    const glm::vec2 second = inWorld(two[1], two[1].get<plum::LayoutRect>().size * 0.5F);
    EXPECT_NEAR(one.x, second.x, 0.5F);  // the same screen column
    dragBack((one + second) * 0.5F);
  }
  EXPECT_EQ(moves, 1);
  EXPECT_EQ(tabs.get<plum::Tabs>().labels, (std::vector<std::string>{"One", "Three", "Two"}));

  // Turned an eighth: the corner of the bar's upright bounding box is not on the bar.
  plum::detachTab(tabs, 1, {600, 400});
  holder.ensure<plum::Transform2D>().rotation = glm::quarter_pi<float>();
  frame();
  frame();
  {
    const flecs::entity bar = barOf(tabs);
    const glm::vec2 size = bar.get<plum::LayoutRect>().size;
    const glm::mat3& matrix = bar.get<plum::WorldTransform2D>().matrix;
    const plum::ClipRect bounds = plum::transformedBounds(matrix, glm::vec2{0.0F}, size);
    const glm::vec2 corner = bounds.min + glm::vec2{3.0F};
    const glm::vec2 local{glm::inverse(matrix) * glm::vec3{corner, 1.0F}};
    EXPECT_TRUE(local.x < 0.0F || local.y < 0.0F || local.x > size.x || local.y > size.y);
    dragBack(corner);
  }
  EXPECT_EQ(moves, 1);  // nothing dropped there
  EXPECT_EQ(tabs.get<plum::Tabs>().labels, (std::vector<std::string>{"One", "Two"}));
}

TEST(NativeWindowWithoutSystemTest, BecomesAWindowInsideTheMainOne) {
  // A browser page (or no window system): the same code shows the window in the canvas.
  flecs::world world;
  plum::UiSystem ui{world};
  NiceMock<plum::testing_support::MockRenderer> renderer;
  ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
  const flecs::entity root = world.entity().set<plum::Transform2D>({});
  const flecs::entity tool = plum::makeNativeWindow(world, {.title = "Tool", .size = {220, 120}});
  const flecs::entity apply = plum::makeButton(tool, "Apply");
  int asked = 0;
  tool.observe<plum::CloseRequested>([&](plum::CloseRequested& request) {
    EXPECT_EQ(request.reason, plum::CloseReason::WindowButton);
    ++asked;
  });
  EXPECT_CALL(renderer, addSurface(_)).Times(0);
  ui.update(root, {}, renderer);
  ui.update(root, {}, renderer);
  EXPECT_EQ(ui.nativeWindow(tool), nullptr);
  EXPECT_EQ(tool.parent(), root);  // part of the main window's scene
  ASSERT_TRUE(tool.has<plum::InCanvasWindow>());
  EXPECT_EQ(tool.get<plum::LayoutRect>().size, glm::vec2(220.0F, 120.0F));  // its size, title row inside
  EXPECT_TRUE(apply.has<plum::LayoutRect>());
  tool.ensure<plum::NativeWindow>().size = {260, 150};  // resized from code
  ui.update(root, {}, renderer);
  EXPECT_EQ(tool.get<plum::LayoutRect>().size, glm::vec2(260.0F, 150.0F));
  const flecs::entity title = tool.get<plum::InCanvasWindow>().title;
  EXPECT_EQ(title.get<plum::TextVisual>().text, "Tool");
  tool.ensure<plum::NativeWindow>().title = "Renamed";
  ui.update(root, {}, renderer);
  EXPECT_EQ(title.get<plum::TextVisual>().text, "Renamed");

  // Its close button asks like an OS window's.
  flecs::entity close;
  title.parent().children([&](flecs::entity c) {
    if (c.has<plum::Button>()) {
      close = c;
    }
  });
  ASSERT_TRUE(close.is_valid());
  const glm::vec2 at =
      glm::vec2{close.get<plum::WorldTransform2D>().matrix * glm::vec3{close.get<plum::LayoutRect>().size * 0.5F, 1.0F}};
  ui.update(root, {.pointer = {.position = at, .primaryDown = true, .inside = true}}, renderer);
  ui.update(root, {.pointer = {.position = at, .inside = true}}, renderer);
  EXPECT_EQ(asked, 1);
  ui.draw(root, renderer);
}

TEST(NativeWindowWithoutSystemTest, IsResizedByItsGripAndTheComponentFollows) {
  flecs::world world;
  plum::UiSystem ui{world};
  NiceMock<plum::testing_support::MockRenderer> renderer;
  ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
  // Turned, too: the grip follows the pointer in the window's own coordinates.
  for (const float turn : {0.0F, 0.5F}) {
    const flecs::entity root = world.entity().set<plum::Transform2D>({.rotation = turn});
    const flecs::entity tool =
        plum::makeNativeWindow(world, {.title = "Tool", .size = {220, 120}, .position = glm::vec2{200, 50}});
    plum::spawn(tool, plum::LayoutItem{plum::SizeRule::fixed(100), plum::SizeRule::fixed(40)});
    const auto frame = [&](const plum::UiInput& input = {}) { ui.update(root, input, renderer); };
    frame();
    frame();
    ASSERT_TRUE(tool.get<plum::InCanvasWindow>().grip.is_valid());
    const auto inWindow = [&](glm::vec2 at) {
      return glm::vec2{tool.get<plum::WorldTransform2D>().matrix * glm::vec3{at, 1.0F}};
    };
    const auto drag = [&](glm::vec2 by) {
      const glm::vec2 corner = tool.get<plum::LayoutRect>().size - 6.0F;
      const glm::vec2 from = inWindow(corner);
      const glm::vec2 to = inWindow(corner + by);
      frame({.pointer = {.position = from, .inside = true}});
      frame({.pointer = {.position = from, .primaryDown = true, .inside = true}});
      frame({.pointer = {.position = to, .primaryDown = true, .inside = true}});
      frame({.pointer = {.position = to, .inside = true}});
      frame();
    };
    const auto near = [](glm::vec2 a, glm::vec2 b) { return glm::all(glm::lessThan(glm::abs(a - b), glm::vec2{0.6F})); };
    drag({60, 30});
    EXPECT_TRUE(near(tool.get<plum::LayoutRect>().size, {280, 150})) << turn;
    EXPECT_TRUE(near(tool.get<plum::NativeWindow>().size, {280, 150})) << turn << ": written back";
    drag({-1000, -1000});
    EXPECT_GE(tool.get<plum::LayoutRect>().size.x, 100.0F) << "not below its content";
    EXPECT_GE(tool.get<plum::LayoutRect>().size.y, 40.0F);
    tool.ensure<plum::NativeWindow>().size = {260, 140};  // code still can
    frame();
    EXPECT_EQ(tool.get<plum::LayoutRect>().size, glm::vec2(260, 140)) << turn;
    root.destruct();
  }
}

TEST(NativeWindowWithoutSystemTest, HasNoGripWhenItIsNotResizable) {
  flecs::world world;
  plum::UiSystem ui{world};
  NiceMock<plum::testing_support::MockRenderer> renderer;
  ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
  const flecs::entity root = world.entity().set<plum::Transform2D>({});
  const flecs::entity asks = plum::makeNativeWindow(world, {.title = "Sure?", .size = {220, 120}, .resizable = false});
  ui.update(root, {}, renderer);
  EXPECT_FALSE(asks.get<plum::InCanvasWindow>().grip.is_valid());
  asks.children([](flecs::entity c) { EXPECT_FALSE(c.has<plum::ResizeHandle>()); });
}

TEST(NativeWindowWithoutSystemTest, OpensInFrontOfTheAppsWindowsOnHigherLayers) {
  // An OS window opens in front of the main window; its stand-in in the page must too, also
  // in front of app windows on a layer above 0 (the sandbox's Inspector opened behind its
  // Settings window in the browser, so a click on its Close button reached Settings).
  flecs::world world;
  plum::UiSystem ui{world};
  NiceMock<plum::testing_support::MockRenderer> renderer;
  ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
  const flecs::entity root = world.entity().set<plum::Transform2D>({});
  const flecs::entity settings = plum::makeWindow(root, {.width = plum::SizeRule::fixed(400), .layer = 3});
  plum::makeButton(settings, "Behind").ensure<plum::LayoutItem>().height = plum::SizeRule::fixed(400);
  ui.update(root, {}, renderer);
  const flecs::entity tool = plum::makeNativeWindow(world, {.title = "Tool", .size = {220, 120}});
  const flecs::entity apply = plum::makeButton(tool, "Apply");
  ui.update(root, {}, renderer);
  ui.update(root, {}, renderer);
  ASSERT_TRUE(tool.has<plum::InCanvasWindow>());
  const glm::vec2 at =
      glm::vec2{apply.get<plum::WorldTransform2D>().matrix * glm::vec3{apply.get<plum::LayoutRect>().size * 0.5F, 1.0F}};
  EXPECT_LT(at.x, 400.0F);  // over the Settings window
  EXPECT_EQ(plum::pick(root, at), apply);
}

TEST(NativeWindowWithoutSystemTest, ATornOffTabGetsAnInCanvasWindowThatClosesWhenEmpty) {
  flecs::world world;
  plum::UiSystem ui{world};
  NiceMock<plum::testing_support::MockRenderer> renderer;
  ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
  const flecs::entity root = world.entity().set<plum::Transform2D>({});
  const flecs::entity tabs = world.entity().child_of(plum::makeWindow(root)).set<plum::Tabs>(
      {.labels = {"One", "Two"}, .detachable = true});
  plum::makeLabel(tabs, "page one");
  plum::makeLabel(tabs, "page two");
  ui.update(root, {}, renderer);
  const flecs::entity window = plum::detachTab(tabs, 1, {300, 200});
  ui.update(root, {}, renderer);
  ui.update(root, {}, renderer);
  ASSERT_TRUE(window.has<plum::InCanvasWindow>());
  EXPECT_EQ(window.parent(), root);
  EXPECT_EQ(window.get<plum::Transform2D>().position, glm::vec2(270, 180));  // near the point
  flecs::entity copy;
  window.children([&](flecs::entity c) {
    if (c.has<plum::Tabs>()) {
      copy = c;
    }
  });
  ASSERT_TRUE(copy.is_valid());
  EXPECT_TRUE(plum::moveTab(copy, 0, tabs, 1));
  EXPECT_EQ(tabs.get<plum::Tabs>().labels, (std::vector<std::string>{"One", "Two"}));
  ui.update(root, {}, renderer);  // the emptied window closes after the events
  EXPECT_FALSE(window.is_alive());
}

TEST(NativeWindowWithoutSystemTest, TheCrossOfATornOffInCanvasWindowAsksToCloseItsTabs) {
  flecs::world world;
  plum::UiSystem ui{world};
  NiceMock<plum::testing_support::MockRenderer> renderer;
  ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
  const flecs::entity root = world.entity().set<plum::Transform2D>({});
  const flecs::entity tabs = world.entity().child_of(plum::makeWindow(root)).set<plum::Tabs>(
      {.labels = {"One", "Two"}, .detachable = true});
  plum::makeLabel(tabs, "page one");
  plum::makeLabel(tabs, "page two");
  tabs.observe<plum::TabCloseRequested>([](plum::TabCloseRequested& r) { plum::closeTab(r.tabs, r.index); });
  ui.update(root, {}, renderer);
  const flecs::entity window = plum::detachTab(tabs, 1, {300, 200});
  ui.update(root, {}, renderer);
  ui.update(root, {}, renderer);
  ASSERT_TRUE(window.has<plum::InCanvasWindow>());
  flecs::entity close;
  window.get<plum::InCanvasWindow>().title.parent().children([&](flecs::entity c) {
    if (c.has<plum::Button>()) {
      close = c;
    }
  });
  ASSERT_TRUE(close.is_valid());
  const glm::vec2 at =
      glm::vec2{close.get<plum::WorldTransform2D>().matrix * glm::vec3{close.get<plum::LayoutRect>().size * 0.5F, 1.0F}};
  ui.update(root, {.pointer = {.position = at, .primaryDown = true, .inside = true}}, renderer);
  ui.update(root, {.pointer = {.position = at, .inside = true}}, renderer);
  ui.update(root, {}, renderer);
  EXPECT_EQ(tabs.get<plum::Tabs>().labels, std::vector<std::string>{"One"});
  EXPECT_FALSE(window.is_alive());
}

}  // namespace
