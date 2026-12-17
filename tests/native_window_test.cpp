// NativeWindow entities through UiSystem: each gets an OS window (a fake here) and a render
// surface, is laid out at its window's size, takes its own window's pointer and keys, is
// drawn into its own surface, and reports its close button.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <glm/gtc/constants.hpp>

#include "engine/ecs/components.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/modal.hpp"
#include "engine/ecs/native_window.hpp"
#include "engine/ecs/ui.hpp"
#include "engine/ecs/widgets.hpp"
#include "engine/render/affine2d.hpp"
#include "mocks.hpp"

namespace {

using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;

// A window whose input and size the test sets.
class FakeWindow final : public engine::IWindow {
 public:
  explicit FakeWindow(engine::WindowConfig config, bool* destroyed = nullptr)
      : config(std::move(config)), destroyed_(destroyed) {
    size = {this->config.width * 2, this->config.height * 2};  // a 2x screen
  }
  ~FakeWindow() override {
    if (destroyed_ != nullptr) {
      *destroyed_ = true;
    }
  }
  FakeWindow(const FakeWindow&) = delete;
  FakeWindow& operator=(const FakeWindow&) = delete;

  void pollEvents() override {}
  [[nodiscard]] std::span<const engine::InputEvent> inputEvents() const override { return events; }
  [[nodiscard]] bool hadInput() const override { return !events.empty(); }
  bool takeContentLost() override { return false; }
  [[nodiscard]] bool shouldClose() const override { return false; }
  [[nodiscard]] bool isVisible() const override { return true; }
  [[nodiscard]] bool isFocused() const override { return hasFocus; }
  void waitEvents(double) override {}
  void wake() override {}
  [[nodiscard]] engine::FramebufferSize framebufferSize() const override { return size; }
  [[nodiscard]] float contentScale() const override { return 2.0F; }
  [[nodiscard]] engine::PointerState pointer() const override { return pointerState; }
  [[nodiscard]] engine::NativeWindowHandle nativeHandle() const override { return {}; }
  [[nodiscard]] glm::vec2 screenPosition() const override { return {100, 100}; }
  // Screen units are logical pixels here (as on macOS); the main mock window maps 1:1.
  [[nodiscard]] glm::vec2 toScreen(glm::vec2 local) const override { return screenPosition() + local; }
  [[nodiscard]] glm::vec2 toWindow(glm::vec2 screen) const override { return screen - screenPosition(); }
  void setTitle(std::string_view title) override { config.title = title; }
  void setSize(glm::vec2 logical) override {
    size = {static_cast<int>(logical.x * 2), static_cast<int>(logical.y * 2)};
  }
  void setMinimumSize(glm::vec2 logical) override { minimum = logical; }
  bool takeCloseRequest() override { return std::exchange(closeRequested, false); }
  void focus() override { ++focused; }

  engine::WindowConfig config;
  engine::FramebufferSize size{};
  engine::PointerState pointerState{};
  std::vector<engine::InputEvent> events;
  bool closeRequested{false};
  bool hasFocus{true};
  int focused{0};
  glm::vec2 minimum{0.0F};

 private:
  bool* destroyed_;
};

class FakeWindowSystem final : public engine::IWindowSystem {
 public:
  [[nodiscard]] bool supportsWindows() const override { return true; }
  [[nodiscard]] std::unique_ptr<engine::IWindow> createWindow(const engine::WindowConfig& config) override {
    auto window = std::make_unique<FakeWindow>(config, &destroyed);
    made.push_back(window.get());
    return window;
  }
  void pollEvents() override {}
  void waitEvents(double) override {}
  [[nodiscard]] bool hadInput() const override { return false; }
  [[nodiscard]] bool anyVisible() const override { return true; }
  [[nodiscard]] bool anyFocused() const override { return true; }
  [[nodiscard]] glm::vec2 cursorScreenPosition() const override { return {}; }

  std::vector<FakeWindow*> made;
  bool destroyed{false};
};

// A screen-reader connection that is always active and keeps what it was sent.
class FakeAccess final : public engine::IAccessibility {
 public:
  [[nodiscard]] bool active() const override { return true; }
  [[nodiscard]] std::uint64_t activations() const override { return 1; }
  void update(const engine::AccessTreeUpdate& changes) override {
    for (const engine::AccessNode& node : changes.nodes) {
      names.push_back(node.name);
    }
  }
  [[nodiscard]] std::vector<engine::AccessActionRequest> takeActions() override { return std::exchange(actions, {}); }
  [[nodiscard]] std::unique_ptr<engine::IAccessibility> forWindow(engine::IWindow&, const std::string& name) override {
    auto other = std::make_unique<FakeAccess>();
    other->title = name;
    others.push_back(other.get());
    return other;
  }
  std::string title;
  std::vector<std::string> names;
  std::vector<engine::AccessActionRequest> actions;
  std::vector<FakeAccess*> others;
};

class NativeWindowTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
    ON_CALL(renderer, contentScale()).WillByDefault(Return(1.0F));
    ON_CALL(renderer, addSurface(_)).WillByDefault([this](engine::IWindow&) { return ++lastSurface; });
    ON_CALL(renderer, currentSurface()).WillByDefault([this] { return current; });
    ON_CALL(renderer, beginSurface(_, _, _)).WillByDefault([this](engine::SurfaceId id, engine::FramebufferSize, float) {
      current = id;
    });
    ON_CALL(renderer, drawBox(_)).WillByDefault([this](const engine::Box&) { ++boxes[current]; });
    ui.setWindowSystem(&system, &mainWindow);
  }

  void frame(std::vector<engine::InputEvent> events = {}, engine::PointerState pointer = {}) {
    ui.update(root, {.pointer = pointer, .events = events}, renderer);
  }
  static engine::InputEvent press(engine::Key key) {
    return engine::KeyEvent{.key = key, .action = engine::KeyAction::Press};
  }

  flecs::world world;
  engine::UiSystem ui{world};
  NiceMock<engine::testing_support::MockRenderer> renderer;
  NiceMock<engine::testing_support::MockWindow> mainWindow;
  FakeWindowSystem system;
  engine::SurfaceId lastSurface{0};
  engine::SurfaceId current{engine::kMainSurface};
  std::map<engine::SurfaceId, int> boxes;
  flecs::entity root = world.entity().set<engine::Transform2D>({});
};

TEST_F(NativeWindowTest, AnEntityGetsAWindowLaidOutAtItsSizeAndDrawnIntoItsOwnSurface) {
  const flecs::entity tool = engine::makeNativeWindow(world, {.title = "Tool", .size = {300, 200}});
  const flecs::entity button = engine::makeButton(tool, "Apply");
  EXPECT_CALL(renderer, addSurface(_)).Times(1);
  frame();
  ASSERT_EQ(system.made.size(), 1U);
  const engine::WindowConfig& config = system.made[0]->config;
  EXPECT_EQ(config.title, "Tool");
  EXPECT_EQ(config.width, 300);
  EXPECT_EQ(config.owner, &mainWindow);  // belongs to the main window
  EXPECT_EQ(ui.nativeWindow(tool), system.made[0]);
  // Its scene fills its window (logical size = framebuffer / scale), not the main window.
  EXPECT_EQ(tool.get<engine::WindowViewport>().size, glm::vec2(300, 200));
  EXPECT_EQ(tool.get<engine::LayoutRect>().size, glm::vec2(300, 200));
  EXPECT_EQ(root.get<engine::WindowViewport>().size, glm::vec2(800, 600));
  EXPECT_TRUE(button.has<engine::LayoutRect>());

  // Drawn into its own surface; the main window's draws stay in the main surface.
  engine::makeButton(engine::makeWindow(root), "Main");
  frame();
  boxes.clear();
  ui.draw(root, renderer);
  EXPECT_EQ(current, engine::kMainSurface);  // back to the main window afterwards
  EXPECT_GE(boxes[1], 2);                     // the tool window's background and button
  EXPECT_GE(boxes[engine::kMainSurface], 2);  // the main window and its button
}

TEST_F(NativeWindowTest, EachWindowTakesItsOwnPointerAndKeys) {
  const flecs::entity mainButton = engine::makeButton(engine::makeWindow(root), "Main");
  mainButton.add<engine::Focusable>();
  const flecs::entity tool = engine::makeNativeWindow(world, {.title = "Tool", .size = {300, 200}});
  const flecs::entity first = engine::makeButton(tool, "First").add<engine::Focusable>();
  const flecs::entity second = engine::makeButton(tool, "Second").add<engine::Focusable>();
  int mainClicks = 0;
  int toolClicks = 0;
  mainButton.observe<engine::Click>([&](engine::Click&) { ++mainClicks; });
  first.observe<engine::Click>([&](engine::Click&) { ++toolClicks; });
  frame();
  frame();
  FakeWindow& window = *system.made.at(0);

  // A click in the tool window at its first button (in the tool window's coordinates).
  const engine::LayoutRect& rect = first.get<engine::LayoutRect>();
  const glm::vec2 at = glm::vec2{first.get<engine::WorldTransform2D>().matrix * glm::vec3{rect.size * 0.5F, 1.0F}};
  window.pointerState = {.position = at, .primaryDown = true, .inside = true};
  frame();
  window.pointerState = {.position = at, .inside = true};
  frame();
  EXPECT_EQ(toolClicks, 1);
  EXPECT_EQ(mainClicks, 0);  // the same point in the main window was not clicked
  EXPECT_TRUE(first.has<engine::Focused>());

  // Tab in the tool window moves its focus; the main window's focus is its own.
  window.pointerState = {.position = at, .inside = true};
  window.events = {press(engine::Key::Tab)};
  frame();
  window.events.clear();
  EXPECT_TRUE(second.has<engine::Focused>());
  EXPECT_EQ(ui.focus(tool)->focused(), second);
  EXPECT_FALSE(ui.focus().focused().is_valid());
  frame({press(engine::Key::Tab)});  // Tab in the main window
  EXPECT_EQ(ui.focus().focused(), mainButton);
  EXPECT_TRUE(second.has<engine::Focused>());  // each window remembers its focus
}

TEST_F(NativeWindowTest, TheCloseButtonAsksAndDeletingTheEntityClosesTheWindow) {
  const flecs::entity tool = engine::makeNativeWindow(world, {.title = "Tool"});
  int asked = 0;
  tool.observe<engine::CloseRequested>([&](engine::CloseRequested& request) {
    EXPECT_EQ(request.reason, engine::CloseReason::WindowButton);
    ++asked;
  });
  frame();
  system.made.at(0)->closeRequested = true;
  frame();
  EXPECT_EQ(asked, 1);
  EXPECT_TRUE(tool.is_alive());  // nothing closes by itself
  EXPECT_FALSE(system.destroyed);

  EXPECT_CALL(renderer, removeSurface(1)).Times(1);
  tool.destruct();
  frame();
  EXPECT_TRUE(system.destroyed);
  EXPECT_EQ(ui.nativeWindow(tool), nullptr);
}

TEST_F(NativeWindowTest, TitleAndSizeFollowTheComponentAndAUserResizeReachesIt) {
  const flecs::entity tool = engine::makeNativeWindow(world, {.title = "Tool", .size = {300, 200}});
  frame();
  FakeWindow& window = *system.made.at(0);
  tool.ensure<engine::NativeWindow>().title = "Renamed";
  tool.ensure<engine::NativeWindow>().size = {320, 240};
  frame();
  EXPECT_EQ(window.config.title, "Renamed");
  EXPECT_EQ(window.size.width, 640);
  EXPECT_EQ(tool.get<engine::LayoutRect>().size, glm::vec2(320, 240));
  window.size = {800, 500};  // the user drags the window's edge
  frame();
  EXPECT_EQ(tool.get<engine::NativeWindow>().size, glm::vec2(400, 250));
  EXPECT_EQ(tool.get<engine::LayoutRect>().size, glm::vec2(400, 250));
}

TEST_F(NativeWindowTest, PopupsAreKeptInsideTheirOwnWindow) {
  // A dropdown near the bottom of a small tool window opens upward, although the main
  // window would have room below it.
  const flecs::entity tool = engine::makeNativeWindow(world, {.title = "Tool", .size = {300, 120}});
  world.entity().child_of(tool).set<engine::LayoutItem>({engine::SizeRule::grow(), engine::SizeRule::grow()});
  const flecs::entity dropdown =
      world.entity().child_of(tool).set<engine::Dropdown>({.options = {"One", "Two", "Three", "Four"}});
  frame();
  frame();
  dropdown.ensure<engine::Dropdown>().open = true;
  dropdown.modified<engine::Dropdown>();
  frame();
  frame();
  const flecs::entity popup = dropdown.get<engine::Dropdown>().popup;
  ASSERT_TRUE(popup.is_alive());
  EXPECT_EQ(popup.parent(), tool);  // in the tool window's scene
  const float top = popup.get<engine::Transform2D>().position.y;
  const float control = dropdown.get<engine::WorldTransform2D>().matrix[2].y;
  // Flipped: entirely above the control (not just pushed back into the window).
  EXPECT_LE(top + popup.get<engine::LayoutRect>().size.y, control + 0.5F);
  EXPECT_GE(top, 0.0F);
}

TEST_F(NativeWindowTest, AModalWindowBlocksTheOtherWindowsUntilItCloses) {
  const flecs::entity mainButton = engine::makeButton(engine::makeWindow(root), "Main").add<engine::Focusable>();
  int mainClicks = 0;
  mainButton.observe<engine::Click>([&](engine::Click&) { ++mainClicks; });
  frame();
  frame();
  const engine::LayoutRect& rect = mainButton.get<engine::LayoutRect>();
  const glm::vec2 at =
      glm::vec2{mainButton.get<engine::WorldTransform2D>().matrix * glm::vec3{rect.size * 0.5F, 1.0F}};
  const auto click = [&] {
    frame({}, {.position = at, .primaryDown = true, .inside = true});
    frame({}, {.position = at, .inside = true});
  };
  click();
  EXPECT_EQ(mainClicks, 1);

  const flecs::entity dialog = engine::makeNativeWindow(world, {.title = "Confirm", .size = {240, 120}});
  dialog.add<engine::Modal>();
  engine::makeButton(dialog, "OK").add<engine::Focusable>();
  frame();
  FakeWindow& window = *system.made.at(0);
  frame({}, {.position = at, .primaryDown = true, .inside = true});
  frame({}, {.position = at, .primaryDown = true, .inside = true});  // held: one press only
  frame({}, {.position = at, .inside = true});
  // The main window takes no clicks; the press brought the dialog forward (once).
  EXPECT_EQ(mainClicks, 1);
  EXPECT_FALSE(mainButton.has<engine::Hovered>());
  EXPECT_EQ(window.focused, 1);
  int keys = 0;
  mainButton.observe<engine::KeyInput>([&](engine::KeyInput&) { ++keys; });
  frame({press(engine::Key::Escape)});  // nor keys (the button has the main window's focus)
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
  engine::makeButton(engine::makeWindow(root), "Main");
  const flecs::entity tool = engine::makeNativeWindow(world, {.title = "Tool"});
  const flecs::entity apply = engine::makeButton(tool, "Apply").add<engine::Focusable>();
  int clicks = 0;
  apply.observe<engine::Click>([&](engine::Click&) { ++clicks; });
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
  toolAccess.actions.push_back({.action = engine::AccessAction::Click, .target = apply.id()});
  frame();
  EXPECT_EQ(clicks, 1);
}

TEST_F(NativeWindowTest, ATabTornOffItsBarGetsAWindowAndCanBeDraggedBack) {
  const flecs::entity mainWindowEntity = engine::makeWindow(root, {.width = engine::SizeRule::fixed(400)});
  const flecs::entity tabs = world.entity().child_of(mainWindowEntity).set<engine::Tabs>(
      {.labels = {"One", "Two", "Three"}, .detachable = true, .group = "docs"});
  for (const char* name : {"page one", "page two", "page three"}) {
    engine::makeLabel(tabs, name);
  }
  std::vector<engine::TabDetachRequested> detaches;
  std::vector<engine::TabMoveRequested> moves;
  flecs::entity detached;
  // One set of handlers on the original Tabs: requests of torn-off tabs come here too.
  tabs.observe<engine::TabDetachRequested>([&](engine::TabDetachRequested& r) {
    detaches.push_back(r);
    detached = engine::detachTab(r.tabs, r.index, r.screenPosition);
  });
  tabs.observe<engine::TabMoveRequested>([&](engine::TabMoveRequested& r) {
    moves.push_back(r);
    engine::moveTab(r.tabs, r.index, r.to, r.at);
  });
  frame();
  frame();
  const auto tabEntities = [&](flecs::entity owner) {
    std::vector<flecs::entity> found;
    owner.children([&](flecs::entity bar) {
      if (bar.has<engine::TabBar>()) {
        bar.children([&](flecs::entity tab) {
          if (tab.has<engine::Tab>()) {
            found.push_back(tab);
          }
        });
      }
    });
    return found;
  };
  const auto center = [](flecs::entity e) {
    return glm::vec2{e.get<engine::WorldTransform2D>().matrix * glm::vec3{e.get<engine::LayoutRect>().size * 0.5F, 1.0F}};
  };
  // Drag "Two" 150 px down, out of the bar (the tab itself stays on the bar's axis).
  const flecs::entity two = tabEntities(tabs).at(1);
  const glm::vec2 from = center(two);
  const glm::vec2 out = from + glm::vec2{0, 150};
  frame({}, {.position = from, .primaryDown = true, .inside = true});
  frame({}, {.position = from + glm::vec2{0, 20}, .primaryDown = true, .inside = true});
  frame({}, {.position = out, .primaryDown = true, .inside = true});
  frame({}, {.position = out, .primaryDown = true, .inside = true});
  EXPECT_TRUE(two.has<engine::TearingOff>());  // outlined while that far out
  frame({}, {.position = out, .inside = true});
  ASSERT_EQ(detaches.size(), 1U);
  EXPECT_EQ(detaches[0].index, 1);
  EXPECT_EQ(detaches[0].tabs, tabs);
  EXPECT_EQ(detaches[0].screenPosition, out);  // the main window maps 1:1 here
  EXPECT_EQ(tabs.get<engine::Tabs>().labels, (std::vector<std::string>{"One", "Three"}));
  ASSERT_TRUE(detached.is_valid());
  EXPECT_TRUE(detached.has<engine::DetachedTabsWindow>());
  EXPECT_EQ(detached.get<engine::NativeWindow>().title, "Two");
  frame();
  frame();
  ASSERT_EQ(system.made.size(), 1U);  // its own OS window
  flecs::entity copy;
  detached.children([&](flecs::entity c) {
    if (c.has<engine::Tabs>()) {
      copy = c;
    }
  });
  ASSERT_TRUE(copy.is_valid());
  EXPECT_EQ(copy.get<engine::Tabs>().labels, std::vector<std::string>{"Two"});
  bool pageMoved = false;
  copy.children([&](flecs::entity c) {
    pageMoved = pageMoved || (c.has<engine::TextVisual>() && c.get<engine::TextVisual>().text == "page two");
  });
  EXPECT_TRUE(pageMoved);

  // Drag it back from its window onto the main bar, after "One": the main window's
  // point, seen from the detached window (screen = its position + local).
  FakeWindow& window = *system.made[0];
  const flecs::entity lone = tabEntities(copy).at(0);
  const glm::vec2 grab = center(lone);
  const std::vector<flecs::entity> mainTabs = tabEntities(tabs);
  const glm::vec2 target = center(mainTabs[0]) + glm::vec2{mainTabs[0].get<engine::LayoutRect>().size.x * 0.4F, 0};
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
  EXPECT_EQ(tabs.get<engine::Tabs>().labels, (std::vector<std::string>{"One", "Two", "Three"}));
  EXPECT_EQ(tabs.get<engine::Tabs>().selected, 1);
  frame();
  EXPECT_FALSE(detached.is_alive());  // the emptied window closed
  frame();
  EXPECT_TRUE(system.destroyed);
}

TEST_F(NativeWindowTest, AWindowIsKeptAtLeastAsLargeAsItsContentNeeds) {
  const flecs::entity tool = engine::makeNativeWindow(world, {.title = "Tool", .size = {300, 50}});
  world.entity().child_of(tool).set<engine::LayoutItem>(
      {engine::SizeRule::fixed(120), engine::SizeRule::fixed(90)});
  frame();
  frame();
  FakeWindow& window = *system.made.at(0);
  const glm::vec2 needs{120 + 24, 90 + 24};  // the box and the window's default padding
  EXPECT_EQ(window.minimum, needs);  // the OS stops resizes below it
  EXPECT_EQ(tool.get<engine::NativeWindow>().size, glm::vec2(300, 114));  // grown where too small
  frame();
  EXPECT_EQ(window.size.height, 114 * 2);  // and the OS window with it (a 2x screen)
}

TEST_F(NativeWindowTest, ClosingTheWindowWithTheKeyboardFocusGivesItToTheMainWindow) {
  const flecs::entity behind = engine::makeNativeWindow(world, {.title = "Behind"});
  const flecs::entity front = engine::makeNativeWindow(world, {.title = "Front"});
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
  const flecs::entity tabs = world.entity().child_of(engine::makeWindow(root)).set<engine::Tabs>(
      {.labels = {"One", "Two", "Three"}, .detachable = true});
  for (const char* name : {"page one", "page two", "page three"}) {
    engine::makeLabel(tabs, name);
  }
  std::vector<std::pair<flecs::entity, int>> asked;
  bool agree = false;
  tabs.observe<engine::TabCloseRequested>([&](engine::TabCloseRequested& r) {
    asked.emplace_back(r.tabs, r.index);
    if (agree) {
      engine::closeTab(r.tabs, r.index);
    }
  });
  frame();
  const flecs::entity window = engine::detachTab(tabs, 1, {300, 200});
  flecs::entity copy;
  window.children([&](flecs::entity c) {
    if (c.has<engine::Tabs>()) {
      copy = c;
    }
  });
  ASSERT_TRUE(copy.is_valid());
  ASSERT_TRUE(engine::moveTab(tabs, 0, copy, 1));  // "Two", "One" in the torn-off window
  frame();
  frame();
  ASSERT_EQ(system.made.size(), 1U);

  // The app says no: everything stays.
  system.made[0]->closeRequested = true;
  frame();
  const std::vector<std::pair<flecs::entity, int>> lastFirst{{copy, 1}, {copy, 0}};
  EXPECT_EQ(asked, lastFirst);  // about the torn-off Tabs, at the Tabs they came from
  EXPECT_TRUE(window.is_alive());
  EXPECT_EQ(copy.get<engine::Tabs>().labels, (std::vector<std::string>{"Two", "One"}));

  // The app agrees: the tabs close, then the emptied window.
  asked.clear();
  agree = true;
  system.made[0]->closeRequested = true;
  frame();
  EXPECT_EQ(asked, lastFirst);
  EXPECT_EQ(tabs.get<engine::Tabs>().labels, std::vector<std::string>{"Three"});
  frame();
  EXPECT_FALSE(window.is_alive());
  frame();
  EXPECT_TRUE(system.destroyed);
}

TEST_F(NativeWindowTest, ATabCountsAsTornOffByItsDistanceFromTheTurnedBar) {
  const flecs::entity holder = engine::makeWindow(root, {.width = engine::SizeRule::fixed(300)});
  holder.ensure<engine::Transform2D>() = {.position = {300, 150}, .rotation = glm::quarter_pi<float>()};
  const flecs::entity tabs = world.entity().child_of(holder).set<engine::Tabs>(
      {.labels = {"One", "Two", "Three"}, .detachable = true});
  for (const char* name : {"page one", "page two", "page three"}) {
    engine::makeLabel(tabs, name);
  }
  frame();
  frame();
  flecs::entity bar;
  std::vector<flecs::entity> tabEntities;
  tabs.children([&](flecs::entity c) {
    if (c.has<engine::TabBar>()) {
      bar = c;
    }
  });
  bar.children([&](flecs::entity t) {
    if (t.has<engine::Tab>()) {
      tabEntities.push_back(t);
    }
  });
  const flecs::entity two = tabEntities.at(1);
  const glm::mat3 barWorld = bar.get<engine::WorldTransform2D>().matrix;
  const glm::vec2 barSize = bar.get<engine::LayoutRect>().size;
  const auto onBar = [&](glm::vec2 local) { return glm::vec2{barWorld * glm::vec3{local, 1.0F}}; };
  const glm::vec2 grab =
      glm::vec2{two.get<engine::WorldTransform2D>().matrix * glm::vec3{two.get<engine::LayoutRect>().size * 0.5F, 1.0F}};
  // 60 px from the bar's middle along its normal (out of its lower edge): inside the bar's upright
  // bounding box, but well past the 40 px.
  const glm::vec2 far = onBar({barSize.x * 0.5F, barSize.y + 60.0F});
  const engine::ClipRect bounds = engine::transformedBounds(barWorld, {0, 0}, barSize);
  EXPECT_TRUE(far.x > bounds.min.x && far.x < bounds.max.x && far.y > bounds.min.y && far.y < bounds.max.y);
  const glm::vec2 near = onBar({barSize.x * 0.5F, barSize.y + 20.0F});
  frame({}, {.position = grab, .primaryDown = true, .inside = true});
  frame({}, {.position = near, .primaryDown = true, .inside = true});
  frame({}, {.position = near, .primaryDown = true, .inside = true});
  EXPECT_FALSE(two.has<engine::TearingOff>());  // 20 px out
  frame({}, {.position = far, .primaryDown = true, .inside = true});
  frame({}, {.position = far, .primaryDown = true, .inside = true});
  EXPECT_TRUE(two.has<engine::TearingOff>());  // 60 px out
  frame({}, {.position = far, .inside = true});
}

TEST_F(NativeWindowTest, ADropMeetsATurnedBarInTheBarsOwnCoordinates) {
  const flecs::entity holder = engine::makeWindow(root, {.width = engine::SizeRule::fixed(300)});
  holder.ensure<engine::Transform2D>() = {.position = {500, 60}, .rotation = glm::half_pi<float>()};
  const flecs::entity tabs = world.entity().child_of(holder).set<engine::Tabs>(
      {.labels = {"One", "Two", "Three"}, .detachable = true, .group = "docs"});
  for (const char* name : {"page one", "page two", "page three"}) {
    engine::makeLabel(tabs, name);
  }
  int moves = 0;
  tabs.observe<engine::TabMoveRequested>([&](engine::TabMoveRequested& r) {
    ++moves;
    engine::moveTab(r.tabs, r.index, r.to, r.at);
  });
  const auto barOf = [](flecs::entity owner) {
    flecs::entity found;
    owner.children([&](flecs::entity c) {
      if (c.has<engine::TabBar>()) {
        found = c;
      }
    });
    return found;
  };
  const auto tabsOf = [](flecs::entity bar) {
    std::vector<flecs::entity> found;
    bar.children([&](flecs::entity tab) {
      if (tab.has<engine::Tab>()) {
        found.push_back(tab);
      }
    });
    return found;
  };
  const auto inWorld = [](flecs::entity e, glm::vec2 local) {
    return glm::vec2{e.get<engine::WorldTransform2D>().matrix * glm::vec3{local, 1.0F}};
  };
  // Drags the torn-off tab of the newest window to a point of the main window (1:1 screen).
  const auto dragBack = [&](glm::vec2 screen) {
    FakeWindow& window = *system.made.back();
    flecs::entity copy;
    world.each([&](flecs::entity e, const engine::TabsOrigin&) { copy = e; });
    const flecs::entity lone = tabsOf(barOf(copy)).at(0);
    const glm::vec2 grab = inWorld(lone, lone.get<engine::LayoutRect>().size * 0.5F);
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
  engine::detachTab(tabs, 2, {600, 400});  // "Three" into a window of its own
  frame();
  frame();

  // Turned a quarter: on screen the tabs run downwards. Between "One" and "Two" along the bar.
  {
    const flecs::entity bar = barOf(tabs);
    const std::vector<flecs::entity> two = tabsOf(bar);
    ASSERT_EQ(two.size(), 2U);
    const glm::vec2 one = inWorld(two[0], two[0].get<engine::LayoutRect>().size * 0.5F);
    const glm::vec2 second = inWorld(two[1], two[1].get<engine::LayoutRect>().size * 0.5F);
    EXPECT_NEAR(one.x, second.x, 0.5F);  // the same screen column
    dragBack((one + second) * 0.5F);
  }
  EXPECT_EQ(moves, 1);
  EXPECT_EQ(tabs.get<engine::Tabs>().labels, (std::vector<std::string>{"One", "Three", "Two"}));

  // Turned an eighth: the corner of the bar's upright bounding box is not on the bar.
  engine::detachTab(tabs, 1, {600, 400});
  holder.ensure<engine::Transform2D>().rotation = glm::quarter_pi<float>();
  frame();
  frame();
  {
    const flecs::entity bar = barOf(tabs);
    const glm::vec2 size = bar.get<engine::LayoutRect>().size;
    const glm::mat3& matrix = bar.get<engine::WorldTransform2D>().matrix;
    const engine::ClipRect bounds = engine::transformedBounds(matrix, glm::vec2{0.0F}, size);
    const glm::vec2 corner = bounds.min + glm::vec2{3.0F};
    const glm::vec2 local{glm::inverse(matrix) * glm::vec3{corner, 1.0F}};
    EXPECT_TRUE(local.x < 0.0F || local.y < 0.0F || local.x > size.x || local.y > size.y);
    dragBack(corner);
  }
  EXPECT_EQ(moves, 1);  // nothing dropped there
  EXPECT_EQ(tabs.get<engine::Tabs>().labels, (std::vector<std::string>{"One", "Two"}));
}

TEST(NativeWindowWithoutSystemTest, BecomesAWindowInsideTheMainOne) {
  // A browser page (or no window system): the same code shows the window in the canvas.
  flecs::world world;
  engine::UiSystem ui{world};
  NiceMock<engine::testing_support::MockRenderer> renderer;
  ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
  const flecs::entity root = world.entity().set<engine::Transform2D>({});
  const flecs::entity tool = engine::makeNativeWindow(world, {.title = "Tool", .size = {220, 120}});
  const flecs::entity apply = engine::makeButton(tool, "Apply");
  int asked = 0;
  tool.observe<engine::CloseRequested>([&](engine::CloseRequested& request) {
    EXPECT_EQ(request.reason, engine::CloseReason::WindowButton);
    ++asked;
  });
  EXPECT_CALL(renderer, addSurface(_)).Times(0);
  ui.update(root, {}, renderer);
  ui.update(root, {}, renderer);
  EXPECT_EQ(ui.nativeWindow(tool), nullptr);
  EXPECT_EQ(tool.parent(), root);  // part of the main window's scene
  ASSERT_TRUE(tool.has<engine::InCanvasWindow>());
  EXPECT_EQ(tool.get<engine::LayoutRect>().size.x, 220.0F);
  EXPECT_TRUE(apply.has<engine::LayoutRect>());
  const flecs::entity title = tool.get<engine::InCanvasWindow>().title;
  EXPECT_EQ(title.get<engine::TextVisual>().text, "Tool");
  tool.ensure<engine::NativeWindow>().title = "Renamed";
  ui.update(root, {}, renderer);
  EXPECT_EQ(title.get<engine::TextVisual>().text, "Renamed");

  // Its close button asks like an OS window's.
  flecs::entity close;
  title.parent().children([&](flecs::entity c) {
    if (c.has<engine::Button>()) {
      close = c;
    }
  });
  ASSERT_TRUE(close.is_valid());
  const glm::vec2 at =
      glm::vec2{close.get<engine::WorldTransform2D>().matrix * glm::vec3{close.get<engine::LayoutRect>().size * 0.5F, 1.0F}};
  ui.update(root, {.pointer = {.position = at, .primaryDown = true, .inside = true}}, renderer);
  ui.update(root, {.pointer = {.position = at, .inside = true}}, renderer);
  EXPECT_EQ(asked, 1);
  ui.draw(root, renderer);
}

TEST(NativeWindowWithoutSystemTest, OpensInFrontOfTheAppsWindowsOnHigherLayers) {
  // An OS window opens in front of the main window; its stand-in in the page must too, also
  // in front of app windows on a layer above 0 (the sandbox's Inspector opened behind its
  // Settings window in the browser, so a click on its Close button reached Settings).
  flecs::world world;
  engine::UiSystem ui{world};
  NiceMock<engine::testing_support::MockRenderer> renderer;
  ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
  const flecs::entity root = world.entity().set<engine::Transform2D>({});
  const flecs::entity settings = engine::makeWindow(root, {.width = engine::SizeRule::fixed(400), .layer = 3});
  engine::makeButton(settings, "Behind").ensure<engine::LayoutItem>().height = engine::SizeRule::fixed(400);
  ui.update(root, {}, renderer);
  const flecs::entity tool = engine::makeNativeWindow(world, {.title = "Tool", .size = {220, 120}});
  const flecs::entity apply = engine::makeButton(tool, "Apply");
  ui.update(root, {}, renderer);
  ui.update(root, {}, renderer);
  ASSERT_TRUE(tool.has<engine::InCanvasWindow>());
  const glm::vec2 at =
      glm::vec2{apply.get<engine::WorldTransform2D>().matrix * glm::vec3{apply.get<engine::LayoutRect>().size * 0.5F, 1.0F}};
  EXPECT_LT(at.x, 400.0F);  // over the Settings window
  EXPECT_EQ(engine::pick(root, at), apply);
}

TEST(NativeWindowWithoutSystemTest, ATornOffTabGetsAnInCanvasWindowThatClosesWhenEmpty) {
  flecs::world world;
  engine::UiSystem ui{world};
  NiceMock<engine::testing_support::MockRenderer> renderer;
  ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
  const flecs::entity root = world.entity().set<engine::Transform2D>({});
  const flecs::entity tabs = world.entity().child_of(engine::makeWindow(root)).set<engine::Tabs>(
      {.labels = {"One", "Two"}, .detachable = true});
  engine::makeLabel(tabs, "page one");
  engine::makeLabel(tabs, "page two");
  ui.update(root, {}, renderer);
  const flecs::entity window = engine::detachTab(tabs, 1, {300, 200});
  ui.update(root, {}, renderer);
  ui.update(root, {}, renderer);
  ASSERT_TRUE(window.has<engine::InCanvasWindow>());
  EXPECT_EQ(window.parent(), root);
  EXPECT_EQ(window.get<engine::Transform2D>().position, glm::vec2(270, 180));  // near the point
  flecs::entity copy;
  window.children([&](flecs::entity c) {
    if (c.has<engine::Tabs>()) {
      copy = c;
    }
  });
  ASSERT_TRUE(copy.is_valid());
  EXPECT_TRUE(engine::moveTab(copy, 0, tabs, 1));
  EXPECT_EQ(tabs.get<engine::Tabs>().labels, (std::vector<std::string>{"One", "Two"}));
  ui.update(root, {}, renderer);  // the emptied window closes after the events
  EXPECT_FALSE(window.is_alive());
}

TEST(NativeWindowWithoutSystemTest, TheCrossOfATornOffInCanvasWindowAsksToCloseItsTabs) {
  flecs::world world;
  engine::UiSystem ui{world};
  NiceMock<engine::testing_support::MockRenderer> renderer;
  ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
  const flecs::entity root = world.entity().set<engine::Transform2D>({});
  const flecs::entity tabs = world.entity().child_of(engine::makeWindow(root)).set<engine::Tabs>(
      {.labels = {"One", "Two"}, .detachable = true});
  engine::makeLabel(tabs, "page one");
  engine::makeLabel(tabs, "page two");
  tabs.observe<engine::TabCloseRequested>([](engine::TabCloseRequested& r) { engine::closeTab(r.tabs, r.index); });
  ui.update(root, {}, renderer);
  const flecs::entity window = engine::detachTab(tabs, 1, {300, 200});
  ui.update(root, {}, renderer);
  ui.update(root, {}, renderer);
  ASSERT_TRUE(window.has<engine::InCanvasWindow>());
  flecs::entity close;
  window.get<engine::InCanvasWindow>().title.parent().children([&](flecs::entity c) {
    if (c.has<engine::Button>()) {
      close = c;
    }
  });
  ASSERT_TRUE(close.is_valid());
  const glm::vec2 at =
      glm::vec2{close.get<engine::WorldTransform2D>().matrix * glm::vec3{close.get<engine::LayoutRect>().size * 0.5F, 1.0F}};
  ui.update(root, {.pointer = {.position = at, .primaryDown = true, .inside = true}}, renderer);
  ui.update(root, {.pointer = {.position = at, .inside = true}}, renderer);
  ui.update(root, {}, renderer);
  EXPECT_EQ(tabs.get<engine::Tabs>().labels, std::vector<std::string>{"One"});
  EXPECT_FALSE(window.is_alive());
}

}  // namespace
