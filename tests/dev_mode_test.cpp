// Dev mode (plum/dev): the toggle key and setEnabled() open and close the Inspector, a native
// window of a world of its own; it keeps its place in the application's settings store,
// serves screen readers in its own window without touching the main window's tree, opens on
// the dev layer where there are no OS windows, and reads the application's world. Without
// PLUM_DEV_TOOLS the same calls compile and do nothing.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "plum/dev/dev_mode.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/settings/settings_store.hpp"
#include "fake_windows.hpp"
#if PLUM_DEV_TOOLS
#include "entity_tree.hpp"
#endif
#include "mocks.hpp"

namespace {

using namespace plum;
using ::testing::_;
using ::testing::ElementsAre;
using ::testing::NiceMock;
using ::testing::Return;

#if PLUM_DEV_TOOLS

using testing_support::FakeAccess;
using testing_support::FakeWindowSystem;

class DevModeTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
    ON_CALL(renderer, contentScale()).WillByDefault(Return(1.0F));
    ON_CALL(renderer, addSurface(_)).WillByDefault([this](IWindow&) { return ++lastSurface; });
    ON_CALL(renderer, currentSurface()).WillByDefault([this] { return current; });
    ON_CALL(renderer, beginSurface(_, _, _)).WillByDefault([this](SurfaceId id, FramebufferSize, float) {
      current = id;
    });
    ON_CALL(renderer, drawBox(_)).WillByDefault([this](const Box&) { ++boxes[current]; });
    ui.setWindowSystem(&system, &mainWindow);
  }

  void frame(std::vector<InputEvent> events = {}, PointerState pointer = {}) {
    ui.update(root, {.pointer = pointer, .events = events}, renderer);
    boxes.clear();
    ui.draw(root, renderer);
  }
  static InputEvent press(Key key) { return KeyEvent{.key = key, .action = KeyAction::Press}; }

  // The text of the Inspector's labels.
  [[nodiscard]] std::vector<std::string> inspectorTexts() const {
    std::vector<std::string> found;
    const flecs::entity window = dev::inspectorWindow(ui);
    window.world().each([&](flecs::entity e, const TextVisual& text) {
      for (flecs::entity p = e; p.is_valid(); p = p.parent()) {
        if (p == window) {
          found.push_back(text.text);
          break;
        }
      }
    });
    return found;
  }

  NiceMock<testing_support::MockRenderer> renderer;
  NiceMock<testing_support::MockWindow> mainWindow;
  FakeWindowSystem system;
  SurfaceId lastSurface{0};
  SurfaceId current{kMainSurface};
  std::map<SurfaceId, int> boxes;  // drawn in the last frame, per surface
  flecs::world world;
  UiSystem ui{world};
  flecs::entity root = world.entity().set<Transform2D>({});
};

TEST_F(DevModeTest, TheToggleKeyOpensAndClosesTheInspectorInAWorldOfItsOwn) {
  EXPECT_TRUE(dev::kAvailable);
  dev::install(ui);
  frame();
  EXPECT_FALSE(dev::isEnabled(ui));
  EXPECT_TRUE(system.made.empty());  // off: no window, nothing runs

  frame({press(Key::F12)});
  EXPECT_TRUE(dev::isEnabled(ui));
  ASSERT_EQ(system.made.size(), 1U);
  EXPECT_EQ(system.made[0]->config.title, "Inspector");
  EXPECT_EQ(system.made[0]->config.owner, &mainWindow);
  const flecs::entity window = dev::inspectorWindow(ui);
  ASSERT_TRUE(window.is_alive());
  EXPECT_NE(window.world().c_ptr(), world.c_ptr());  // not in the application's world
  EXPECT_TRUE(world.lookup("plum-dev").id() == 0);
  EXPECT_GT(boxes[1], 0);             // drawn into its own surface
  EXPECT_EQ(boxes[kMainSurface], 0);  // nothing in the main window (the application has no boxes)

  // F12 in the Inspector's own window closes it too.
  EXPECT_CALL(renderer, removeSurface(1)).Times(1);
  system.made[0]->events = {press(Key::F12)};
  frame();
  EXPECT_FALSE(dev::isEnabled(ui));
  EXPECT_TRUE(system.destroyed);
  EXPECT_FALSE(dev::inspectorWindow(ui).is_valid());

  // And opens again (a new window in the same Inspector world).
  frame({press(Key::F12)});
  EXPECT_EQ(system.made.size(), 2U);
}

TEST_F(DevModeTest, SetEnabledAndTheWindowsCloseButton) {
  dev::setEnabled(ui, true);  // installs with the defaults
  frame();
  ASSERT_EQ(system.made.size(), 1U);
  system.made[0]->closeRequested = true;  // the user closes the window
  frame();
  EXPECT_FALSE(dev::isEnabled(ui));
  EXPECT_TRUE(system.destroyed);

  dev::setEnabled(ui, true);
  frame();
  EXPECT_EQ(system.made.size(), 2U);
  dev::setEnabled(ui, false);
  frame();
  EXPECT_FALSE(dev::inspectorWindow(ui).is_valid());
}

TEST_F(DevModeTest, AnotherToggleKeyOrNone) {
  dev::install(ui, {.toggleKey = Key::F9});
  frame({press(Key::F12)});
  EXPECT_FALSE(dev::isEnabled(ui));
  frame({press(Key::F9)});
  EXPECT_TRUE(dev::isEnabled(ui));
  dev::install(ui, {.toggleKey = Key::Unknown});  // a second install reconfigures
  frame({press(Key::F9)});
  EXPECT_TRUE(dev::isEnabled(ui));
}

TEST_F(DevModeTest, TheInspectorReadsTheApplicationsWorld) {
  dev::setEnabled(ui, true);
  frame();
  const auto countLine = [this] {
    for (const std::string& text : inspectorTexts()) {
      if (text.starts_with("Application: ")) {
        return text;
      }
    }
    return std::string{};
  };
  const std::string before = countLine();
  EXPECT_TRUE(before.ends_with(" scene entities")) << before;
  makeWindow(root);
  frame();
  EXPECT_NE(countLine(), before);
}

// The entity tree lists the application's root and native windows, follows the world after
// each application update, and keeps the selection in step with dev::select/selected.
TEST_F(DevModeTest, TheEntityTreeFollowsTheApplicationsWorldAndTheSelection) {
  const flecs::entity tools = makeNativeWindow(world, {.title = "Tools"});
  dev::setEnabled(ui, true);
  frame();
  const flecs::entity tree = dev::entityTree(ui);
  ASSERT_TRUE(tree.is_alive());
  EXPECT_NE(tree.world().c_ptr(), world.c_ptr());
  const auto keys = [&] {
    std::vector<std::uint64_t> out;
    for (const TreeItem& item : tree.get<TreeView>().items) {
      out.push_back(item.key);
    }
    return out;
  };
  EXPECT_THAT(keys(), ElementsAre(root.id(), tools.id()));

  // Selecting from code opens the ancestors and marks the row.
  const flecs::entity panel = makeWindow(root);
  const flecs::entity button = makeButton(panel, "Apply");
  dev::select(ui, button);
  frame();
  EXPECT_EQ(dev::selected(ui), button);
  EXPECT_THAT(keys(), ElementsAre(root.id(), panel.id(), button.id(), tools.id()));
  EXPECT_EQ(tree.get<TreeView>().selected, button.id());
  EXPECT_TRUE(treeRow(tree, button.id()).is_valid());
  const auto texts = inspectorTexts();
  EXPECT_NE(std::ranges::find(texts, "Selected: " + dev::entityLabel(button)), texts.end());

  // A widget part selected: its nearest listed ancestor's row is marked.
  dev::select(ui, button.get<Button>().label);
  frame();
  EXPECT_EQ(dev::selected(ui), button.get<Button>().label);
  EXPECT_EQ(tree.get<TreeView>().selected, button.id());

  // The user selects a row (the widget emits TreeSelectionChanged).
  tree.emit<TreeSelectionChanged>({panel.id()});
  EXPECT_EQ(dev::selected(ui), panel);

  // The application changes its world: the tree follows in the same frame.
  const flecs::entity status = makeLabel(panel, "Saved");
  frame();
  EXPECT_THAT(keys(), ElementsAre(root.id(), panel.id(), button.id(), status.id(), tools.id()));
  panel.destruct();
  frame();
  EXPECT_FALSE(dev::selected(ui).is_valid());
  EXPECT_THAT(keys(), ElementsAre(root.id(), tools.id()));
  EXPECT_FALSE(tree.get<TreeView>().selected.has_value());

  // Without dev mode the selection is kept and the tree is gone.
  dev::select(ui, tools);
  dev::setEnabled(ui, false);
  frame();
  EXPECT_FALSE(dev::entityTree(ui).is_valid());
  EXPECT_EQ(dev::selected(ui), tools);
}

// The application's components are described for the Inspector once dev mode first turns
// on; a world that never turns it on gets no descriptions.
TEST_F(DevModeTest, TurningDevModeOnDescribesTheApplicationsComponents) {
  frame();
  EXPECT_FALSE(componentRole(world.component<BoxVisual>()));
  dev::setEnabled(ui, true);
  frame();
  EXPECT_EQ(componentRole(world.component<BoxVisual>()), ComponentRole::Editable);
  EXPECT_FALSE(fieldsOf(world.component<BoxVisual>()).empty());
}

TEST_F(DevModeTest, TheInspectorKeepsItsPlaceUnderItsOwnKeys) {
  SettingsStore store;
  ui.setSettings(&store, "window/main");
  dev::setEnabled(ui, true);
  frame();
  dev::inspectorWindow(ui).ensure<NativeWindow>().size = {420, 300};
  frame();
  EXPECT_EQ(store.get<glm::vec2>("plum-dev/inspector/size"), (glm::vec2{420, 300}));
  dev::setEnabled(ui, false);
  frame();

  // Opened again (or in the next run): where it was.
  dev::setEnabled(ui, true);
  frame();
  EXPECT_EQ(system.made.back()->config.width, 420);
}

TEST_F(DevModeTest, ScreenReadersGetTheInspectorInItsWindowAndTheMainTreeStaysTheApplications) {
  FakeAccess access;
  ui.setAccessibility(&access);
  makeButton(makeWindow(root), "Apply");
  dev::setEnabled(ui, true);
  frame();
  frame();
  ASSERT_EQ(access.others.size(), 1U);
  EXPECT_EQ(access.others[0]->title, "Inspector");
  EXPECT_NE(std::ranges::find(access.others[0]->names, std::string{"Widget parts"}), access.others[0]->names.end());
  // The main window's tree is the application's: never replaced by the Inspector's world.
  EXPECT_NE(std::ranges::find(access.names, std::string{"Apply"}), access.names.end());
  EXPECT_EQ(std::ranges::find(access.names, std::string{"Widget parts"}), access.names.end());
}

TEST_F(DevModeTest, WithoutOsWindowsTheInspectorIsAWindowInThePageOnTheDevLayer) {
  ui.setWindowSystem(nullptr, &mainWindow);  // a browser: one canvas
  dev::setEnabled(ui, true);
  frame();
  const flecs::entity window = dev::inspectorWindow(ui);
  ASSERT_TRUE(window.is_alive());
  EXPECT_EQ(window.get<DrawOrder>().layer, dev::kDevLayer);
  EXPECT_GT(boxes[kMainSurface], 0);  // drawn into the main window
}

// Where the Inspector is a window inside the page, the two worlds share the main window's
// input: the Inspector takes the pointer over it and while a press on it is held, the keys
// after a press on it; the application gets the rest and nothing through the Inspector.
TEST_F(DevModeTest, AnInPageInspectorTakesThePointerOverItAndTheKeysAfterAPressOnIt) {
  ui.setWindowSystem(nullptr, &mainWindow);
  // An application button that the Inspector covers (it opens at 40, 40; 48 px tall here,
  // where text has no fonts), and one it does not.
  const auto button = [this](glm::vec2 at) {
    return spawn(root, Transform2D{.position = at}, BoxVisual{.size = {80, 40}, .pivot = {0, 0}}, Interactive{});
  };
  const flecs::entity covered = button({100, 50});
  const flecs::entity free = button({600, 450});
  int coveredClicks = 0;
  int freeClicks = 0;
  covered.observe<Click>([&](Click&) { ++coveredClicks; });
  free.observe<Click>([&](Click&) { ++freeClicks; });
  int appKeys = 0;
  root.observe<KeyInput>([&](KeyInput&) { ++appKeys; });
  dev::setEnabled(ui, true);
  frame();
  frame();
  const flecs::entity window = dev::inspectorWindow(ui);
  ASSERT_TRUE(window.has<InCanvasWindow>());
  const auto click = [this](glm::vec2 at) {
    frame({}, {.position = at, .primaryDown = true, .inside = true});
    frame({}, {.position = at, .inside = true});
  };

  ASSERT_LT(60.0F, window.get<Transform2D>().position.y + window.get<LayoutRect>().size.y);
  click({120, 60});  // on the Inspector, over the covered button
  EXPECT_EQ(coveredClicks, 0);
  EXPECT_FALSE(covered.has<Hovered>());
  frame({press(Key::A)}, {.position = {120, 60}, .inside = true});
  EXPECT_EQ(appKeys, 0);  // the keys went to the Inspector after the press on it

  click({620, 470});  // beside it
  EXPECT_EQ(freeClicks, 1);
  frame({press(Key::A)}, {.position = {620, 470}, .inside = true});
  EXPECT_EQ(appKeys, 1);  // back to the application

  // A drag by the Inspector's title moves it, released over an application button: that
  // button gets no click; a drag that began in the application keeps the pointer over the
  // Inspector.
  const glm::vec2 before = window.get<Transform2D>().position;
  const glm::vec2 grab = before + glm::vec2{60, 12};
  frame({}, {.position = grab, .primaryDown = true, .inside = true});
  frame({}, {.position = grab + glm::vec2{300, 200}, .primaryDown = true, .inside = true});
  frame({}, {.position = {620, 470}, .primaryDown = true, .inside = true});
  frame({}, {.position = {620, 470}, .inside = true});
  EXPECT_NE(window.get<Transform2D>().position, before);
  EXPECT_EQ(freeClicks, 1);

  // Its close button turns dev mode off; F12 works whichever world has the keys.
  dev::setEnabled(ui, true);
  frame();
  const flecs::entity close = window.get<InCanvasWindow>().close;
  const LayoutRect& rect = close.get<LayoutRect>();
  click(glm::vec2{close.get<WorldTransform2D>().matrix * glm::vec3{rect.size * 0.5F, 1.0F}});
  EXPECT_FALSE(dev::isEnabled(ui));
  frame();
  EXPECT_FALSE(dev::inspectorWindow(ui).is_valid());
  dev::setEnabled(ui, true);
  frame();
  frame();
  const flecs::entity again = dev::inspectorWindow(ui);
  click(again.get<Transform2D>().position + glm::vec2{60, 12});  // keys to the Inspector
  frame({press(Key::F12)});
  EXPECT_FALSE(dev::isEnabled(ui));
}

#else

// Without dev tools the calls compile and do nothing (UiSystem has no dev hook at all).
TEST(DevModeStubsTest, CompileAndDoNothing) {
  flecs::world world;
  UiSystem ui{world};
  EXPECT_FALSE(dev::kAvailable);
  dev::install(ui, {.toggleKey = Key::F9});
  dev::setEnabled(ui, true);
  EXPECT_FALSE(dev::isEnabled(ui));
  EXPECT_FALSE(dev::inspectorWindow(ui).is_valid());
  dev::select(ui, world.entity());
  EXPECT_FALSE(dev::selected(ui).is_valid());
  EXPECT_FALSE(dev::entityTree(ui).is_valid());
}

#endif

}  // namespace
