// SPDX-License-Identifier: MPL-2.0
// Two flecs worlds, each with its own UiSystem, sharing one window system and one renderer
// (design note docs/design/dev-mode-and-templates.md, decision D3 and chunk 1: the
// Inspector lives in a world of its own). The application's world draws into the main
// window; the second world has an empty root and one NativeWindow, which gets an OS window
// and a surface of its own. Each world sees only its own windows' input, draws only into its
// own surfaces, keeps its own frame demands, and an application-modal dialog of one world
// does not block the other's windows.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cmath>
#include <map>
#include <utility>

#include "plum/ecs/components.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/settings/settings_store.hpp"
#include "ids.hpp"
#include "fake_windows.hpp"
#include "mocks.hpp"

namespace {

using namespace plum;
using testing_support::FakeWindow;
using testing_support::FakeWindowSystem;
using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;

// A pressable box (no text, so no fonts are needed).
flecs::entity pressable(flecs::entity parent, glm::vec4 color) {
  return spawn(parent, BoxVisual{.color = color}, LayoutItem{SizeRule::fixed(80), SizeRule::fixed(40)}, Interactive{});
}

// Where `entity`'s middle is in its window.
glm::vec2 middleOf(flecs::entity entity) {
  const LayoutRect& rect = entity.get<LayoutRect>();
  return glm::vec2{entity.get<WorldTransform2D>().matrix * glm::vec3{rect.size * 0.5F, 1.0F}};
}

class TwoWorldsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
    ON_CALL(renderer, contentScale()).WillByDefault(Return(1.0F));
    ON_CALL(renderer, addSurface(_)).WillByDefault([this](IWindow&) { return testing_support::next(lastSurface); });
    ON_CALL(renderer, currentSurface()).WillByDefault([this] { return current; });
    ON_CALL(renderer, beginSurface(_, _, _)).WillByDefault([this](SurfaceId id, FramebufferSize, float) {
      current = id;
    });
    ON_CALL(renderer, drawBox(_)).WillByDefault([this](const Box& box) { boxes[current].push_back(box.color); });
    // Both worlds share the window system and the main window (the owner of their windows).
    appUi.setWindowSystem(&system, &mainWindow);
    devUi.setWindowSystem(&system, &mainWindow);
  }

  // One frame of the application's loop: both worlds updated, then both drawn (the
  // second world's own root has no content and takes no main-window input).
  void frame(PointerState mainPointer = {}) {
    appUi.update(appRoot, {.pointer = std::move(mainPointer)}, renderer);
    devUi.update(devRoot, {}, renderer);
  }
  void draw() {
    boxes.clear();
    current = kMainSurface;
    appUi.draw(appRoot, renderer);
    devUi.draw(devRoot, renderer);
  }
  // A click: pressed in one frame, released in the next.
  void clickIn(FakeWindow& window, glm::vec2 at) {
    window.pointerState = {.position = at, .primaryDown = true, .inside = true};
    frame();
    window.pointerState = {.position = at, .inside = true};
    frame();
  }
  void clickInMain(glm::vec2 at) {
    frame({.position = at, .primaryDown = true, .inside = true});
    frame({.position = at, .inside = true});
  }

  NiceMock<testing_support::MockRenderer> renderer;
  NiceMock<testing_support::MockWindow> mainWindow;
  FakeWindowSystem system;
  SurfaceId lastSurface{0};
  SurfaceId current{kMainSurface};
  std::map<SurfaceId, std::vector<glm::vec4>> boxes;

  flecs::world appWorld;
  UiSystem appUi{appWorld};
  flecs::entity appRoot = appWorld.entity().set<Transform2D>({});

  flecs::world devWorld;
  UiSystem devUi{devWorld};
  flecs::entity devRoot = devWorld.entity().set<Transform2D>({});
};

constexpr glm::vec4 kAppColor{1, 0, 0, 1};
constexpr glm::vec4 kDevColor{0, 0, 1, 1};

TEST_F(TwoWorldsTest, TheSecondWorldsWindowGetsItsOwnSurfaceAndOnlyItsDraws) {
  const flecs::entity panel = makeWindow(appRoot);
  pressable(panel, kAppColor);
  const flecs::entity inspector = makeNativeWindow(devWorld, {.title = "Inspector", .size = {300, 200}});
  pressable(inspector, kDevColor);
  EXPECT_CALL(renderer, addSurface(_)).Times(1);  // the second world's window only
  frame();
  ASSERT_EQ(system.made.size(), 1U);
  EXPECT_EQ(system.made[0]->config.title, "Inspector");
  EXPECT_EQ(system.made[0]->config.owner, &mainWindow);  // belongs to the main window
  EXPECT_EQ(devUi.nativeWindow(inspector), system.made[0]);
  EXPECT_EQ(inspector.get<LayoutRect>().size, glm::vec2(300, 200));  // laid out at its window's size

  draw();
  EXPECT_EQ(current, kMainSurface);  // back to the main window after both worlds drew
  const std::vector<glm::vec4>& main = boxes[kMainSurface];
  const std::vector<glm::vec4>& dev = boxes[SurfaceId{1}];
  EXPECT_NE(std::ranges::find(main, kAppColor), main.end());
  EXPECT_EQ(std::ranges::find(main, kDevColor), main.end());  // nothing of the second world
  EXPECT_NE(std::ranges::find(dev, kDevColor), dev.end());
  EXPECT_EQ(std::ranges::find(dev, kAppColor), dev.end());  // nothing of the application

  // The window closes with its entity; the application's world goes on.
  EXPECT_CALL(renderer, removeSurface(SurfaceId{1})).Times(1);
  inspector.destruct();
  frame();
  EXPECT_TRUE(system.destroyed());
  draw();
  EXPECT_NE(std::ranges::find(boxes[kMainSurface], kAppColor), boxes[kMainSurface].end());
}

TEST_F(TwoWorldsTest, EachWorldTakesOnlyItsOwnWindowsInput) {
  const flecs::entity appButton = pressable(makeWindow(appRoot), kAppColor);
  const flecs::entity inspector = makeNativeWindow(devWorld, {.title = "Inspector", .size = {300, 200}});
  const flecs::entity devButton = pressable(inspector, kDevColor);
  int appClicks = 0;
  int devClicks = 0;
  appButton.observe<Click>([&](Click&) { ++appClicks; });
  devButton.observe<Click>([&](Click&) { ++devClicks; });
  frame();
  frame();
  FakeWindow& window = *system.made.at(0);

  clickIn(window, middleOf(devButton));
  EXPECT_EQ(devClicks, 1);
  EXPECT_EQ(appClicks, 0);

  window.pointerState = {};
  clickInMain(middleOf(appButton));
  EXPECT_EQ(appClicks, 1);
  EXPECT_EQ(devClicks, 1);
}

TEST_F(TwoWorldsTest, AnApplicationModalDialogDoesNotBlockTheOtherWorldsWindow) {
  // An application-modal dialog of the application's world...
  const flecs::entity dialog = makeNativeWindow(appWorld, {.title = "Dialog", .size = {200, 100}});
  dialog.add<Modal>();
  pressable(dialog, kAppColor);
  // ...and the Inspector of the second world, opened after it.
  const flecs::entity inspector = makeNativeWindow(devWorld, {.title = "Inspector", .size = {300, 200}});
  const flecs::entity devButton = pressable(inspector, kDevColor);
  int devClicks = 0;
  devButton.observe<Click>([&](Click&) { ++devClicks; });
  frame();
  frame();
  ASSERT_EQ(system.made.size(), 2U);
  FakeWindow& dialogWindow = *system.made[0];
  FakeWindow& inspectorWindow = *system.made[1];
  const int focusedBefore = dialogWindow.focused;

  clickIn(inspectorWindow, middleOf(devButton));
  EXPECT_EQ(devClicks, 1);  // the Inspector keeps working while the application waits
  EXPECT_EQ(dialogWindow.focused, focusedBefore);  // and the dialog is not brought forward
}

TEST_F(TwoWorldsTest, EachWorldKeepsItsOwnFrameDemands) {
  frame();
  (void)UiSystem::nextFrameIn(appWorld);
  (void)UiSystem::nextFrameIn(devWorld);
  requestFrame(devWorld, 0.25F);
  frame();
  EXPECT_TRUE(std::isinf(UiSystem::nextFrameIn(appWorld)));
  EXPECT_FLOAT_EQ(UiSystem::nextFrameIn(devWorld), 0.25F);
  // The loop asks for the earlier of the two: std::min(nextFrameIn(app), nextFrameIn(dev)).
}

TEST_F(TwoWorldsTest, BothWorldsKeepTheirViewStateInOneStoreUnderTheirOwnKeys) {
  SettingsStore store;
  appUi.setSettings(&store);
  devUi.setSettings(&store);
  const flecs::entity panel = makeWindow(appRoot, {.position = {20, 30}}).set<Persist>({"panel"});
  const flecs::entity inspector =
      makeNativeWindow(devWorld, {.title = "Inspector", .size = {300, 200}}).set<Persist>({"plum-dev/inspector"});
  frame();
  panel.ensure<Transform2D>().position = {300, 200};  // dragged
  inspector.ensure<NativeWindow>().size = {320, 240};  // resized
  frame();
  EXPECT_EQ(store.get<glm::vec2>("panel/position"), (glm::vec2{300, 200}));
  EXPECT_EQ(store.get<glm::vec2>("plum-dev/inspector/size"), (glm::vec2{320, 240}));
}

}  // namespace
