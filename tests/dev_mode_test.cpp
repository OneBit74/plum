// SPDX-License-Identifier: MPL-2.0
// Dev mode (plum/dev): the toggle key and setEnabled() open and close the Inspector, a native
// window of a world of its own; it keeps its place in the application's settings store,
// serves screen readers in its own window without touching the main window's tree, opens on
// the dev layer where there are no OS windows, and reads the application's world. Without
// PLUM_DEV_TOOLS the same calls compile and do nothing.
#include <gmock/gmock.h>
#include "plum/dev/dev_mode.hpp"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <numbers>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "plum/dev/inspector_parts.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/settings/settings_store.hpp"
#include "plum/text/font_face.hpp"
#include "plum/text/slug_font_data.hpp"
#include "dev_mode_fixture.hpp"
#include "entity_tree.hpp"
#include "handles.hpp"

namespace plum {
namespace {

#if PLUM_DEV_TOOLS

using ::testing::ElementsAre;
using ::testing::_;
using ::testing::Return;
using testing_support::DevModeTest;
using testing_support::FakeAccess;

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
  EXPECT_GT(boxes[plum::SurfaceId{1}], 0);             // drawn into its own surface
  EXPECT_EQ(boxes[kMainSurface], 0);  // nothing in the main window (the application has no boxes)

  // F12 in the Inspector's own window closes it too.
  EXPECT_CALL(renderer, removeSurface(plum::SurfaceId{1})).Times(1);
  system.made[0]->events = {press(Key::F12)};
  frame();
  EXPECT_FALSE(dev::isEnabled(ui));
  EXPECT_TRUE(system.destroyed());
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
  EXPECT_TRUE(system.destroyed());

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
      if (text.ends_with(" entities")) {
        return text;
      }
    }
    return std::string{};
  };
  const std::string before = countLine();
  EXPECT_FALSE(before.empty());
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
  EXPECT_NE(std::ranges::find(texts, dev::entityLabel(button)), texts.end());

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
  dev::inspectorWindow(ui).ensure<NativeWindow>().size = {420, 500};
  frame();
  EXPECT_EQ(store.get<glm::vec2>("plum-dev/inspector/size"), (glm::vec2{420, 500}));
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
  const flecs::entity free = button({0, 0});  // the Inspector (760x560) leaves the corner free
  int coveredClicks = 0;
  int freeClicks = 0;
  covered.observe<Click>([&](Click&) { ++coveredClicks; });
  free.observe<Click>([&](Click&) { ++freeClicks; });
  int appKeys = 0;
  root.observe<KeyInput>([&](KeyInput&) { ++appKeys; });
  dev::setEnabled(ui, true);
  frame();
  dev::setSelectMode(ui, false);  // the application gets its clicks (select mode: see below)
  frame();
  const flecs::entity window = dev::inspectorWindow(ui);
  ASSERT_TRUE(window.has<InCanvasWindow>());
  const auto click = [this](glm::vec2 at) {
    frame({}, {.position = at, .primaryDown = true, .inside = true});
    frame({}, {.position = at, .inside = true});
  };

  ASSERT_LT(60.0F, window.get<Transform2D>().position.y + window.get<LayoutRect>().size.y);
  click({120, 52});  // on the Inspector's title row, over the covered button
  EXPECT_EQ(coveredClicks, 0);
  EXPECT_FALSE(covered.has<Hovered>());
  frame({press(Key::A)}, {.position = {120, 52}, .inside = true});
  EXPECT_EQ(appKeys, 0);  // the keys went to the Inspector after the press on it

  click({20, 20});  // beside it
  EXPECT_EQ(freeClicks, 1);
  frame({press(Key::A)}, {.position = {20, 20}, .inside = true});
  EXPECT_EQ(appKeys, 1);  // back to the application

  // A drag by the Inspector's title moves it, released over an application button: that
  // button gets no click; a drag that began in the application keeps the pointer over the
  // Inspector.
  const glm::vec2 before = window.get<Transform2D>().position;
  const glm::vec2 grab = before + glm::vec2{60, 12};
  frame({}, {.position = grab, .primaryDown = true, .inside = true});
  frame({}, {.position = grab + glm::vec2{300, 200}, .primaryDown = true, .inside = true});
  frame({}, {.position = {20, 20}, .primaryDown = true, .inside = true});
  frame({}, {.position = {20, 20}, .inside = true});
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

TEST_F(DevModeTest, TheEntityTreeScrollsToAnEntitySelectedElsewhere) {
  // More entities than the tree shows at once; the last is selected from code (as a click
  // in select mode does): its row is made and scrolled into view.
  flecs::entity last;
  for (int i = 0; i < 200; ++i) {
    last = spawn(root, Transform2D{}, BoxVisual{.size = {10, 10}});
  }
  dev::setEnabled(ui, true);
  frame();
  dev::select(ui, last);
  frame();
  frame();
  frame();
  const flecs::entity tree = dev::entityTree(ui);
  const flecs::entity row = treeRow(tree, last.id());
  ASSERT_TRUE(row.is_valid());
  const flecs::entity scroll = tree.parent();
  ASSERT_TRUE(scroll.has<ScrollContainer>());
  // The list scrolls smoothly (and this test's clock stands still): where it is heading.
  const ScrollState& view = scroll.get<ScrollState>();
  const glm::mat3 toScroll = glm::inverse(scroll.get<WorldTransform2D>().matrix) * row.get<WorldTransform2D>().matrix;
  const float top = glm::vec2{toScroll * glm::vec3{0, 0, 1}}.y - (view.destination().y - view.offset.y);
  const float bottom = top + row.get<LayoutRect>().size.y;
  EXPECT_GT(view.destination().y, 0.0F);
  EXPECT_GE(top, -0.5F);
  EXPECT_LE(bottom, scroll.get<LayoutRect>().size.y + 0.5F);
}

TEST_F(DevModeTest, LongNamesInTheEntityTreeStayInTheirPane) {
  const auto font = std::make_shared<SlugFont>(FontFace{std::filesystem::path{PLUM_TEST_ASSETS_DIR "/fonts/Inter-Regular.ttf"}},
                                               U"an entity with very long name0123456789");
  ON_CALL(renderer, font(_)).WillByDefault(Return(font));
  const flecs::entity entity = spawn(root, Transform2D{});
  entity.set_name("an entity with a very long name an entity with a very long name an entity with a very long name");
  const flecs::entity shorter = spawn(root, Transform2D{});
  dev::setEnabled(ui, true);
  frame();
  dev::select(ui, entity);
  for (int i = 0; i < 4; ++i) {
    frame();
  }
  const flecs::entity tree = dev::entityTree(ui);
  const flecs::entity scroll = tree.parent();
  const auto spanIn = [](flecs::entity inner, flecs::entity outer) {
    const glm::mat3 to = glm::inverse(outer.get<WorldTransform2D>().matrix) * inner.get<WorldTransform2D>().matrix;
    const float left = glm::vec2{to * glm::vec3{0, 0, 1}}.x;
    return glm::vec2{left, left + inner.get<LayoutRect>().size.x};
  };
  // The scroll area (what clips the rows and holds the scrollbar) is as wide as its pane.
  const flecs::entity pane = scroll.parent();
  EXPECT_GE(spanIn(scroll, pane).x, -0.5F);
  EXPECT_LE(spanIn(scroll, pane).y, pane.get<LayoutRect>().size.x + 0.5F);
  flecs::entity split = pane;
  while (!split.has<SplitPane>() || split.get<SplitPane>().vertical) {
    split = split.parent();
  }
  EXPECT_LE(spanIn(scroll, split).y, split.get<LayoutRect>().size.x * 0.6F) << "not into the Details";
  // The rest of the name can be scrolled to; selecting the row does not do it.
  const ScrollState& view = scroll.get<ScrollState>();
  EXPECT_GT(view.maxOffset().x, 100.0F);
  EXPECT_EQ(view.destination().x, 0.0F);
  EXPECT_GE(treeRow(tree, shorter.id()).get<LayoutRect>().size.x, view.content.x - 0.5F)
      << "rows are as wide as the longest: their highlight and clicks too";
  // Scrolled sideways by the user, selecting another row leaves it there.
  scroll.ensure<ScrollState>().offset.x = 60.0F;
  frame();
  dev::select(ui, shorter);
  for (int i = 0; i < 3; ++i) {
    frame();
  }
  EXPECT_EQ(scroll.get<ScrollState>().destination().x, 60.0F);
}

// --- Select mode ---

TEST_F(DevModeTest, InSelectModeClicksSelectWhatIsDrawnAndRepeatedClicksStepUp) {
  const flecs::entity panel = spawn(root, Transform2D{.position = {100, 100}}, BoxVisual{.size = {200, 100}, .pivot = {0, 0}});
  const flecs::entity button =
      spawn(panel, Transform2D{.position = {20, 20}}, BoxVisual{.size = {60, 30}, .pivot = {0, 0}}, Interactive{});
  int clicks = 0;
  button.observe<Click>([&](Click&) { ++clicks; });
  dev::setEnabled(ui, true);
  frame();
  EXPECT_TRUE(dev::selectMode(ui));  // on when dev mode opens
  const auto click = [this](glm::vec2 at, KeyModifiers modifiers = {}) {
    frame({}, {.position = at, .primaryDown = true, .inside = true, .modifiers = modifiers});
    frame({}, {.position = at, .inside = true, .modifiers = modifiers});
  };

  click({130, 130});
  EXPECT_EQ(dev::selected(ui), button);
  EXPECT_EQ(clicks, 0);  // the application saw nothing
  EXPECT_FALSE(button.has<Hovered>());
  click({130, 130});  // the same place again: up to the parent, then the root, where it stays
  EXPECT_EQ(dev::selected(ui), panel);
  click({131, 129});
  EXPECT_EQ(dev::selected(ui), root);
  click({130, 130});
  EXPECT_EQ(dev::selected(ui), root);
  click({110, 180});  // elsewhere: what is drawn there
  EXPECT_EQ(dev::selected(ui), panel);

  // The entity under the pointer is outlined in the main window (the overlay's boxes are
  // drawn into its surface after the application's, next to the selection's handles).
  frame({}, {.position = {-50, -50}, .inside = false});
  EXPECT_FALSE(dev::hovered(ui).is_valid());
  const int selectionOnly = devBoxes[kMainSurface];
  frame({}, {.position = {130, 130}, .inside = true});
  EXPECT_EQ(dev::hovered(ui), button);
  EXPECT_GT(devBoxes[kMainSurface], selectionOnly);  // in front of everything the application draws

  // Ctrl+Shift+C (Cmd on a Mac) turns it off: the application gets its clicks again and
  // Alt+click selects (the application sees nothing of that press).
  const bool mac = hostShortcutStyle() == ShortcutStyle::Mac;
  frame({KeyEvent{.key = Key::C, .action = KeyAction::Press, .modifiers = {.shift = true, .control = !mac, .alt = false, .super = mac}}});
  EXPECT_FALSE(dev::selectMode(ui));
  EXPECT_FALSE(dev::hovered(ui).is_valid());
  click({130, 130});
  EXPECT_EQ(clicks, 1);
  EXPECT_EQ(dev::selected(ui), panel);
  click({140, 140}, {.alt = true});
  EXPECT_EQ(dev::selected(ui), button);
  EXPECT_EQ(clicks, 1);
}

TEST_F(DevModeTest, SelectModePicksTurnedEntitiesWhereTheyAreDrawn) {
  // An 80x20 bar turned 45 degrees, scaled by 2: a point inside its upright bounds but
  // beside the bar selects what lies behind it.
  const flecs::entity back = spawn(root, Transform2D{.position = {300, 300}}, BoxVisual{.size = {300, 300}});
  const flecs::entity bar = spawn(back, Transform2D{.rotation = std::numbers::pi_v<float> / 4.0F, .scale = {2, 2}},
                                  BoxVisual{.size = {80, 20}});
  dev::setEnabled(ui, true);
  frame();
  const auto click = [this](glm::vec2 at) {
    frame({}, {.position = at, .primaryDown = true, .inside = true});
    frame({}, {.position = at, .inside = true});
  };
  click({350, 350});  // along the bar's axis, 70 px out
  EXPECT_EQ(dev::selected(ui), bar);
  click({350, 250});  // inside its upright bounds, across the axis
  EXPECT_EQ(dev::selected(ui), back);
  frame({}, {.position = {350, 350}, .inside = true});
  EXPECT_EQ(dev::hovered(ui), bar);
}

TEST_F(DevModeTest, SelectModeWorksInTheApplicationsNativeWindows) {
  const flecs::entity tools = makeNativeWindow(world, {.title = "Tools", .size = {300, 200}});
  const flecs::entity box = spawn(tools, BoxVisual{}, LayoutItem{SizeRule::fixed(50), SizeRule::fixed(50)});
  int clicks = 0;
  box.add<Interactive>().observe<Click>([&](Click&) { ++clicks; });
  dev::setEnabled(ui, true);
  frame();
  frame();
  testing_support::FakeWindow* os = nullptr;
  for (testing_support::FakeWindow* made : system.made) {
    if (made->config.title == "Tools") {
      os = made;
    }
  }
  ASSERT_NE(os, nullptr);
  const glm::vec2 center{box.get<WorldTransform2D>().matrix * glm::vec3{25, 25, 1}};
  const SurfaceId toolsSurface = *ui.nativeSurface(tools);
  frame();
  EXPECT_EQ(devBoxes[toolsSurface], 0);
  os->pointerState = {.position = center, .primaryDown = true, .inside = true};
  frame();
  os->pointerState = {.position = center, .inside = true};
  frame();
  EXPECT_EQ(dev::selected(ui), box);
  EXPECT_EQ(clicks, 0);
  EXPECT_EQ(dev::hovered(ui), box);
  EXPECT_GT(devBoxes[toolsSurface], 0);  // outlined in its own window, on the dev layer
  EXPECT_EQ(devBoxes[kMainSurface], 0);
  // The selection's handles stay there when the pointer leaves, and they work there: the
  // right edge resizes the laid-out box.
  os->pointerState = {.position = {-10, -10}, .inside = false};
  frame();
  EXPECT_FALSE(dev::hovered(ui).is_valid());
  EXPECT_GT(devBoxes[toolsSurface], 0);
  const std::optional<glm::vec2> right = dev::handlePosition(ui, dev::Handle::Right);
  ASSERT_TRUE(right);
  for (const auto& [at, down] : {std::pair{*right, true}, std::pair{*right + glm::vec2{20, 0}, true},
                                 std::pair{*right + glm::vec2{20, 0}, false}}) {
    os->pointerState = {.position = at, .primaryDown = down, .inside = true};
    frame();
  }
  EXPECT_EQ(box.get<LayoutItem>().width, SizeRule::fixed(70));
  EXPECT_EQ(dev::selected(ui), box);
}

// The application closes a window that the Inspector points at, also in the middle of a drag.
TEST_F(DevModeTest, AnApplicationWindowMayCloseWhileTheInspectorPointsAtIt) {
  for (const bool dragging : {false, true}) {
    SCOPED_TRACE(dragging ? "dragging a handle" : "selected");
    const auto madeBefore = static_cast<std::ptrdiff_t>(system.made.size());  // the last round's window is gone
    const flecs::entity tools = makeNativeWindow(world, {.title = "Tools", .size = {300, 200}});
    const flecs::entity box = spawn(tools, BoxVisual{}, LayoutItem{SizeRule::fixed(50), SizeRule::fixed(50)});
    dev::setEnabled(ui, true);
    dev::setSelectMode(ui, true);
    dev::select(ui, box);
    frame();
    frame();
    testing_support::FakeWindow* os = nullptr;
    for (testing_support::FakeWindow* made : system.made | std::views::drop(madeBefore)) {
      os = made->config.title == "Tools" ? made : os;
    }
    ASSERT_NE(os, nullptr);
    const std::optional<glm::vec2> right = dev::handlePosition(ui, dev::Handle::Right);
    ASSERT_TRUE(right);
    os->pointerState = {.position = *right, .primaryDown = dragging, .inside = true};
    frame();
    os->pointerState.position += glm::vec2{20, 0};
    frame();
    EXPECT_EQ(box.get<LayoutItem>().width, SizeRule::fixed(dragging ? 70 : 50));
    tools.destruct();
    frame();
    frame({press(Key::Right), press(Key::Escape)});
    frame();
    EXPECT_FALSE(dev::selected(ui).is_valid() && dev::selected(ui).is_alive());
    EXPECT_FALSE(dev::hovered(ui).is_valid() && dev::hovered(ui).is_alive());
    EXPECT_TRUE(dev::isEnabled(ui));
    while (dev::undoStack(ui)->undo()) {
    }
    // The Inspector goes on with the rest.
    const flecs::entity other = spawn(root, BoxVisual{.size = {40, 40}});
    dev::select(ui, other);
    frame();
    EXPECT_EQ(dev::selected(ui), other);
    EXPECT_GT(devBoxes[kMainSurface], 0);
    other.destruct();
    frame();
  }
}

TEST_F(DevModeTest, EscapeAndArrowKeysAreTheInspectorsInNativeWindowsToo) {
  const flecs::entity tools = makeNativeWindow(world, {.title = "Tools", .size = {300, 200}});
  const flecs::entity box =
      spawn(tools, floatingAt({40, 30}), BoxVisual{.color = {1, 0, 0, 1}}, LayoutContainer{},
            LayoutItem{SizeRule::fixed(50), SizeRule::fixed(50)});
  std::vector<Key> seen;
  tools.observe<KeyInput>([&](KeyInput& input) { seen.push_back(input.event.key); });
  dev::setEnabled(ui, true);
  dev::select(ui, box);
  frame();
  frame();
  testing_support::FakeWindow* os = nullptr;
  for (testing_support::FakeWindow* made : system.made) {
    os = made->config.title == "Tools" ? made : os;
  }
  ASSERT_NE(os, nullptr);
  const auto keys = [&](std::vector<InputEvent> events) {
    os->events = std::move(events);
    frame();
    os->events.clear();
  };
  const std::optional<glm::vec2> right = dev::handlePosition(ui, dev::Handle::Right);
  ASSERT_TRUE(right);
  os->pointerState = {.position = *right, .primaryDown = true, .inside = true};
  frame();
  os->pointerState.position += glm::vec2{20, 0};
  frame();
  EXPECT_EQ(box.get<LayoutItem>().width, SizeRule::fixed(70));
  // The other keys of the same frame are still the application's.
  keys({press(Key::Escape), press(Key::A)});
  EXPECT_EQ(box.get<LayoutItem>().width, SizeRule::fixed(50));
  EXPECT_EQ(box.get<LayoutRect>().size, (glm::vec2{50, 50}));
  EXPECT_EQ(seen, (std::vector<Key>{Key::A}));
  os->pointerState.primaryDown = false;
  frame();
  EXPECT_FALSE(dev::undoStack(ui)->canUndo().get());

  keys({press(Key::Right), press(Key::B)});
  EXPECT_EQ(box.get<Transform2D>().position, (glm::vec2{41, 30}));
  EXPECT_EQ(seen, (std::vector<Key>{Key::A, Key::B}));
  // Outside a drag Escape, and outside select mode the arrow keys, are the application's.
  keys({press(Key::Escape)});
  dev::setSelectMode(ui, false);
  keys({press(Key::Right)});
  EXPECT_EQ(box.get<Transform2D>().position, (glm::vec2{41, 30}));
  EXPECT_EQ(seen, (std::vector<Key>{Key::A, Key::B, Key::Escape, Key::Right}));
}

TEST_F(DevModeTest, HandlesInANativeWindowGiveItsPointerTheirShape) {
  const flecs::entity tools = makeNativeWindow(world, {.title = "Tools", .size = {300, 200}});
  const flecs::entity box =
      spawn(tools, floatingAt({80, 60}), BoxVisual{.color = {1, 0, 0, 1}}, LayoutContainer{},
            LayoutItem{SizeRule::fixed(60), SizeRule::fixed(60)}, Interactive{}, PointerCursor{PointerShape::Hand});
  dev::setEnabled(ui, true);
  dev::select(ui, box);
  frame();
  frame();
  const auto made = std::ranges::find_if(system.made, [](const auto* window) { return window->config.title == "Tools"; });
  ASSERT_NE(made, system.made.end());
  testing_support::FakeWindow& os = **made;
  const auto shapeAt = [&](glm::vec2 at) {
    os.pointerState = {.position = at, .inside = true};
    frame();
    return os.pointerShape;
  };
  const glm::vec2 right = dev::handlePosition(ui, dev::Handle::Right).value();
  EXPECT_EQ(shapeAt(right), PointerShape::ResizeHorizontal);
  EXPECT_EQ(ui.pointerShape(), PointerShape::Arrow) << "the main window's is another";
  EXPECT_EQ(shapeAt({5, 5}), PointerShape::Arrow);
  dev::setSelectMode(ui, false);
  EXPECT_EQ(shapeAt(right), PointerShape::ResizeHorizontal);
  EXPECT_EQ(shapeAt({100, 80}), PointerShape::Hand);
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
  dev::setSelectMode(ui, true);
  EXPECT_FALSE(dev::selectMode(ui));
  EXPECT_FALSE(dev::hovered(ui).is_valid());
  EXPECT_FALSE(dev::renderView(ui).is_valid());
  EXPECT_FALSE(dev::renderViewTransform(ui).has_value());
  EXPECT_FALSE(dev::renderViewHovered(ui).is_valid());
  dev::selectAsset(ui, "fonts");
  EXPECT_EQ(dev::selectedAsset(ui), "");
  EXPECT_FALSE(dev::assetTree(ui).is_valid());
  EXPECT_FALSE(dev::assetPreview(ui).is_valid());
}

#endif

}  // namespace
}  // namespace plum
