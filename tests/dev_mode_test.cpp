// Dev mode (plum/dev): the toggle key and setEnabled() open and close the Inspector, a native
// window of a world of its own; it keeps its place in the application's settings store,
// serves screen readers in its own window without touching the main window's tree, opens on
// the dev layer where there are no OS windows, and reads the application's world. Without
// PLUM_DEV_TOOLS the same calls compile and do nothing.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <utility>
#include <string>
#include <vector>

#include "plum/dev/dev_mode.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/settings/settings_store.hpp"
#include "plum/text/font_face.hpp"
#include "plum/text/slug_font_data.hpp"
#include "fake_windows.hpp"
#if PLUM_DEV_TOOLS
#include "entity_tree.hpp"
#include "handles.hpp"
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
    ON_CALL(renderer, drawBox(_)).WillByDefault([this](const Box& box) {
      ++boxes[current];
      if (box.layer == dev::kDevLayer) {
        ++devBoxes[current];
      }
      if (box.z >= 1.0e4F) {  // the render view's (kViewZ above its panel)
        ++viewBoxes[current];
      }
    });
    ui.setWindowSystem(&system, &mainWindow);
  }

  void frame(std::vector<InputEvent> events = {}, PointerState pointer = {}) {
    ui.update(root, {.pointer = pointer, .events = events}, renderer);
    boxes.clear();
    devBoxes.clear();
    viewBoxes.clear();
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
  std::map<SurfaceId, int> devBoxes;  // ... of them on the dev layer
  std::map<SurfaceId, int> viewBoxes;  // drawn by the render view, per surface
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
  const ScrollContainer& view = scroll.get<ScrollContainer>();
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
  while (!split.has<SplitPane>()) {
    split = split.parent();
  }
  EXPECT_LE(spanIn(scroll, split).y, split.get<LayoutRect>().size.x * 0.6F) << "not into the Details";
  // The rest of the name can be scrolled to; selecting the row does not do it.
  const ScrollContainer& view = scroll.get<ScrollContainer>();
  EXPECT_GT(view.maxOffset().x, 100.0F);
  EXPECT_EQ(view.destination().x, 0.0F);
  EXPECT_GE(treeRow(tree, shorter.id()).get<LayoutRect>().size.x, view.content.x - 0.5F)
      << "rows are as wide as the longest: their highlight and clicks too";
  // Scrolled sideways by the user, selecting another row leaves it there.
  scroll.ensure<ScrollContainer>().offset.x = 60.0F;
  frame();
  dev::select(ui, shorter);
  for (int i = 0; i < 3; ++i) {
    frame();
  }
  EXPECT_EQ(scroll.get<ScrollContainer>().destination().x, 60.0F);
}

// --- The detail panel ---

// In the Inspector's world: the first entity whose component C passes `match`.
template <typename C, typename F>
flecs::entity findInInspector(const UiSystem& ui, F match) {
  flecs::entity found;
  dev::inspectorWindow(ui).world().each([&](flecs::entity e, const C& c) {
    if (!found.is_valid() && match(c)) {
      found = e;
    }
  });
  return found;
}

// Something the user does in the Inspector: run during its next update, as input would be
// (the frame then lays out what it changed in the application).
void inInspector(const UiSystem& ui, std::function<void()> action) {
  afterEvents(dev::inspectorWindow(ui).world(), std::move(action));
}

TEST_F(DevModeTest, TheDetailPanelShowsTheSelectedEntitysComponents) {
  dev::setEnabled(ui, true);
  const flecs::entity column = spawn(root, LayoutContainer{.direction = LayoutDirection::Column, .gap = 4});
  const flecs::entity box = spawn(column, BoxVisual{.size = {40, 20}, .color = {1, 0, 0, 1}},
                                  LayoutItem{SizeRule::fixed(40), SizeRule::fixed(20)},
                                  InteractiveColors::fromBase({0.2F, 0.4F, 0.6F, 1.0F}));
  frame();
  EXPECT_FALSE(dev::detailEditor(ui, world.component<BoxVisual>(), "size.x").is_valid());  // nothing selected
  dev::select(ui, box);
  frame();

  // Numbers, a struct's members below its name, enums, colors; computed components read only.
  const flecs::entity sizeX = dev::detailEditor(ui, world.component<BoxVisual>(), "size.x");
  ASSERT_TRUE(sizeX.is_valid());
  EXPECT_EQ(sizeX.get<NumberField>().value, 40.0F);
  EXPECT_FALSE(sizeX.get<NumberField>().buttons);
  EXPECT_EQ(dev::detailEditor(ui, world.component<BoxVisual>(), "size.y").get<NumberField>().value, 20.0F);
  const flecs::entity kind = dev::detailEditor(ui, world.component<LayoutItem>(), "width.kind");
  ASSERT_TRUE(kind.is_valid());
  const Dropdown& kinds = kind.get<Dropdown>();
  ASSERT_GE(kinds.selected, 0);
  EXPECT_EQ(kinds.options[static_cast<std::size_t>(kinds.selected)], "Fixed");
  EXPECT_EQ(dev::detailEditor(ui, world.component<LayoutItem>(), "width.value").get<NumberField>().value, 40.0F);
  EXPECT_EQ(dev::detailEditor(ui, world.component<BoxVisual>(), "color").get<ColorPicker>().color,
            (glm::vec4{1, 0, 0, 1}));
  const flecs::entity rect = dev::detailEditor(ui, world.component<LayoutRect>(), "size");
  ASSERT_TRUE(rect.is_valid());
  EXPECT_EQ(rect.get<TextVisual>().text, "40, 20");  // computed: the numbers, read only
  // A world transform as the position, rotation and scale it places with.
  const glm::vec2 at{box.get<WorldTransform2D>().matrix[2]};
  EXPECT_EQ(dev::detailEditor(ui, world.component<WorldTransform2D>(), "position").get<TextVisual>().text,
            std::to_string(static_cast<int>(at.x)) + ", " + std::to_string(static_cast<int>(at.y)));
  EXPECT_EQ(dev::detailEditor(ui, world.component<WorldTransform2D>(), "rotation").get<TextVisual>().text, "0\u00b0");
  EXPECT_EQ(dev::detailEditor(ui, world.component<WorldTransform2D>(), "scale").get<TextVisual>().text, "1, 1");
  // Colors marked as such get a picker whatever their name.
  const flecs::entity hovered = dev::detailEditor(ui, world.component<InteractiveColors>(), "hovered");
  ASSERT_TRUE(hovered.has<ColorPicker>());
  EXPECT_EQ(hovered.get<ColorPicker>().color, box.get<InteractiveColors>().hovered);
  // Values the application changes follow.
  box.ensure<BoxVisual>().size.x = 55.0F;
  box.modified<BoxVisual>();
  frame();
  EXPECT_EQ(sizeX.get<NumberField>().value, 55.0F);

  // Another entity: its own sections (a removed component's editors go).
  dev::select(ui, column);
  frame();
  EXPECT_FALSE(dev::detailEditor(ui, world.component<BoxVisual>(), "size.x").is_valid());
  EXPECT_TRUE(dev::detailEditor(ui, world.component<LayoutContainer>(), "gap").is_valid());
  EXPECT_EQ(dev::detailEditor(ui, world.component<LayoutContainer>(), "direction").get<Dropdown>().selected, 1);

  // An entity reference reads as the entity's line from the tree.
  const flecs::entity button = makeButton(column, "Apply");
  dev::select(ui, button);
  frame();
  const flecs::entity label = dev::detailEditor(ui, world.component<Button>(), "label");
  ASSERT_TRUE(label.is_valid());
  EXPECT_EQ(label.get<TextVisual>().text, dev::entityLabel(button.get<Button>().label));
}

TEST_F(DevModeTest, AnEditChangesTheEntityAndItsLayoutInTheSameFrameAndUndoRestoresIt) {
  dev::setEnabled(ui, true);
  const flecs::entity column =
      spawn(root, LayoutContainer{.direction = LayoutDirection::Column, .gap = 4}, LayoutItem{SizeRule::fit(), SizeRule::fit()});
  const flecs::entity box = spawn(column, BoxVisual{}, LayoutItem{SizeRule::fixed(40), SizeRule::fixed(20)});
  dev::select(ui, box);
  frame();
  frame();
  ASSERT_EQ(column.get<LayoutRect>().size.x, 40.0F);
  const flecs::entity width = dev::detailEditor(ui, world.component<LayoutItem>(), "width.value");
  ASSERT_TRUE(width.is_valid());

  inInspector(ui, [width] {
    width.ensure<NumberField>().value = 70.0F;
    width.emit<ValueChanged>({70.0F});
  });
  frame();
  EXPECT_EQ(box.get<LayoutItem>().width.value, 70.0F);
  EXPECT_EQ(box.get<LayoutRect>().size.x, 70.0F);
  EXPECT_EQ(column.get<LayoutRect>().size.x, 70.0F);  // laid out before this frame's draw
  UndoStack& history = *dev::undoStack(ui);
  EXPECT_TRUE(history.canUndo().get());
  EXPECT_EQ(history.undoLabel().get(), "Change LayoutItem.width.value");

  // The Inspector's Undo button (its tooltip names the step), then the redo shortcut in
  // its window.
  frame();
  const flecs::entity undo = findInInspector<Tooltip>(ui, [](const Tooltip& t) { return t.text.starts_with("Undo "); });
  ASSERT_TRUE(undo.is_valid());
  inInspector(ui, [undo] { undo.emit<Click>({}); });
  frame();
  EXPECT_EQ(box.get<LayoutItem>().width.value, 40.0F);
  EXPECT_EQ(column.get<LayoutRect>().size.x, 40.0F);
  frame();
  EXPECT_EQ(width.get<NumberField>().value, 40.0F);  // the editor follows
  const bool mac = hostShortcutStyle() == ShortcutStyle::Mac;
  system.made[0]->events = {KeyEvent{.key = Key::Z,
                                     .action = KeyAction::Press,
                                     .modifiers = {.shift = true, .control = !mac, .alt = false, .super = mac}}};
  frame();
  system.made[0]->events = {};
  EXPECT_EQ(box.get<LayoutItem>().width.value, 70.0F);
  EXPECT_EQ(column.get<LayoutRect>().size.x, 70.0F);
}

TEST_F(DevModeTest, TheDetailPanelEditsTextEnumsSwitchesOptionalsColorsAndJson) {
  dev::setEnabled(ui, true);
  const flecs::entity row = spawn(root, LayoutContainer{.direction = LayoutDirection::Column});
  const flecs::entity label = spawn(row, TextVisual{.text = "Hi"});
  dev::select(ui, label);
  frame();
  // A string as it is typed.
  const flecs::entity text = dev::detailEditor(ui, world.component<TextVisual>(), "text");
  ASSERT_TRUE(text.is_valid());
  EXPECT_EQ(text.get<TextField>().text(), "Hi");
  inInspector(ui, [text] {
    text.ensure<TextField>().editor.setText("Hello \"you\"");
    text.emit<TextChanged>();
  });
  frame();
  EXPECT_EQ(label.get<TextVisual>().text, "Hello \"you\"");
  // A bool and an enum.
  const flecs::entity wrap = dev::detailEditor(ui, world.component<TextVisual>(), "wrap");
  inInspector(ui, [wrap] { wrap.emit<Toggled>({true}); });
  frame();
  EXPECT_TRUE(label.get<TextVisual>().wrap);
  const flecs::entity align = dev::detailEditor(ui, world.component<TextVisual>(), "align");
  const auto& options = align.get<Dropdown>().options;
  const int center = static_cast<int>(std::ranges::find(options, std::string{"Center"}) - options.begin());
  inInspector(ui, [align, center] { align.emit<SelectionChanged>({center}); });
  frame();
  EXPECT_EQ(label.get<TextVisual>().align, TextAlign::Center);

  // An optional color: unset, set by its checkbox, then picked.
  const flecs::entity field = spawn(row, TextField{}, LayoutItem{SizeRule::fixed(100), SizeRule::fit()});
  dev::select(ui, field);
  frame();
  const flecs::entity has = dev::detailEditor(ui, world.component<TextField>(), "color?");
  ASSERT_TRUE(has.is_valid());
  EXPECT_FALSE(has.get<Checkbox>().checked);
  inInspector(ui, [has] { has.emit<Toggled>({true}); });
  frame();
  ASSERT_TRUE(field.get<TextField>().color.has_value());
  frame();
  EXPECT_TRUE(has.get<Checkbox>().checked);
  const flecs::entity picker = dev::detailEditor(ui, world.component<TextField>(), "color");
  ASSERT_TRUE(picker.has<ColorPicker>());
  inInspector(ui, [picker] { picker.emit<ColorChanged>({{0.0F, 0.5F, 1.0F, 1.0F}}); });
  frame();
  EXPECT_EQ(field.get<TextField>().color, (glm::vec4{0.0F, 0.5F, 1.0F, 1.0F}));
  const flecs::entity tabs = spawn(row, Tabs{.labels = {"A"}});
  dev::select(ui, tabs);
  frame();
  // A list as JSON, applied by Enter; text that is not JSON goes back.
  const flecs::entity labels = dev::detailEditor(ui, world.component<Tabs>(), "labels");
  ASSERT_TRUE(labels.has<TextField>());
  EXPECT_EQ(labels.get<TextField>().text(), R"(["A"])");
  inInspector(ui, [labels] {
    labels.ensure<TextField>().editor.setText(R"(["A", "B"])");
    labels.emit<TextSubmitted>();
  });
  frame();
  EXPECT_THAT(tabs.get<Tabs>().labels, ElementsAre("A", "B"));
  inInspector(ui, [labels] {
    labels.ensure<TextField>().editor.setText("[oops");
    labels.emit<TextSubmitted>();
  });
  frame();
  frame();
  EXPECT_THAT(tabs.get<Tabs>().labels, ElementsAre("A", "B"));
  EXPECT_EQ(labels.get<TextField>().text(), R"(["A", "B"])");
}

TEST_F(DevModeTest, TheDetailPanelAddsAndRemovesComponentsAsUndoSteps) {
  dev::setEnabled(ui, true);
  const flecs::entity box = spawn(root, Transform2D{.position = {10, 10}}, BoxVisual{.size = {30, 30}, .color = {0, 1, 0, 1}});
  dev::select(ui, box);
  frame();
  UndoStack& history = *dev::undoStack(ui);

  const flecs::entity remove =
      findInInspector<Tooltip>(ui, [](const Tooltip& t) { return t.text == "Remove BoxVisual"; });
  ASSERT_TRUE(remove.is_valid());
  inInspector(ui, [remove] { remove.emit<Click>({}); });
  frame();
  EXPECT_FALSE(box.has<BoxVisual>());
  EXPECT_EQ(history.undoLabel().get(), "Remove BoxVisual");
  frame();
  EXPECT_FALSE(dev::detailEditor(ui, world.component<BoxVisual>(), "size.x").is_valid());
  history.undo();  // back with its values
  frame();
  ASSERT_TRUE(box.has<BoxVisual>());
  EXPECT_EQ(box.get<BoxVisual>().size, (glm::vec2{30, 30}));
  EXPECT_EQ(box.get<BoxVisual>().color, (glm::vec4{0, 1, 0, 1}));
  EXPECT_TRUE(dev::detailEditor(ui, world.component<BoxVisual>(), "size.x").is_valid());

  // Added from the list of described components the entity lacks.
  const flecs::entity add =
      findInInspector<Dropdown>(ui, [](const Dropdown& d) { return d.placeholder == "Add component"; });
  ASSERT_TRUE(add.is_valid());
  const auto& options = add.get<Dropdown>().options;
  EXPECT_EQ(std::ranges::find(options, std::string{"BoxVisual"}), options.end());  // has it
  const auto tooltip = std::ranges::find(options, std::string{"Tooltip"});
  ASSERT_NE(tooltip, options.end());
  const int index = static_cast<int>(tooltip - options.begin());
  inInspector(ui, [add, index] { add.emit<SelectionChanged>({index}); });
  frame();
  EXPECT_TRUE(box.has<Tooltip>());
  EXPECT_EQ(history.undoLabel().get(), "Add Tooltip");
  frame();
  EXPECT_TRUE(dev::detailEditor(ui, world.component<Tooltip>(), "text").is_valid());
  history.undo();
  frame();
  EXPECT_FALSE(box.has<Tooltip>());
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

// The selection's handles (design note, part H; D10). The pointer goes down at `from`, moves
// to `to` in two steps and comes up there.
class HandleTest : public DevModeTest {
 protected:
  void drag(glm::vec2 from, glm::vec2 to, KeyModifiers modifiers = {}) {
    frame({}, {.position = from, .primaryDown = true, .inside = true, .modifiers = modifiers});
    frame({}, {.position = glm::mix(from, to, 0.5F), .primaryDown = true, .inside = true, .modifiers = modifiers});
    frame({}, {.position = to, .primaryDown = true, .inside = true, .modifiers = modifiers});
    frame({}, {.position = to, .inside = true, .modifiers = modifiers});
  }
  void click(glm::vec2 at) {
    frame({}, {.position = at, .primaryDown = true, .inside = true});
    frame({}, {.position = at, .inside = true});
  }
  glm::vec2 handle(dev::Handle which) {
    const std::optional<glm::vec2> at = dev::handlePosition(ui, which);
    EXPECT_TRUE(at.has_value());
    return at.value_or(glm::vec2{-1000.0F});
  }
  void selectAndShow(flecs::entity e) {
    dev::setEnabled(ui, true);
    dev::select(ui, e);
    frame();
    frame();
  }
  static glm::vec2 turned(glm::vec2 v, float angle) {
    return {(std::cos(angle) * v.x) - (std::sin(angle) * v.y), (std::sin(angle) * v.x) + (std::cos(angle) * v.y)};
  }
  static constexpr float kPi = std::numbers::pi_v<float>;
};

TEST_F(HandleTest, TheAreaMovesAFreeEntityInATurnedScaledParentAsOneUndoStep) {
  // The parent is turned a quarter clockwise and doubled: 40 px down on screen are 20 units
  // along its x axis.
  const flecs::entity parent = spawn(root, Transform2D{.position = {400, 300}, .rotation = kPi / 2.0F, .scale = {2, 2}});
  const flecs::entity box = spawn(parent, Transform2D{.position = {10, 0}}, BoxVisual{.size = {40, 20}}, Interactive{});
  int clicks = 0;
  box.observe<Click>([&](Click&) { ++clicks; });
  selectAndShow(box);
  EXPECT_FALSE(dev::handlePosition(ui, dev::Handle::None));
  const glm::vec2 center = handle(dev::Handle::Move);
  EXPECT_NEAR(glm::distance(center, glm::vec2{400, 320}), 0.0F, 1.0e-3F);
  EXPECT_EQ(handle(dev::Handle::Pivot), center);  // a free entity's pivot starts at its center
  const glm::vec2 grip = center + glm::vec2{0, 20};  // beside the pivot
  drag(grip, grip + glm::vec2{0, 40});
  EXPECT_NEAR(box.get<Transform2D>().position.x, 30.0F, 1.0e-3F);
  EXPECT_NEAR(box.get<Transform2D>().position.y, 0.0F, 1.0e-3F);
  EXPECT_EQ(dev::selected(ui), box);  // the handles never change the selection
  EXPECT_EQ(clicks, 0);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Move Box");
  // The outline follows: the area is where the box went.
  EXPECT_NEAR(glm::distance(handle(dev::Handle::Move), glm::vec2{400, 360}), 0.0F, 1.0e-3F);
  dev::undoStack(ui)->undo();
  EXPECT_NEAR(box.get<Transform2D>().position.x, 10.0F, 1.0e-3F);
  EXPECT_FALSE(dev::undoStack(ui)->canUndo().get());

  // A press on the area that does not move is a click: the first selects what is there,
  // the same place again the parent (D6).
  frame();
  click(grip);
  EXPECT_EQ(dev::selected(ui), box);
  EXPECT_EQ(box.get<Transform2D>().position, (glm::vec2{10, 0}));
  click(grip);
  EXPECT_EQ(dev::selected(ui), parent);
  EXPECT_EQ(clicks, 0);
}

TEST_F(HandleTest, TheRoundHandleTurnsAboutTheOriginAndShiftSnaps) {
  const flecs::entity parent = spawn(root, Transform2D{.position = {300, 300}, .rotation = 0.4F, .scale = {1.5F, 1.5F}});
  const flecs::entity box = spawn(parent, Transform2D{.position = {20, 10}, .rotation = 0.1F}, BoxVisual{.size = {60, 40}});
  selectAndShow(box);
  const glm::vec2 pivot{box.get<WorldTransform2D>().matrix * glm::vec3{0, 0, 1}};
  const glm::vec2 start = handle(dev::Handle::Rotate);
  // Round a quarter and a half, through a point past the half-turn line: followed
  // continuously, no jump at +-180 degrees.
  const glm::vec2 arm = start - pivot;
  frame({}, {.position = start, .primaryDown = true, .inside = true});
  for (const float angle : {kPi * 0.5F, kPi * 0.95F, kPi * 1.25F}) {
    frame({}, {.position = pivot + turned(arm, angle), .primaryDown = true, .inside = true});
  }
  frame({}, {.position = pivot + turned(arm, kPi * 1.25F), .inside = true});
  EXPECT_NEAR(box.get<Transform2D>().rotation, 0.1F + (kPi * 1.25F), 1.0e-3F);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Turn Box");
  EXPECT_EQ(box.get<Transform2D>().position, (glm::vec2{20, 10}));  // about its origin
  // Shift: in steps of 15 degrees (0.1 + 50 degrees comes to 60).
  frame();
  const glm::vec2 again = handle(dev::Handle::Rotate);
  const glm::vec2 pivotNow{box.get<WorldTransform2D>().matrix * glm::vec3{0, 0, 1}};
  drag(again, pivotNow + turned(again - pivotNow, 50.0F * kPi / 180.0F), {.shift = true});
  const float degrees = box.get<Transform2D>().rotation * 180.0F / kPi;
  EXPECT_NEAR(std::remainder(degrees, 15.0F), 0.0F, 1.0e-3F) << degrees;
}

TEST_F(HandleTest, ACornerScalesATurnedEntityAndItsOppositeCornerStays) {
  const flecs::entity parent = spawn(root, Transform2D{.position = {300, 250}, .rotation = 0.5F, .scale = {1.5F, 1.5F}});
  const flecs::entity box = spawn(parent, Transform2D{.position = {30, 20}, .rotation = 0.3F}, BoxVisual{.size = {60, 40}});
  selectAndShow(box);
  const glm::vec2 anchor = handle(dev::Handle::TopLeft);
  const glm::vec2 corner = handle(dev::Handle::BottomRight);
  drag(corner, anchor + ((corner - anchor) * 2.0F));
  EXPECT_NEAR(box.get<Transform2D>().scale.x, 2.0F, 1.0e-3F);
  EXPECT_NEAR(box.get<Transform2D>().scale.y, 2.0F, 1.0e-3F);
  EXPECT_NEAR(box.get<Transform2D>().rotation, 0.3F, 1.0e-6F);
  frame();
  EXPECT_NEAR(glm::distance(handle(dev::Handle::TopLeft), anchor), 0.0F, 1.0e-2F);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Scale Box");

  // An edge scales one axis; the handles stay as large on screen.
  const glm::vec2 top = handle(dev::Handle::Top);
  const glm::vec2 bottom = handle(dev::Handle::Bottom);
  drag(top, top + ((top - bottom) * 0.5F));
  EXPECT_NEAR(box.get<Transform2D>().scale.x, 2.0F, 1.0e-3F);
  EXPECT_NEAR(box.get<Transform2D>().scale.y, 3.0F, 1.0e-3F);
  frame();
  EXPECT_NEAR(glm::distance(handle(dev::Handle::Bottom), bottom), 0.0F, 1.0e-2F);
}

TEST_F(HandleTest, ALaidOutEntityResizesThroughItsLayoutItemAndDoesNotMove) {
  const flecs::entity row = spawn(root, Transform2D{.position = {100, 100}},
                                  LayoutContainer{.direction = LayoutDirection::Row, .gap = 10});
  const flecs::entity box = spawn(row, BoxVisual{}, LayoutItem{SizeRule::fixed(60), SizeRule::fixed(30)});
  const flecs::entity next = spawn(row, BoxVisual{}, LayoutItem{SizeRule::fixed(20), SizeRule::fixed(20)});
  selectAndShow(box);
  EXPECT_FALSE(dev::handlePosition(ui, dev::Handle::Move));  // layout places it (D10)
  EXPECT_TRUE(dev::handlePosition(ui, dev::Handle::Rotate));

  drag(handle(dev::Handle::Right), handle(dev::Handle::Right) + glm::vec2{25, 0});
  EXPECT_EQ(box.get<LayoutItem>().width, SizeRule::fixed(85));
  EXPECT_EQ(box.get<LayoutItem>().height, SizeRule::fixed(30));
  EXPECT_EQ(box.get<LayoutRect>().size, (glm::vec2{85, 30}));
  EXPECT_EQ(next.get<Transform2D>().position.x, 95.0F);  // the row laid out again
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Resize Box");
  dev::undoStack(ui)->undo();
  frame();
  EXPECT_EQ(box.get<LayoutItem>().width, SizeRule::fixed(60));
  EXPECT_EQ(box.get<LayoutRect>().size.x, 60.0F);

  // A press inside it selects (here: steps up to the row), it never moves it.
  const glm::vec2 inside{130, 115};
  click(inside);
  click(inside);
  EXPECT_EQ(dev::selected(ui), row);
  EXPECT_EQ(box.get<Transform2D>().position, (glm::vec2{0, 0}));

  // Alt swaps resizing for scaling.
  dev::select(ui, box);
  frame();
  frame();
  const glm::vec2 anchor = handle(dev::Handle::TopLeft);
  drag(handle(dev::Handle::BottomRight), anchor + ((handle(dev::Handle::BottomRight) - anchor) * 1.5F), {.alt = true});
  EXPECT_NEAR(box.get<Transform2D>().scale.x, 1.5F, 1.0e-3F);
  EXPECT_EQ(box.get<LayoutItem>().width, SizeRule::fixed(60));
}

TEST_F(HandleTest, AFreePanelWithALayoutSizeResizesAndKeepsItsOppositeEdge) {
  const flecs::entity panel = spawn(root, Transform2D{.position = {100, 100}}, BoxVisual{},
                                    LayoutContainer{}, LayoutItem{SizeRule::fixed(200), SizeRule::fixed(100)});
  selectAndShow(panel);
  EXPECT_TRUE(dev::handlePosition(ui, dev::Handle::Move));  // no layout places it
  const glm::vec2 right = handle(dev::Handle::Right);
  drag(handle(dev::Handle::Left), handle(dev::Handle::Left) - glm::vec2{30, 0});
  EXPECT_EQ(panel.get<LayoutItem>().width, SizeRule::fixed(230));
  EXPECT_EQ(panel.get<Transform2D>().scale, (glm::vec2{1, 1}));  // resized, not scaled
  EXPECT_NEAR(panel.get<Transform2D>().position.x, 70.0F, 1.0e-3F);
  frame();
  EXPECT_NEAR(glm::distance(handle(dev::Handle::Right), right), 0.0F, 1.0e-3F);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Resize Column");
  dev::undoStack(ui)->undo();  // one step: the size and the position
  EXPECT_EQ(panel.get<LayoutItem>().width, SizeRule::fixed(200));
  EXPECT_NEAR(panel.get<Transform2D>().position.x, 100.0F, 1.0e-3F);
  // Alt scales it.
  frame();
  const glm::vec2 corner = handle(dev::Handle::BottomRight);
  drag(corner, corner + glm::vec2{100, 50}, {.alt = true});
  EXPECT_NEAR(panel.get<Transform2D>().scale.x, 1.5F, 1.0e-3F);
  EXPECT_EQ(panel.get<LayoutItem>().width, SizeRule::fixed(200));
}

TEST_F(HandleTest, ResizingKeepsTheKindOfEachRule) {
  const flecs::entity column =
      spawn(root, Transform2D{.position = {100, 100}}, LayoutContainer{}, LayoutItem{SizeRule::fixed(400), SizeRule::fixed(300)});
  const flecs::entity percent = spawn(column, BoxVisual{}, LayoutItem{SizeRule::percent(25), SizeRule::fixed(40)});
  const flecs::entity grow = spawn(column, BoxVisual{}, LayoutItem{SizeRule::grow(), SizeRule::fixed(40)});
  const flecs::entity fit = spawn(column, BoxVisual{}, LayoutContainer{.padding = glm::vec4{15.0F}});  // fit: 30 x 30

  // A percent rule stays a percent: 100 px of 400 become 150 px, 37.5 percent.
  selectAndShow(percent);
  EXPECT_EQ(percent.get<LayoutRect>().size.x, 100.0F);
  drag(handle(dev::Handle::Right), handle(dev::Handle::Right) + glm::vec2{50, 0});
  EXPECT_EQ(percent.get<LayoutItem>().width, SizeRule::percent(37.5F));
  EXPECT_EQ(percent.get<LayoutRect>().size.x, 150.0F);

  // A grow width is never turned into a size: the right edge changes nothing (no undo
  // step), a corner only the fixed height.
  dev::select(ui, grow);
  frame();
  frame();
  EXPECT_EQ(dev::handleRules(grow, root).resizable, (glm::bvec2{false, true}));
  const std::string before = dev::undoStack(ui)->undoLabel().get();
  drag(handle(dev::Handle::Right), handle(dev::Handle::Right) - glm::vec2{50, 0});
  EXPECT_EQ(grow.get<LayoutItem>().width, SizeRule::grow());
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), before);
  drag(handle(dev::Handle::BottomRight), handle(dev::Handle::BottomRight) + glm::vec2{-50, 20});
  EXPECT_EQ(grow.get<LayoutItem>().width, SizeRule::grow());
  EXPECT_EQ(grow.get<LayoutItem>().height, SizeRule::fixed(60));

  // Without a LayoutItem (fit x fit) nothing is resized and none is added; Alt scales.
  dev::select(ui, fit);
  frame();
  frame();
  drag(handle(dev::Handle::BottomRight), handle(dev::Handle::BottomRight) + glm::vec2{20, 20});
  EXPECT_FALSE(fit.has<LayoutItem>());
  EXPECT_EQ(fit.get<Transform2D>().scale, (glm::vec2{1, 1}));
  const glm::vec2 anchor = handle(dev::Handle::TopLeft);
  drag(handle(dev::Handle::BottomRight), anchor + ((handle(dev::Handle::BottomRight) - anchor) * 2.0F), {.alt = true});
  EXPECT_NEAR(fit.get<Transform2D>().scale.x, 2.0F, 1.0e-3F);
}

TEST_F(HandleTest, AFreeEntityTurnsAboutItsPivotWhichCanBeDragged) {
  // A panel's origin is its top-left corner; its pivot starts at its center.
  const flecs::entity panel = spawn(root, Transform2D{.position = {200, 200}}, BoxVisual{}, LayoutContainer{},
                                    LayoutItem{SizeRule::fixed(100), SizeRule::fixed(60)});
  selectAndShow(panel);
  const glm::vec2 center{250, 230};
  EXPECT_EQ(handle(dev::Handle::Pivot), center);
  const auto quarterTurn = [&](glm::vec2 pivot) {
    const glm::vec2 from = handle(dev::Handle::Rotate);
    frame({}, {.position = from, .primaryDown = true, .inside = true});
    for (const float angle : {kPi * 0.25F, kPi * 0.5F}) {
      frame({}, {.position = pivot + turned(from - pivot, angle), .primaryDown = true, .inside = true});
    }
    frame({}, {.position = pivot + turned(from - pivot, kPi * 0.5F), .inside = true});
    frame();
  };
  quarterTurn(center);
  EXPECT_NEAR(panel.get<Transform2D>().rotation, kPi * 0.5F, 1.0e-4F);
  EXPECT_NEAR(glm::distance(handle(dev::Handle::Move), center), 0.0F, 1.0e-3F);  // turned in place
  EXPECT_NEAR(glm::distance(panel.get<Transform2D>().position, glm::vec2{280, 180}), 0.0F, 1.0e-3F);
  dev::undoStack(ui)->undo();  // the turn and the position, one step
  EXPECT_EQ(panel.get<Transform2D>().position, (glm::vec2{200, 200}));
  EXPECT_EQ(panel.get<Transform2D>().rotation, 0.0F);
  frame();

  // Dragged near a corner it snaps there (no undo step: it is the Inspector's); the panel
  // then turns about that corner.
  const std::string before = dev::undoStack(ui)->undoLabel().get();
  drag(center, glm::vec2{203, 202});
  EXPECT_EQ(handle(dev::Handle::Pivot), (glm::vec2{200, 200}));
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), before);
  EXPECT_EQ(dev::selected(ui), panel);
  quarterTurn({200, 200});
  EXPECT_NEAR(glm::distance(panel.get<Transform2D>().position, glm::vec2{200, 200}), 0.0F, 1.0e-3F);
  EXPECT_NEAR(glm::distance(handle(dev::Handle::TopLeft), glm::vec2{200, 200}), 0.0F, 1.0e-3F);

  // An entity a layout places turns about its origin: its pivot stays there.
  const flecs::entity item = spawn(panel, BoxVisual{}, LayoutItem{SizeRule::fixed(40), SizeRule::fixed(20)});
  dev::select(ui, item);
  frame();
  frame();
  EXPECT_NEAR(glm::distance(handle(dev::Handle::Pivot), handle(dev::Handle::TopLeft)), 0.0F, 1.0e-3F);
}

// An image without size rules, as one dropped into a container is: its own size changes.
TEST_F(HandleTest, ALaidOutImageResizesThroughItsOwnSize) {
  const flecs::entity row = spawn(root, Transform2D{.position = {100, 100}, .rotation = 0.5F, .scale = {2, 2}},
                                  LayoutContainer{.direction = LayoutDirection::Row, .gap = 10});
  const flecs::entity image = spawn(row, ImageVisual{.size = {80, 40}});
  const flecs::entity next = spawn(row, BoxVisual{}, LayoutItem{SizeRule::fixed(20), SizeRule::fixed(20)});
  selectAndShow(image);
  EXPECT_EQ(dev::handleRules(image, root).resizable, (glm::bvec2{true, true}));
  // 30 of its own pixels along its turned right edge, at scale 2.
  const glm::vec2 right = handle(dev::Handle::Right);
  drag(right, right + turned({60, 0}, 0.5F));
  EXPECT_EQ(image.get<ImageVisual>().size, (glm::vec2{110, 40}));
  EXPECT_EQ(image.get<LayoutRect>().size, (glm::vec2{110, 40}));
  EXPECT_FALSE(image.has<LayoutItem>());
  EXPECT_EQ(image.get<Transform2D>().scale, (glm::vec2{1, 1}));
  EXPECT_EQ(next.get<Transform2D>().position.x, 120.0F);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Resize Image");
  dev::undoStack(ui)->undo();
  frame();
  EXPECT_EQ(image.get<ImageVisual>().size, (glm::vec2{80, 40}));
  EXPECT_FALSE(dev::undoStack(ui)->canUndo().get());
  dev::undoStack(ui)->redo();
  EXPECT_EQ(image.get<ImageVisual>().size, (glm::vec2{110, 40}));
  dev::undoStack(ui)->undo();
  frame();
  frame();
  // Shift keeps the proportions, and it gets smaller too, never to nothing (0 x 0 is the
  // image's pixel size).
  const glm::vec2 corner = handle(dev::Handle::BottomRight);
  drag(corner, corner - turned({80, 40}, 0.5F), {.shift = true});
  EXPECT_EQ(image.get<ImageVisual>().size, (glm::vec2{40, 20}));
  const glm::vec2 smaller = handle(dev::Handle::BottomRight);
  drag(smaller, smaller - turned({500, 500}, 0.5F));
  EXPECT_EQ(image.get<ImageVisual>().size, (glm::vec2{1, 1}));
}

TEST_F(HandleTest, AFreeImageResizesAndKeepsItsOppositeCorner) {
  for (const glm::vec2 pivot : {glm::vec2{0.5F}, glm::vec2{0.0F, 1.0F}}) {
    const flecs::entity image = spawn(root, Transform2D{.position = {300, 250}, .rotation = 0.6F, .scale = {1.5F, 1.5F}},
                                      ImageVisual{.size = {100, 60}, .pivot = pivot});
    selectAndShow(image);
    const glm::vec2 anchor = handle(dev::Handle::TopLeft);
    const glm::vec2 corner = handle(dev::Handle::BottomRight);
    drag(corner, corner + turned({30, 45}, 0.6F));
    EXPECT_EQ(image.get<ImageVisual>().size, (glm::vec2{120, 90}));
    EXPECT_EQ(image.get<Transform2D>().scale, (glm::vec2{1.5F, 1.5F}));
    frame();
    EXPECT_NEAR(glm::distance(handle(dev::Handle::TopLeft), anchor), 0.0F, 1.0e-2F);
    dev::undoStack(ui)->undo();  // one step: the size and the position
    EXPECT_EQ(image.get<ImageVisual>().size, (glm::vec2{100, 60}));
    EXPECT_EQ(image.get<Transform2D>().position, (glm::vec2{300, 250}));
    // Shift: one factor, from the opposite corner.
    frame();
    frame();
    drag(handle(dev::Handle::BottomRight), anchor + ((corner - anchor) * 1.5F), {.shift = true});
    EXPECT_EQ(image.get<ImageVisual>().size, (glm::vec2{150, 90}));
    dev::undoStack(ui)->undo();
    // Alt still scales.
    frame();
    frame();
    drag(corner, anchor + ((corner - anchor) * 2.0F), {.alt = true});
    EXPECT_NEAR(image.get<Transform2D>().scale.x, 3.0F, 1.0e-3F);
    EXPECT_EQ(image.get<ImageVisual>().size, (glm::vec2{100, 60}));
    image.destruct();
  }
}

TEST_F(HandleTest, AnImagesRulesAndItsContainerDecideWhatAResizeChanges) {
  const flecs::entity column =
      spawn(root, Transform2D{.position = {100, 100}}, LayoutContainer{.align = LayoutAlign::Stretch},
            LayoutItem{SizeRule::fixed(300), SizeRule::fixed(300)});
  // Stretched to the column's width: its own width does not show.
  const flecs::entity stretched = spawn(column, ImageVisual{.size = {80, 40}});
  selectAndShow(stretched);
  EXPECT_EQ(stretched.get<LayoutRect>().size, (glm::vec2{300, 40}));
  EXPECT_EQ(dev::handleRules(stretched, root).resizable, (glm::bvec2{false, true}));
  drag(handle(dev::Handle::BottomRight), handle(dev::Handle::BottomRight) + glm::vec2{20, 25});
  EXPECT_EQ(stretched.get<ImageVisual>().size, (glm::vec2{80, 65}));
  // A size rule stays the one that changes; below the image's own size that follows, or
  // layout would keep the image from getting smaller.
  const flecs::entity fixed =
      spawn(column, ImageVisual{.size = {80, 40}}, LayoutItem{SizeRule::fixed(120), SizeRule::fit()});
  selectAndShow(fixed);
  drag(handle(dev::Handle::Right), handle(dev::Handle::Right) - glm::vec2{20, 0});
  EXPECT_EQ(fixed.get<LayoutItem>().width, SizeRule::fixed(100));
  EXPECT_EQ(fixed.get<ImageVisual>().size, (glm::vec2{80, 40}));
  frame();
  drag(handle(dev::Handle::Right), handle(dev::Handle::Right) - glm::vec2{70, 0});
  EXPECT_EQ(fixed.get<LayoutItem>().width, SizeRule::fixed(30));
  EXPECT_EQ(fixed.get<LayoutRect>().size, (glm::vec2{30, 40}));
  dev::undoStack(ui)->undo();
  frame();
  EXPECT_EQ(fixed.get<ImageVisual>().size, (glm::vec2{80, 40}));
  EXPECT_EQ(fixed.get<LayoutRect>().size, (glm::vec2{100, 40}));
  // An image that grows is layout's.
  const flecs::entity grow = spawn(column, ImageVisual{.size = {80, 40}}, LayoutItem{SizeRule::grow(), SizeRule::grow()});
  EXPECT_EQ((selectAndShow(grow), dev::handleRules(grow, root).resizable), (glm::bvec2{false, false}));
}

TEST_F(HandleTest, EscapeGivesAnImageItsSizeBack) {
  const flecs::entity row = spawn(root, Transform2D{.position = {100, 100}}, LayoutContainer{});
  const flecs::entity image = spawn(row, ImageVisual{.size = {80, 40}});
  selectAndShow(image);
  const glm::vec2 right = handle(dev::Handle::Right);
  frame({}, {.position = right, .primaryDown = true, .inside = true});
  frame({}, {.position = right + glm::vec2{30, 0}, .primaryDown = true, .inside = true});
  frame({}, {.position = right + glm::vec2{30, 0}, .primaryDown = true, .inside = true});
  EXPECT_EQ(dev::handleReadout(ui), "110 \xC3\x97 40");
  frame({press(Key::Escape)}, {.position = right + glm::vec2{30, 0}, .primaryDown = true, .inside = true});
  EXPECT_EQ(image.get<ImageVisual>().size, (glm::vec2{80, 40}));
  EXPECT_EQ(image.get<LayoutRect>().size, (glm::vec2{80, 40}));
  frame({}, {.inside = true});
  EXPECT_FALSE(dev::undoStack(ui)->canUndo().get());
}

TEST_F(HandleTest, ShiftKeepsTheProportionsWhenResizing) {
  const flecs::entity panel = spawn(root, Transform2D{.position = {100, 100}}, BoxVisual{}, LayoutContainer{},
                                    LayoutItem{SizeRule::fixed(200), SizeRule::fixed(100)});
  selectAndShow(panel);
  // A corner: along the diagonal from the opposite corner.
  drag(handle(dev::Handle::BottomRight), {400, 250}, {.shift = true});
  EXPECT_EQ(panel.get<LayoutItem>().width, SizeRule::fixed(300));
  EXPECT_EQ(panel.get<LayoutItem>().height, SizeRule::fixed(150));
  EXPECT_EQ(panel.get<Transform2D>().position, (glm::vec2{100, 100}));
  // An edge: the other axis grows from its middle.
  frame();
  drag(handle(dev::Handle::Right), handle(dev::Handle::Right) + glm::vec2{100, 0}, {.shift = true});
  EXPECT_EQ(panel.get<LayoutItem>().width, SizeRule::fixed(400));
  EXPECT_EQ(panel.get<LayoutItem>().height, SizeRule::fixed(200));
  EXPECT_NEAR(glm::distance(panel.get<Transform2D>().position, glm::vec2{100, 75}), 0.0F, 1.0e-3F);
}

TEST_F(HandleTest, EscapeCancelsADragAsIfItHadNotBeen) {
  int escapes = 0;
  root.observe<KeyInput>([&](KeyInput& input) { escapes += input.event.key == Key::Escape ? 1 : 0; });
  const flecs::entity parent = spawn(root, Transform2D{.position = {300, 200}, .rotation = 0.4F});
  const flecs::entity box = spawn(parent, Transform2D{.position = {10, 0}, .rotation = 0.2F}, BoxVisual{.size = {80, 40}});
  const flecs::entity column = spawn(root, Transform2D{.position = {100, 400}}, BoxVisual{}, LayoutContainer{},
                                     LayoutItem{SizeRule::fixed(100), SizeRule::fixed(60)});
  dev::setSelectMode(ui, true);
  const Transform2D before = box.get<Transform2D>();
  // Held at `from`, dragged by `by`, Escape there, then on and released.
  const auto cancel = [&](glm::vec2 from, glm::vec2 by) {
    frame({}, {.position = from, .primaryDown = true, .inside = true});
    frame({}, {.position = from + by, .primaryDown = true, .inside = true});
    EXPECT_NE(dev::handleReadout(ui), "");
    frame({press(Key::Escape)}, {.position = from + by, .primaryDown = true, .inside = true});
    EXPECT_EQ(dev::handleReadout(ui), "");
    frame({}, {.position = from + (by * 2.0F), .primaryDown = true, .inside = true});
    frame({}, {.position = from + (by * 2.0F), .inside = true});
  };
  selectAndShow(box);
  for (const dev::Handle which : {dev::Handle::BottomRight, dev::Handle::Rotate, dev::Handle::Move}) {
    const glm::vec2 from = handle(which) + (which == dev::Handle::Move ? glm::vec2{15, 5} : glm::vec2{0.0F});
    cancel(from, {30, 25});
    EXPECT_EQ(box.get<Transform2D>().position, before.position);
    EXPECT_EQ(box.get<Transform2D>().rotation, before.rotation);
    EXPECT_EQ(box.get<Transform2D>().scale, before.scale);
    EXPECT_EQ(dev::selected(ui), box) << "the release is no click";
  }
  selectAndShow(column);
  cancel(handle(dev::Handle::Right), {40, 0});
  EXPECT_EQ(column.get<LayoutItem>().width, SizeRule::fixed(100));
  EXPECT_EQ(column.get<LayoutRect>().size, (glm::vec2{100, 60}));
  EXPECT_FALSE(dev::undoStack(ui)->canUndo().get());
  EXPECT_EQ(escapes, 0) << "the application sees nothing of it";
  // Nothing dragged: Escape is the application's again, and the next drag works.
  frame({press(Key::Escape)}, {.inside = true});
  EXPECT_EQ(escapes, 1);
  const glm::vec2 right = handle(dev::Handle::Right);
  drag(right, right + glm::vec2{40, 0});
  EXPECT_EQ(column.get<LayoutItem>().width, SizeRule::fixed(140));
}

TEST_F(HandleTest, EscapePutsThePivotBack) {
  const flecs::entity box = spawn(root, Transform2D{.position = {300, 200}}, BoxVisual{.size = {200, 100}});
  dev::setSelectMode(ui, true);
  selectAndShow(box);
  const glm::vec2 pivot = handle(dev::Handle::Pivot);
  frame({}, {.position = pivot, .primaryDown = true, .inside = true});
  frame({}, {.position = pivot + glm::vec2{40, 20}, .primaryDown = true, .inside = true});
  EXPECT_NE(handle(dev::Handle::Pivot), pivot);
  frame({press(Key::Escape)}, {.position = pivot + glm::vec2{40, 20}, .primaryDown = true, .inside = true});
  EXPECT_EQ(handle(dev::Handle::Pivot), pivot);
}

TEST_F(HandleTest, ALabelSaysWhatADragMakes) {
  const flecs::entity box = spawn(root, Transform2D{.position = {300, 200}}, BoxVisual{.size = {200, 100}});
  const flecs::entity column = spawn(root, Transform2D{.position = {100, 400}}, BoxVisual{}, LayoutContainer{},
                                     LayoutItem{.width = SizeRule::fixed(100), .height = SizeRule::fixed(60), .minSize = {80, 0}});
  dev::setSelectMode(ui, true);
  const auto during = [&](glm::vec2 from, glm::vec2 to, KeyModifiers modifiers = {}) {
    frame({}, {.position = from, .primaryDown = true, .inside = true, .modifiers = modifiers});
    frame({}, {.position = to, .primaryDown = true, .inside = true, .modifiers = modifiers});
    std::string text = dev::handleReadout(ui);
    frame({}, {.position = to, .inside = true, .modifiers = modifiers});
    EXPECT_EQ(dev::handleReadout(ui), "") << "gone with the drag";
    dev::undoStack(ui)->undo();
    frame();
    frame();
    return text;
  };
  selectAndShow(box);
  EXPECT_EQ(dev::handleReadout(ui), "");
  const glm::vec2 grip = handle(dev::Handle::Move) + glm::vec2{50, 20};
  EXPECT_EQ(during(grip, grip + glm::vec2{12.5F, -7}), "312.5, 193");
  EXPECT_EQ(during(grip, grip + glm::vec2{1, 1}), "") << "not a move yet";
  const glm::vec2 right = handle(dev::Handle::Right);
  EXPECT_EQ(during(right, right + glm::vec2{100, 0}), "150% \xC3\x97 100%");
  EXPECT_EQ(during(right, right + glm::vec2{100, 0}, {.shift = true}), "150%");
  const glm::vec2 pivot = handle(dev::Handle::Pivot);
  const glm::vec2 arm = handle(dev::Handle::Rotate) - pivot;
  EXPECT_EQ(during(pivot + arm, pivot + turned(arm, kPi / 4.0F)), "45\xC2\xB0");
  EXPECT_EQ(during(pivot + arm, pivot + turned(arm, -kPi / 6.0F)), "-30\xC2\xB0");
  selectAndShow(column);
  const glm::vec2 edge = handle(dev::Handle::Right);
  EXPECT_EQ(during(edge, edge + glm::vec2{25, 0}), "125 \xC3\x97 60");
  EXPECT_EQ(during(edge, edge - glm::vec2{50, 0}), "80 \xC3\x97 60") << "the size it really gets";
}

TEST_F(HandleTest, InSelectModeArrowKeysMoveTheSelectionByScreenPixels) {
  int keys = 0;
  root.observe<KeyInput>([&](KeyInput&) { ++keys; });
  // Turned a quarter and doubled: a pixel to the right on screen is half a unit up its y axis.
  const flecs::entity parent = spawn(root, Transform2D{.position = {400, 300}, .rotation = kPi / 2.0F, .scale = {2, 2}});
  const flecs::entity box = spawn(parent, Transform2D{.position = {10, 0}}, BoxVisual{.size = {40, 20}});
  const flecs::entity row = spawn(root, Transform2D{}, LayoutContainer{}, LayoutItem{SizeRule::fixed(100), SizeRule::fixed(60)});
  const flecs::entity placed = spawn(row, BoxVisual{}, LayoutItem{SizeRule::fixed(20), SizeRule::fixed(20)});
  selectAndShow(box);
  dev::setSelectMode(ui, false);
  const glm::vec2 at{box.get<WorldTransform2D>().matrix[2]};
  const auto moved = [&] { return glm::vec2{box.get<WorldTransform2D>().matrix[2]} - at; };
  frame({press(Key::Right)});
  EXPECT_NEAR(glm::distance(moved(), glm::vec2{0.0F}), 0.0F, 1.0e-3F) << "outside select mode keys are the application's";
  EXPECT_EQ(keys, 1);

  dev::setSelectMode(ui, true);
  frame({press(Key::Right)});
  frame();
  EXPECT_NEAR(glm::distance(moved(), glm::vec2{1, 0}), 0.0F, 1.0e-3F);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Move Box");
  // A held key is one step, a new press another; Shift goes by ten.
  const KeyEvent down{.key = Key::Down, .action = KeyAction::Press, .modifiers = {.shift = true}};
  KeyEvent held = down;
  held.action = KeyAction::Repeat;
  frame({down});
  frame({held, held});
  frame();
  EXPECT_NEAR(glm::distance(moved(), glm::vec2{1, 30}), 0.0F, 1.0e-3F);
  EXPECT_EQ(keys, 1);
  dev::undoStack(ui)->undo();
  frame();
  EXPECT_NEAR(glm::distance(moved(), glm::vec2{1, 0}), 0.0F, 1.0e-3F);
  dev::undoStack(ui)->undo();
  frame();
  EXPECT_NEAR(glm::distance(moved(), glm::vec2{0, 0}), 0.0F, 1.0e-3F);
  // One a layout places stays where it is.
  dev::select(ui, placed);
  frame();
  frame({press(Key::Right)});
  frame();
  EXPECT_EQ(placed.get<Transform2D>().position, (glm::vec2{0, 0}));
  EXPECT_FALSE(dev::undoStack(ui)->canUndo().get());
}

TEST_F(HandleTest, HandlesWorkOutsideSelectModeAndWindowsHaveNone) {
  const flecs::entity box = spawn(root, Transform2D{.position = {200, 200}}, BoxVisual{.size = {40, 40}}, Interactive{});
  int clicks = 0;
  box.observe<Click>([&](Click&) { ++clicks; });
  selectAndShow(box);
  dev::setSelectMode(ui, false);
  frame();
  // The area belongs to the application now: a click reaches it and nothing moves.
  click({200, 200});
  EXPECT_EQ(clicks, 1);
  EXPECT_EQ(box.get<Transform2D>().position, (glm::vec2{200, 200}));
  // The handles are the Inspector's: the application sees nothing of a drag of one.
  const glm::vec2 corner = handle(dev::Handle::BottomRight);
  drag(corner, corner + glm::vec2{20, 20});
  EXPECT_NEAR(box.get<Transform2D>().scale.x, 1.5F, 1.0e-3F);
  EXPECT_EQ(clicks, 1);
  EXPECT_FALSE(box.has<Hovered>());

  // The application's root is outlined only.
  dev::select(ui, root);
  frame();
  frame();
  EXPECT_FALSE(dev::handlePosition(ui, dev::Handle::Rotate));
  EXPECT_FALSE(dev::handlePosition(ui, dev::Handle::Move));
}

TEST_F(HandleTest, TheHoverOutlineLeavesTheHandlesAlone) {
  const flecs::entity back = spawn(root, Transform2D{.position = {200, 200}}, BoxVisual{.size = {300, 300}});
  const flecs::entity box = spawn(back, Transform2D{}, BoxVisual{.size = {40, 40}});
  selectAndShow(box);
  frame({}, {.position = {212, 212}, .inside = true});  // beside the pivot in its center
  EXPECT_EQ(dev::hovered(ui), box);
  frame({}, {.position = handle(dev::Handle::Rotate), .inside = true});  // over the back box
  EXPECT_FALSE(dev::hovered(ui).is_valid());
}

// The render view: the selection drawn on its own into the Inspector's window, fitted
// into its panel (at most 4 times enlarged) over a checkered backdrop, as it is now in the
// application; what it says when it cannot draw.
TEST_F(DevModeTest, TheRenderViewDrawsTheSelectionFittedIntoItsPanel) {
  const glm::vec4 red{0.9F, 0.1F, 0.1F, 0.5F};
  const flecs::entity box = spawn(root, Transform2D{.position = {400, 300}, .rotation = 0.3F},
                                  BoxVisual{.size = {60, 40}, .color = red});
  struct Drawn {
    SurfaceId surface;
    Box box;
  };
  std::vector<Drawn> drawn;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const Box& b) { drawn.push_back({current, b}); });
  const auto draw = [&] {
    drawn.clear();
    frame();
  };
  // What the panel says (its label, while shown).
  const auto has = [&](const std::string& text) {
    bool found = false;
    dev::renderView(ui).children([&](flecs::entity label) {
      found = found || (!label.has<Hidden>() && label.has<TextVisual>() && label.get<TextVisual>().text == text);
    });
    return found;
  };
  dev::setEnabled(ui, true);
  frame();
  frame();
  const flecs::entity panel = dev::renderView(ui);
  ASSERT_TRUE(panel.is_alive());
  EXPECT_TRUE(has("Nothing selected"));
  EXPECT_FALSE(dev::renderViewTransform(ui).has_value());

  dev::select(ui, box);
  frame();
  draw();
  EXPECT_FALSE(has("Nothing selected"));
  const std::optional<glm::mat3> view = dev::renderViewTransform(ui);
  ASSERT_TRUE(view.has_value());
  // Fitted: the entity's upright bounds, centered in the panel, as large as fits (at most 4x).
  const ClipRect area =
      transformedBounds(panel.get<WorldTransform2D>().matrix, glm::vec2{0.0F}, panel.get<LayoutRect>().size);
  const ClipRect bounds = *drawnBounds(box);
  // The room: the panel less 12 px on each side and 36 above (the rotate handle).
  const glm::vec2 lo = area.min + glm::vec2{12, 36};
  const glm::vec2 hi = area.max - glm::vec2{12, 12};
  const float zoom = (*view)[0][0];
  const glm::vec2 fitted = zoom * (bounds.max - bounds.min);
  EXPECT_LE(zoom, 4.0F);
  EXPECT_LE(fitted.x, hi.x - lo.x + 0.01F);
  EXPECT_LE(fitted.y, hi.y - lo.y + 0.01F);
  EXPECT_TRUE(zoom == 4.0F || std::abs(fitted.x - (hi.x - lo.x)) < 0.01F || std::abs(fitted.y - (hi.y - lo.y)) < 0.01F);
  const glm::vec2 center = transformPoint(*view, (bounds.min + bounds.max) * 0.5F);
  EXPECT_NEAR(center.x, (lo.x + hi.x) * 0.5F, 0.51F);
  EXPECT_NEAR(center.y, (lo.y + hi.y) * 0.5F, 0.51F);

  // Drawn into the Inspector's surface (1), turned as in the application, cut to the panel,
  // over the backdrop's squares; the application's own draw of it stays in the main window.
  // (The detail panel's color swatch has the same color: the view draws above the panel.)
  const auto inInspector = [&](glm::vec4 color) {
    return std::ranges::find_if(
        drawn, [&](const Drawn& d) { return d.surface == 1 && d.box.color == color && d.box.clip == area; });
  };
  const auto it = inInspector(red);
  ASSERT_NE(it, drawn.end());
  const glm::mat3 expected = *view * box.get<WorldTransform2D>().matrix;
  for (int c = 0; c < 3; ++c) {
    for (int r = 0; r < 3; ++r) {
      EXPECT_NEAR(it->box.transform[c][r], expected[c][r], 1e-3F);
    }
  }
  EXPECT_EQ(it->box.clip, area);
  const auto backdrop = std::ranges::count_if(drawn, [&](const Drawn& d) {
    return d.surface == 1 && d.box.clip == area && d.box.color != red && d.box.z <= it->box.z;
  });
  EXPECT_GT(backdrop, 10);
  EXPECT_TRUE(std::ranges::any_of(drawn, [&](const Drawn& d) { return d.surface == kMainSurface && d.box.color == red; }));

  // A change in the application shows in the view in the same frame.
  const glm::vec4 blue{0.1F, 0.2F, 0.9F, 1.0F};
  box.ensure<BoxVisual>().color = blue;
  box.modified<BoxVisual>();
  draw();
  EXPECT_NE(inInspector(blue), drawn.end());

  // Hidden: nothing drawn, and the panel says why.
  box.add<Hidden>();
  draw();
  frame();
  EXPECT_EQ(inInspector(blue), drawn.end());
  EXPECT_FALSE(dev::renderViewTransform(ui).has_value());
  EXPECT_TRUE(has("Hidden"));
  dev::setEnabled(ui, false);
  frame();
  EXPECT_FALSE(dev::renderView(ui).is_valid());
}

// The render view is where the selection can be picked and handled too (the basis of the
// template editor): the pointer in the Inspector's window, mapped through the view's fit.
class RenderViewTest : public DevModeTest {
 protected:
  // The Inspector's OS window gets the pointer at `at` (Inspector window pixels).
  void inView(glm::vec2 at, bool down, KeyModifiers modifiers = {}) {
    system.made.front()->pointerState = {.position = at, .primaryDown = down, .inside = true, .modifiers = modifiers};
    frame();
  }
  void clickInView(glm::vec2 at) {
    inView(at, true);
    inView(at, false);
  }
  // The wheel turned `steps` over `at` for one frame.
  void wheelInView(glm::vec2 at, glm::vec2 steps, KeyModifiers modifiers = {}) {
    system.made.front()->pointerState = {.position = at, .inside = true, .wheel = steps, .modifiers = modifiers};
    frame();
    system.made.front()->pointerState.wheel = {};
  }
  // The Inspector's interactive entity (a button) whose text is `text`, or an invalid one.
  flecs::entity buttonWith(std::string_view text) {
    flecs::entity button;
    dev::inspectorWindow(ui).world().each([&](flecs::entity e, const TextVisual& visual) {
      if (visual.text == text) {
        for (button = e; button.is_valid() && !button.has<Interactive>(); button = button.parent()) {
        }
      }
    });
    return button;
  }
  // Whether the Inspector shows a text `text` (not hidden, nor inside something hidden).
  bool showsText(std::string_view text) {
    bool found = false;
    dev::inspectorWindow(ui).world().each([&](flecs::entity e, const TextVisual& visual) {
      bool hidden = false;
      for (flecs::entity p = e; p.is_valid(); p = p.parent()) {
        hidden = hidden || p.has<Hidden>();
      }
      found = found || (visual.text == text && !hidden);
    });
    return found;
  }
  void dragInView(glm::vec2 from, glm::vec2 to, KeyModifiers modifiers = {}) {
    inView(from, true, modifiers);
    inView(glm::mix(from, to, 0.5F), true, modifiers);
    inView(to, true, modifiers);
    inView(to, false, modifiers);
  }
  // Where a point of the application's window is drawn in the view.
  glm::vec2 shown(glm::vec2 at) {
    const std::optional<glm::mat3> view = dev::renderViewTransform(ui);
    EXPECT_TRUE(view.has_value());
    return transformPoint(view.value_or(glm::mat3{1.0F}), at);
  }
  glm::vec2 viewHandle(dev::Handle which) {
    const std::optional<glm::vec2> at = dev::renderViewHandlePosition(ui, which);
    EXPECT_TRUE(at.has_value());
    return at.value_or(glm::vec2{-1000.0F});
  }
  void selectAndShow(flecs::entity e) {
    dev::setEnabled(ui, true);
    dev::select(ui, e);
    frame();
    frame();
  }
};

TEST_F(RenderViewTest, AClickSelectsWhatIsDrawnThereAndOtherSelectionsAreShown) {
  const flecs::entity card = spawn(root, Transform2D{.position = {300, 200}}, BoxVisual{.size = {200, 100}, .pivot = {0, 0}});
  const flecs::entity inner =
      spawn(card, Transform2D{.position = {20, 20}, .rotation = 0.5F}, BoxVisual{.size = {40, 30}, .pivot = {0, 0}});
  const flecs::entity dot = spawn(inner, Transform2D{.position = {25, 15}}, BoxVisual{.size = {6, 6}});
  selectAndShow(card);
  const glm::mat3 view = *dev::renderViewTransform(ui);
  EXPECT_TRUE(dev::renderViewHandlePosition(ui, dev::Handle::Rotate));

  // The turned inner box, where it is drawn in the view: selected; the view still shows the
  // card, with the inner box's handles.
  const glm::vec2 onInner = shown(transformPoint(inner.get<WorldTransform2D>().matrix, {30, 20}));
  clickInView(onInner);
  EXPECT_EQ(dev::selected(ui), inner);
  EXPECT_EQ(*dev::renderViewTransform(ui), view);
  const glm::vec2 corner = shown(transformPoint(inner.get<WorldTransform2D>().matrix, {40, 30}));
  EXPECT_NEAR(glm::distance(viewHandle(dev::Handle::BottomRight), corner), 0.0F, 1.0e-3F);
  // Inside the inner box's upright bounds but not on it (turned): the card.
  clickInView(shown(transformPoint(inner.get<WorldTransform2D>().matrix, {-8, 34})));
  EXPECT_EQ(dev::selected(ui), card);

  // As select mode in the application: the topmost visual, and on the same place again
  // the parent, up to the view's root (the card), where it stays. The dot is small: its
  // handles cover it, and clicks on them still count.
  const glm::vec2 onDot = shown(transformPoint(dot.get<WorldTransform2D>().matrix, {0, 0}));
  clickInView(onDot + glm::vec2{30, 30});  // elsewhere first
  clickInView(onDot);
  EXPECT_EQ(dev::selected(ui), dot);
  clickInView(onDot);
  EXPECT_EQ(dev::selected(ui), inner);
  clickInView(onDot);
  EXPECT_EQ(dev::selected(ui), card);
  clickInView(onDot);
  EXPECT_EQ(dev::selected(ui), card);  // not the card's parent: the view's root is the top
  EXPECT_EQ(*dev::renderViewTransform(ui), view);  // the view kept showing the card
  // Elsewhere and back: the topmost visual again.
  clickInView(onDot + glm::vec2{30, 30});
  clickInView(onDot);
  EXPECT_EQ(dev::selected(ui), dot);

  // "Show the selection" makes the view show the inner box alone; selecting the card
  // (outside it) shows the card again.
  clickInView(onInner + glm::vec2{3, 3});
  clickInView(onInner + glm::vec2{30, 30});  // elsewhere first: no step up
  clickInView(onInner);
  ASSERT_EQ(dev::selected(ui), inner);
  frame();  // the button shows (only while the selection is not the view's root) and is laid out
  flecs::entity button;
  dev::inspectorWindow(ui).world().each([&](flecs::entity e, const TextVisual& text) {
    if (text.text == "Show the selection") {
      for (button = e; button.is_valid() && !button.has<Interactive>(); button = button.parent()) {
      }
    }
  });
  ASSERT_TRUE(button.is_alive());
  clickInView(transformPoint(button.get<WorldTransform2D>().matrix, button.get<LayoutRect>().size * 0.5F));
  frame();
  EXPECT_NE(*dev::renderViewTransform(ui), view);
  EXPECT_GT((*dev::renderViewTransform(ui))[0][0], 2.0F * view[0][0]);  // smaller: enlarged more
  dev::select(ui, card);
  frame();
  frame();
  EXPECT_EQ(*dev::renderViewTransform(ui), view);

  // Selected elsewhere (the entity tree, the application), the inner box is shown alone,
  // although it lies inside the card.
  const flecs::entity tree = dev::entityTree(ui);
  inInspector(ui, [tree, inner] { tree.emit<TreeSelectionChanged>({.key = inner.id()}); });
  frame();
  frame();
  EXPECT_EQ(dev::selected(ui), inner);
  EXPECT_GT((*dev::renderViewTransform(ui))[0][0], 2.0F * view[0][0]);
  dev::select(ui, card);
  frame();
  dev::select(ui, inner);
  frame();
  frame();
  EXPECT_GT((*dev::renderViewTransform(ui))[0][0], 2.0F * view[0][0]);
}

TEST_F(RenderViewTest, HandlesInTheViewResizeTurnAndMoveWithTheFitHeldDuringTheDrag) {
  const flecs::entity panel = spawn(root, Transform2D{.position = {100, 100}}, BoxVisual{},
                                    LayoutContainer{}, LayoutItem{SizeRule::fixed(200), SizeRule::fixed(100)});
  selectAndShow(panel);
  const glm::mat3 view = *dev::renderViewTransform(ui);
  const float zoom = view[0][0];

  // The right edge, 40 view pixels to the right: 40 / zoom wider; the fit stays until the
  // release, then fits the wider panel.
  const glm::vec2 right = viewHandle(dev::Handle::Right);
  inView(right, true);
  inView(right + glm::vec2{20, 0}, true);
  inView(right + glm::vec2{40, 0}, true);
  EXPECT_EQ(*dev::renderViewTransform(ui), view);
  EXPECT_EQ(panel.get<LayoutItem>().width, SizeRule::fixed(std::round(200 + (40 / zoom))));
  EXPECT_NEAR(glm::distance(viewHandle(dev::Handle::Right), right + glm::vec2{40, 0}), 0.0F, zoom);
  inView(right + glm::vec2{40, 0}, false);
  frame();
  EXPECT_NE(*dev::renderViewTransform(ui), view);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Resize Column");
  EXPECT_EQ(dev::selected(ui), panel);
  dev::undoStack(ui)->undo();
  frame();
  frame();
  EXPECT_EQ(panel.get<LayoutItem>().width, SizeRule::fixed(200));
  EXPECT_EQ(*dev::renderViewTransform(ui), view);

  // The rotate handle a quarter turn about the pivot (the center), Shift snapping.
  const glm::vec2 pivot = viewHandle(dev::Handle::Pivot);
  const glm::vec2 rotate = viewHandle(dev::Handle::Rotate);
  const glm::vec2 arm = rotate - pivot;
  dragInView(rotate, pivot + glm::vec2{-arm.y, arm.x} + glm::vec2{0, 2}, {.shift = true});
  EXPECT_NEAR(panel.get<Transform2D>().rotation, std::numbers::pi_v<float> / 2.0F, 1.0e-4F);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Turn Column");
  dev::undoStack(ui)->undo();
  frame();
  frame();

  // The area inside moves the panel by the view's pixels over the zoom; a short press is a
  // click (it stays selected).
  const glm::vec2 inside = viewHandle(dev::Handle::Move) + glm::vec2{20, 10};  // beside the pivot
  dragInView(inside, inside + glm::vec2{30, 10});
  EXPECT_NEAR(panel.get<Transform2D>().position.x, 100 + (30 / zoom), 1.0e-3F);
  EXPECT_NEAR(panel.get<Transform2D>().position.y, 100 + (10 / zoom), 1.0e-3F);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Move Column");
  frame();
  clickInView(viewHandle(dev::Handle::Move) + glm::vec2{20, 10});
  EXPECT_EQ(dev::selected(ui), panel);
}

TEST_F(RenderViewTest, TheWheelPansAndZoomsTheViewAndWhatIsUnderThePointerIsOutlined) {
  const flecs::entity card = spawn(root, Transform2D{.position = {300, 200}}, BoxVisual{.size = {200, 100}, .pivot = {0, 0}});
  const flecs::entity inner =
      spawn(card, Transform2D{.position = {20, 20}, .rotation = 0.5F}, BoxVisual{.size = {40, 30}, .pivot = {0, 0}});
  const flecs::entity other = spawn(root, Transform2D{.position = {50, 50}}, BoxVisual{.size = {20, 20}});
  selectAndShow(card);
  const glm::mat3 fitted = *dev::renderViewTransform(ui);
  const float zoom = fitted[0][0];
  EXPECT_FALSE(showsText("Fit"));

  // The hover outline follows the pointer in the view: the turned inner box where it is
  // drawn, the card inside the inner box's upright bounds but beside it, nothing over a
  // handle of the selection.
  const auto onInnerAt = [&] { return shown(transformPoint(inner.get<WorldTransform2D>().matrix, {30, 20})); };
  inView(onInnerAt(), false);
  EXPECT_EQ(dev::renderViewHovered(ui), inner);
  inView(shown(transformPoint(card.get<WorldTransform2D>().matrix, {40, 25})), false);
  EXPECT_EQ(dev::renderViewHovered(ui), card);
  inView(viewHandle(dev::Handle::Rotate), false);
  EXPECT_FALSE(dev::renderViewHovered(ui).is_valid());
  EXPECT_FALSE(dev::hovered(ui).is_valid()) << "the application's own outline is not involved";

  // The wheel pans by 48 pixels a step; the zoom stays, and a Fit button appears.
  const glm::vec2 middle = shown({400, 250});
  wheelInView(middle, {0.5F, -1.0F});
  glm::mat3 view = *dev::renderViewTransform(ui);
  EXPECT_EQ(view[0][0], zoom);
  EXPECT_NEAR(view[2].x - fitted[2].x, 24.0F, 1.0e-3F);
  EXPECT_NEAR(view[2].y - fitted[2].y, -48.0F, 1.0e-3F);
  frame();
  EXPECT_TRUE(showsText("Fit"));
  view = *dev::renderViewTransform(ui);  // the Fit button may have moved the panel: the view moved with it

  // Ctrl+wheel zooms about the pointer: the point under it stays there.
  const glm::vec2 at = middle + glm::vec2{-30, 10};
  const glm::vec2 under = transformPoint(glm::inverse(view), at);
  wheelInView(at, {0, 2}, {.control = true});
  view = *dev::renderViewTransform(ui);
  EXPECT_NEAR(view[0][0], zoom * 1.25F * 1.25F, 1.0e-4F);
  EXPECT_NEAR(glm::distance(shown(under), at), 0.0F, 1.0e-3F);
  frame();
  char percent[32];
  std::snprintf(percent, sizeof percent, "%.0f%%", static_cast<double>(view[0][0] * 100.0F));
  EXPECT_TRUE(showsText(percent)) << percent;
  // The handles follow the view, and clicks select through it; the view stays as it is.
  inView(onInnerAt(), true);
  inView(onInnerAt(), false);
  EXPECT_EQ(dev::selected(ui), inner);
  frame();
  EXPECT_EQ(*dev::renderViewTransform(ui), view);
  const glm::vec2 corner = shown(transformPoint(inner.get<WorldTransform2D>().matrix, {40, 30}));
  EXPECT_NEAR(glm::distance(viewHandle(dev::Handle::BottomRight), corner), 0.0F, 1.0e-3F);
  // The view zoomed by hand moves with its panel (a taller Inspector window places the
  // panel lower; an in-page Inspector moves as a whole).
  const glm::vec2 panelAt = transformPoint(dev::renderView(ui).get<WorldTransform2D>().matrix, {0, 0});
  system.made.front()->setSize({760, 800});
  frame();
  frame();
  const glm::vec2 panelMoved = transformPoint(dev::renderView(ui).get<WorldTransform2D>().matrix, {0, 0}) - panelAt;
  EXPECT_GT(panelMoved.y, 50.0F);
  const glm::mat3 movedView = *dev::renderViewTransform(ui);
  EXPECT_EQ(movedView[0][0], view[0][0]);
  EXPECT_NEAR(glm::distance(glm::vec2{movedView[2]} - glm::vec2{view[2]}, panelMoved), 0.0F, 1.0e-3F);
  // Zooming has limits.
  wheelInView(at, {0, 100}, {.control = true});
  EXPECT_NEAR((*dev::renderViewTransform(ui))[0][0], 64.0F, 1.0e-3F);
  wheelInView(at, {0, -200}, {.control = true});
  EXPECT_NEAR((*dev::renderViewTransform(ui))[0][0], 1.0F / 32.0F, 1.0e-6F);

  // Fit fits the card again and goes.
  frame();
  const flecs::entity fit = buttonWith("Fit");
  ASSERT_TRUE(fit.is_alive());
  clickInView(transformPoint(fit.get<WorldTransform2D>().matrix, fit.get<LayoutRect>().size * 0.5F));
  frame();
  // Fitted into the panel, which grew with the window: larger than before, the card inside.
  const glm::mat3 refitted = *dev::renderViewTransform(ui);
  EXPECT_GT(refitted[0][0], fitted[0][0]);
  const flecs::entity panel = dev::renderView(ui);
  const glm::vec2 panelMin = transformPoint(panel.get<WorldTransform2D>().matrix, {0, 0});
  const glm::vec2 panelMax = panelMin + panel.get<LayoutRect>().size;
  for (const glm::vec2 cardCorner : {glm::vec2{300, 200}, glm::vec2{500, 300}}) {
    const glm::vec2 drawn = transformPoint(refitted, cardCorner);
    EXPECT_TRUE(glm::all(glm::greaterThanEqual(drawn, panelMin - 0.5F)) && glm::all(glm::lessThanEqual(drawn, panelMax + 0.5F)))
        << drawn.x << ", " << drawn.y;
  }
  EXPECT_FALSE(showsText("Fit"));
  // A new entity shown is fitted, whatever the view was before.
  wheelInView(shown({400, 250}), {0, -1});
  EXPECT_NE(*dev::renderViewTransform(ui), refitted);
  dev::select(ui, other);
  frame();
  frame();
  EXPECT_EQ((*dev::renderViewTransform(ui))[0][0], 4.0F);
  EXPECT_FALSE(showsText("Fit"));
}

TEST_F(RenderViewTest, AfterAClickArrowKeysMoveTheSelectionAndEscapeCancelsADrag) {
  const flecs::entity card = spawn(root, Transform2D{.position = {300, 200}}, BoxVisual{.size = {200, 100}, .pivot = {0, 0}});
  selectAndShow(card);
  const auto key = [&](Key k) {
    system.made.front()->events = {KeyEvent{.key = k, .action = KeyAction::Press}};
    frame();
    system.made.front()->events.clear();
    frame();
  };
  clickInView(viewHandle(dev::Handle::Move) + glm::vec2{20, 10});
  key(Key::Down);
  EXPECT_EQ(card.get<Transform2D>().position, (glm::vec2{300, 201}));
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Move Box");
  dev::undoStack(ui)->undo();
  frame();
  frame();
  const glm::mat3 view = *dev::renderViewTransform(ui);

  const glm::vec2 right = viewHandle(dev::Handle::Right);
  inView(right, true);
  inView(right + glm::vec2{30, 0}, true);
  EXPECT_GT(card.get<Transform2D>().scale.x, 1.0F);
  EXPECT_TRUE(dev::handleReadout(ui).contains("%")) << dev::handleReadout(ui);
  key(Key::Escape);
  EXPECT_EQ(card.get<Transform2D>().scale, (glm::vec2{1, 1}));
  inView(right + glm::vec2{60, 0}, true);
  inView(right + glm::vec2{60, 0}, false);
  EXPECT_EQ(card.get<Transform2D>().scale, (glm::vec2{1, 1}));
  EXPECT_FALSE(dev::undoStack(ui)->canUndo().get());
  frame();
  EXPECT_EQ(*dev::renderViewTransform(ui), view) << "fitted again";
  key(Key::Down);  // the focus stayed
  EXPECT_EQ(card.get<Transform2D>().position, (glm::vec2{300, 201}));
}

TEST_F(RenderViewTest, TheMiddleButtonAndSpacePanTheViewByADrag) {
  const flecs::entity card = spawn(root, Transform2D{.position = {300, 200}}, BoxVisual{.size = {200, 100}, .pivot = {0, 0}});
  const flecs::entity inner = spawn(card, Transform2D{.position = {20, 20}}, BoxVisual{.size = {40, 30}, .pivot = {0, 0}});
  selectAndShow(card);
  const auto panned = [&](glm::mat3 from) { return glm::vec2{(*dev::renderViewTransform(ui))[2]} - glm::vec2{from[2]}; };
  testing_support::FakeWindow& window = *system.made.front();
  const auto middle = [&](glm::vec2 at, bool down) {
    window.pointerState = {.position = at, .middleDown = down, .inside = true};
    frame();
  };
  wheelInView(shown({400, 250}), {0.1F, 0});  // now the Fit button is there, which moves the panel
  frame();
  frame();
  glm::mat3 before = *dev::renderViewTransform(ui);
  const glm::vec2 on = shown({340, 235});  // on the inner box
  middle(on, false);
  middle(on, true);
  middle(on + glm::vec2{20, 0}, true);
  middle(on + glm::vec2{30, -12}, true);
  EXPECT_NEAR(glm::distance(panned(before), glm::vec2{30, -12}), 0.0F, 1.0e-3F);
  middle(on + glm::vec2{30, -12}, false);
  middle(on + glm::vec2{80, 0}, false);
  EXPECT_EQ(dev::selected(ui), card) << "it selects nothing";
  // Pressed elsewhere and moved onto the view: nothing.
  frame();
  before = *dev::renderViewTransform(ui);
  middle({5, 5}, true);
  middle(on, true);
  middle(on + glm::vec2{10, 10}, true);
  middle(on, false);
  EXPECT_NEAR(glm::distance(panned(before), glm::vec2{0, 0}), 0.0F, 1.0e-3F);

  // Space held after a click in the view: a drag pans, and neither selects nor moves.
  clickInView(shown({450, 280}));  // the card, beside the inner box
  ASSERT_EQ(dev::selected(ui), card);
  frame();
  before = *dev::renderViewTransform(ui);
  window.events = {KeyEvent{.key = Key::Space, .action = KeyAction::Press}};
  frame();
  window.events.clear();
  const glm::vec2 onInner = shown({340, 235});
  dragInView(onInner, onInner + glm::vec2{-24, 16});
  EXPECT_NEAR(glm::distance(panned(before), glm::vec2{-24, 16}), 0.0F, 1.0e-3F);
  EXPECT_EQ(dev::selected(ui), card);
  EXPECT_EQ(card.get<Transform2D>().position, (glm::vec2{300, 200}));
  window.events = {KeyEvent{.key = Key::Space, .action = KeyAction::Release}};
  frame();
  window.events.clear();
  clickInView(shown({340, 235}));  // a click again
  EXPECT_EQ(dev::selected(ui), inner);
}

TEST_F(RenderViewTest, SmallChangesOfWhatIsDrawnKeepTheFit) {
  const flecs::entity card = spawn(root, Transform2D{.position = {300, 200}}, BoxVisual{.size = {200, 100}, .pivot = {0, 0}});
  const flecs::entity caret = spawn(card, Transform2D{.position = {199, 10}}, BoxVisual{.size = {2, 16}, .pivot = {0, 0}});
  selectAndShow(card);
  const glm::mat3 fitted = *dev::renderViewTransform(ui);
  // Something at the edge that comes and goes by a pixel (a caret): the view stays put.
  for (int i = 0; i < 4; ++i) {
    caret.set<BoxVisual>({.size = {i % 2 == 0 ? 3.0F : 2.0F, 16}, .pivot = {0, 0}});
    frame();
    EXPECT_EQ(*dev::renderViewTransform(ui), fitted);
  }
  // Grown well past the card: fitted anew.
  caret.set<BoxVisual>({.size = {2, 150}, .pivot = {0, 0}});
  frame();
  EXPECT_LT((*dev::renderViewTransform(ui))[0][0], fitted[0][0] * 0.9F);
}

TEST_F(RenderViewTest, TheAddComponentListScrollsByTheWheel) {
  const flecs::entity box = spawn(root, Transform2D{.position = {100, 100}}, BoxVisual{.size = {30, 30}});
  selectAndShow(box);
  const flecs::entity add =
      findInInspector<Dropdown>(ui, [](const Dropdown& d) { return d.placeholder == "Add component"; });
  ASSERT_TRUE(add.is_valid());
  clickInView(transformPoint(add.get<WorldTransform2D>().matrix, add.get<LayoutRect>().size * 0.5F));
  frame();
  ASSERT_TRUE(add.get<Dropdown>().open);
  const flecs::entity popup = add.get<Dropdown>().popup;
  ASSERT_TRUE(popup.is_alive());
  ASSERT_TRUE(popup.has<ScrollContainer>());
  const glm::vec2 middle = transformPoint(popup.get<WorldTransform2D>().matrix, popup.get<LayoutRect>().size * 0.5F);
  inView(middle, false);
  wheelInView(middle, {0, -2});
  frame();
  frame();
  // Two steps of 48 px, although the highlighted first option is out of view now.
  EXPECT_FLOAT_EQ(popup.get<ScrollContainer>().offset.y, 96.0F) << "the wheel over the list scrolls it";
}

// The Inspector's dock: its stacks (Tabs) by their labels, and its windows.
std::vector<flecs::entity> inspectorStacks(const UiSystem& ui) {
  std::vector<flecs::entity> stacks;
  dev::inspectorWindow(ui).world().each([&](flecs::entity e, const Tabs&) { stacks.push_back(e); });
  return stacks;
}
flecs::entity stackWith(const UiSystem& ui, std::string_view label) {
  for (const flecs::entity stack : inspectorStacks(ui)) {
    if (std::ranges::contains(stack.get<Tabs>().labels, std::string{label})) {
      return stack;
    }
  }
  return {};
}
int inspectorWindows(const UiSystem& ui) {
  int count = 0;
  dev::inspectorWindow(ui).world().each([&](const NativeWindow&) { ++count; });
  return count;
}

TEST_F(RenderViewTest, TheMiddleButtonPansTheViewInAWindowOfItsOwnToo) {
  const flecs::entity card = spawn(root, Transform2D{.position = {300, 200}}, BoxVisual{.size = {200, 100}, .pivot = {0, 0}});
  selectAndShow(card);
  ASSERT_TRUE(detachTab(stackWith(ui, "Render"), 0, {900, 100}).is_valid());
  frame();
  frame();
  ASSERT_EQ(system.made.size(), 2U);
  testing_support::FakeWindow& window = *system.made.back();
  const glm::vec2 on = shown({400, 250});
  const auto middle = [&](glm::vec2 at, bool down) {
    window.pointerState = {.position = at, .middleDown = down, .inside = true};
    frame();
  };
  middle(on, false);
  const glm::mat3 before = *dev::renderViewTransform(ui);
  middle(on, true);
  middle(on + glm::vec2{30, -12}, true);
  const glm::vec2 panned = glm::vec2{(*dev::renderViewTransform(ui))[2]} - glm::vec2{before[2]};
  EXPECT_NEAR(glm::distance(panned, glm::vec2{30, -12}), 0.0F, 1.0e-3F);
  middle(on + glm::vec2{30, -12}, false);
}

TEST_F(RenderViewTest, ThePanelsAreTabsOfADockAndTheRenderViewFollowsItsTab) {
  const flecs::entity box = spawn(root, Transform2D{.position = {100, 100}}, BoxVisual{.size = {30, 30}});
  selectAndShow(box);
  // Three stacks of one panel each, in a dock space.
  const flecs::entity entities = stackWith(ui, "Entities");
  const flecs::entity details = stackWith(ui, "Details");
  const flecs::entity render = stackWith(ui, "Render");
  ASSERT_TRUE(entities.is_valid() && details.is_valid() && render.is_valid());
  EXPECT_EQ(inspectorStacks(ui).size(), 3U);
  EXPECT_TRUE(dev::renderViewTransform(ui).has_value());

  // Docked into the Details stack: in the background there, the view is neither fitted
  // nor drawn; its tab chosen, it shows again.
  ASSERT_TRUE(dockTab(render, 0, details, DockSide::Center));
  frame();
  frame();
  ASSERT_EQ(details.get<Tabs>().labels, (std::vector<std::string>{"Details", "Render"}));
  details.ensure<Tabs>().selected = 0;
  details.modified<Tabs>();
  frame();
  frame();
  EXPECT_FALSE(dev::renderViewTransform(ui).has_value()) << "the Render tab is in the background";
  details.ensure<Tabs>().selected = 1;
  details.modified<Tabs>();
  frame();
  frame();
  EXPECT_TRUE(dev::renderViewTransform(ui).has_value());

  // Torn off into a window of its own, it draws into that window's surface.
  ASSERT_EQ(inspectorWindows(ui), 1);
  const flecs::entity torn = detachTab(details, 1, {900, 100});
  ASSERT_TRUE(torn.is_valid());
  frame();
  frame();
  ASSERT_EQ(inspectorWindows(ui), 2);
  ASSERT_EQ(system.made.size(), 2U);
  EXPECT_EQ(windowRootOf(dev::renderView(ui)), torn);
  EXPECT_TRUE(dev::renderViewTransform(ui).has_value());
  frame();
  EXPECT_GT(viewBoxes[lastSurface], 0) << "the view's backdrop in the torn-off window";
  EXPECT_EQ(viewBoxes[lastSurface - 1], 0) << "not in the Inspector's window";

  // Its close button docks it back (the panels are never closed).
  system.made[1]->closeRequested = true;
  frame();
  frame();
  frame();
  EXPECT_EQ(inspectorWindows(ui), 1);
  EXPECT_TRUE(stackWith(ui, "Render").is_valid());
  EXPECT_NE(windowRootOf(dev::renderView(ui)), torn);

  // Torn off again, it closes with the Inspector.
  detachTab(stackWith(ui, "Render"), 0, {900, 100});
  frame();
  frame();
  ASSERT_EQ(inspectorWindows(ui), 2);
  const flecs::world inspector = dev::inspectorWindow(ui).world();
  dev::setEnabled(ui, false);
  frame();
  frame();
  int left = 0;
  inspector.each([&](const NativeWindow&) { ++left; });
  EXPECT_EQ(left, 0);
}

TEST_F(RenderViewTest, TheDockKeepsItsArrangementWhenTheInspectorOpensAgain) {
  SettingsStore store;
  ui.setSettings(&store, "window/main");
  dev::setEnabled(ui, true);
  frame();
  frame();
  ASSERT_TRUE(dockTab(stackWith(ui, "Render"), 0, stackWith(ui, "Entities"), DockSide::Bottom));
  frame();
  frame();
  ASSERT_TRUE(store.get<std::vector<std::string>>("plum-dev/dock/layout").has_value());
  dev::setEnabled(ui, false);
  frame();

  dev::setEnabled(ui, true);  // opened again (or in the next run): as it was arranged
  frame();
  frame();
  EXPECT_EQ(inspectorStacks(ui).size(), 3U);
  const flecs::entity entities = stackWith(ui, "Entities");
  const flecs::entity render = stackWith(ui, "Render");
  ASSERT_TRUE(entities.is_valid() && render.is_valid());
  EXPECT_EQ(entities.parent(), render.parent()) << "in one split, the Render panel below the tree";
  EXPECT_TRUE(render.parent().get<SplitPane>().vertical);
}

class StructureEditTest : public DevModeTest {
 protected:
  void SetUp() override {
    DevModeTest::SetUp();
    panel = spawn(root, Transform2D{}, LayoutContainer{.direction = LayoutDirection::Column, .gap = 4});
    a = spawn(panel, BoxVisual{.size = {40, 20}}, LayoutItem{SizeRule::fixed(40), SizeRule::fixed(20)});
    b = spawn(panel, BoxVisual{.size = {30, 30}}, LayoutItem{SizeRule::fixed(30), SizeRule::fixed(30)});
    dev::setEnabled(ui, true);
    frame();
    frame();
  }
  void chooseInTree(flecs::entity e) {
    dev::select(ui, e);
    frame();
    frame();
  }
  // The children the tree shows (no observers, no parts).
  static std::vector<flecs::entity> shownChildren(flecs::entity e) {
    std::vector<flecs::entity> found;
    e.children([&](flecs::entity c) {
      if (!c.has(flecs::Observer) && !c.has<WidgetPart>()) {
        found.push_back(c);
      }
    });
    return found;
  }
  void keyInTree(Key key, KeyModifiers modifiers = {}) {
    const flecs::entity tree = dev::entityTree(ui);
    inInspector(ui, [tree, key, modifiers] {
      KeyInput input{.event = {.key = key, .action = KeyAction::Press, .modifiers = modifiers}};
      tree.emit<KeyInput>(input);
    });
    frame();
    frame();
  }
  KeyModifiers primary() const {
    return shortcutStyleOf(dev::inspectorWindow(ui).world()) == ShortcutStyle::Mac ? KeyModifiers{.super = true}
                                                                                    : KeyModifiers{.control = true};
  }
  void choose(std::vector<int> path) {
    const flecs::entity menu = dev::entityTree(ui).parent();
    inInspector(ui, [menu, path] { menu.emit<MenuChosen>({.index = path.back(), .path = path}); });
    frame();
    frame();
  }
  void undo() {
    dev::undoStack(ui)->undo();
    frame();
  }
  void redo() {
    dev::undoStack(ui)->redo();
    frame();
  }

  flecs::entity panel;
  flecs::entity a;
  flecs::entity b;
};

TEST_F(StructureEditTest, AddDeleteAndTheirUndoKeepTheEntityWithItsHandlers) {
  // Add child > Box (the menu's first item, its second kind): the new box is selected.
  chooseInTree(panel);
  choose({0, 1});
  ASSERT_EQ(shownChildren(panel).size(), 3U);
  const flecs::entity added = shownChildren(panel)[2];
  EXPECT_TRUE(added.has<BoxVisual>());
  EXPECT_EQ(dev::selected(ui), added);
  EXPECT_THAT(dev::undoStack(ui)->undoLabel().get(), ::testing::StartsWith("Add "));
  undo();
  EXPECT_EQ(shownChildren(panel).size(), 2U);
  EXPECT_FALSE(dev::selected(ui).is_valid()) << "a deleted entity is not selected";
  redo();
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{a, b, added}));

  // Delete (the key): set aside and disabled, with its handler; undo puts it back in its place.
  int clicks = 0;
  a.observe<Click>([&clicks](Click&) { ++clicks; });
  chooseInTree(a);
  keyInTree(Key::Delete);
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{b, added}));
  EXPECT_TRUE(a.is_alive());
  EXPECT_TRUE(a.has(flecs::Disabled));
  EXPECT_EQ(dev::selected(ui), panel) << "the parent is selected";
  undo();
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{a, b, added}));
  EXPECT_FALSE(a.has(flecs::Disabled));
  a.emit<Click>({});
  EXPECT_EQ(clicks, 1);

  // The tree's roots stay: the application's root cannot be deleted.
  chooseInTree(root);
  keyInTree(Key::Delete);
  EXPECT_TRUE(root.is_alive());
  EXPECT_FALSE(root.has(flecs::Disabled));
}

TEST_F(StructureEditTest, DuplicateCopyCutAndPaste) {
  chooseInTree(a);
  keyInTree(Key::D, primary());
  ASSERT_EQ(shownChildren(panel).size(), 3U);
  const flecs::entity twin = shownChildren(panel)[1];
  EXPECT_NE(twin, a);
  EXPECT_EQ(twin.get<BoxVisual>().size, (glm::vec2{40, 20})) << "right after the original";
  EXPECT_EQ(dev::selected(ui), twin);

  // Copy b, paste into a: a copy of b becomes a's child.
  chooseInTree(b);
  keyInTree(Key::C, primary());
  chooseInTree(a);
  keyInTree(Key::V, primary());
  ASSERT_EQ(shownChildren(a).size(), 1U);
  EXPECT_EQ(shownChildren(a)[0].get<BoxVisual>().size, (glm::vec2{30, 30}));
  EXPECT_EQ(shownChildren(panel).size(), 3U) << "b stays";

  // Cut b, paste into the twin: b itself moves; undo moves it back.
  chooseInTree(b);
  keyInTree(Key::X, primary());
  chooseInTree(twin);
  keyInTree(Key::V, primary());
  EXPECT_EQ(b.parent(), twin);
  undo();
  EXPECT_EQ(b.parent(), panel);
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{a, twin, b}));
}

TEST_F(StructureEditTest, DragsAndAltArrowsMoveAmongSiblingsAndIntoOthers) {
  chooseInTree(a);
  keyInTree(Key::Down, {.alt = true});
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{b, a}));
  keyInTree(Key::Down, {.alt = true});  // already last: nothing
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{b, a}));
  keyInTree(Key::Up, {.alt = true});
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{a, b}));

  // A drop from the tree: a into b, then b before a's old place... a after the panel.
  const flecs::entity tree = dev::entityTree(ui);
  const auto drop = [&](flecs::entity what, flecs::entity onto, TreeDropPlace place) {
    inInspector(ui, [tree, what, onto, place] {
      tree.emit<TreeItemDropped>({.key = what.id(), .target = onto.id(), .place = place});
    });
    frame();
    frame();
  };
  drop(a, b, TreeDropPlace::Inside);
  EXPECT_EQ(a.parent(), b);
  drop(a, panel, TreeDropPlace::After);
  EXPECT_EQ(a.parent(), root);
  EXPECT_EQ(shownChildren(root).back(), a);
  drop(a, b, TreeDropPlace::Before);
  EXPECT_EQ(shownChildren(panel), (std::vector<flecs::entity>{a, b}));
  drop(panel, a, TreeDropPlace::Inside);  // into its own subtree: refused
  EXPECT_EQ(panel.parent(), root);
  undo();  // the last move
  EXPECT_EQ(a.parent(), root);
}

TEST_F(StructureEditTest, ARightClickSelectsTheRowAndTheMenuOffersWhatIsAllowed) {
  chooseInTree(a);
  const flecs::entity tree = dev::entityTree(ui);
  const flecs::entity rootRow = treeRow(tree, root.id());
  ASSERT_TRUE(rootRow.is_valid());
  const glm::vec2 at = transformPoint(rootRow.get<WorldTransform2D>().matrix, rootRow.get<LayoutRect>().size * 0.5F);
  inInspector(ui, [rootRow, at] {
    ContextRequested request{.position = at};
    bubble(rootRow, request);
  });
  frame();
  frame();
  EXPECT_EQ(dev::selected(ui), root);
  const flecs::entity scroll = tree.parent();
  const ContextMenu& menu = scroll.get<ContextMenu>();
  EXPECT_TRUE(menu.open);
  ASSERT_EQ(menu.items.size(), 15U);
  EXPECT_TRUE(menu.items[0].enabled) << "Add child";
  EXPECT_FALSE(menu.items[1].enabled) << "Add instance: there is no template";
  EXPECT_FALSE(menu.items[14].enabled) << "the root cannot be deleted";
  EXPECT_FALSE(menu.items[3].enabled) << "nor duplicated";
}

// Templates in the Inspector (design note, part M): the Templates panel, what an instance
// overrides, templates from entities, and the preview in the render view.
class TemplateEditTest : public StructureEditTest {
 protected:
  void SetUp() override {
    StructureEditTest::SetUp();
    card = makeTemplate(world, "Card", LayoutContainer{.gap = 4}, BoxVisual{.color = {1, 0, 0, 1}});
    spawn(card, TextVisual{.text = "Title"}, Part{"title"});
    spawn(card, BoxVisual{.size = {30, 10}}, LayoutItem{SizeRule::fixed(30), SizeRule::fixed(10)}, Part{"bar"});
    one = instantiate(root, card);
    two = instantiate(root, card);
    part(two, "title").set<TextVisual>({.text = "Own"});
    frame();
    frame();
  }
  // Presses the Inspector's button that says `label`.
  void pressButton(const std::string& label) {
    flecs::entity found;
    dev::inspectorWindow(ui).world().each([&](flecs::entity e, const Button& button) {
      bool shown = true;  // not on a tab in the background either (other panels have a New too)
      for (flecs::entity p = e; p.is_valid() && p.id() != 0; p = p.parent()) {
        shown = shown && !p.has<Hidden>();
      }
      if (shown && button.label.is_alive() && button.label.get<TextVisual>().text == label) {
        found = e;
      }
    });
    ASSERT_TRUE(found.is_valid()) << label;
    inInspector(ui, [found] { found.emit<Click>({}); });
    frame();
    frame();
  }
  [[nodiscard]] bool says(const std::string& text) const {
    return std::ranges::any_of(inspectorTexts(), [&](const std::string& t) { return t.find(text) != std::string::npos; });
  }
  [[nodiscard]] std::vector<std::string> templateRows() const {
    std::vector<std::string> rows;
    for (const TreeItem& item : dev::templateTree(ui).get<TreeView>().items) {
      rows.push_back(item.label.substr(0, item.label.find("  #")));
    }
    return rows;
  }
  // The instance the render view shows for a template (nothing: an invalid entity).
  [[nodiscard]] flecs::entity preview() const {
    const flecs::entity holder = world.lookup("plum-dev-preview");
    flecs::entity found;
    if (holder.is_valid()) {
      holder.children([&](flecs::entity e) { found = e; });
    }
    return found;
  }

  flecs::entity card;
  flecs::entity one;
  flecs::entity two;
};

TEST_F(TemplateEditTest, AnEditOfATemplateReachesItsInstancesAndUndoTakesItBack) {
  EXPECT_THAT(templateRows(), ElementsAre("Card"));
  chooseInTree(one);
  EXPECT_TRUE(says("From template Card"));
  pressButton("Edit template");
  EXPECT_EQ(dev::selected(ui), card);
  EXPECT_TRUE(says("In template Card, 2 instances")) << "without the preview";
  EXPECT_EQ(dev::templateTree(ui).get<TreeView>().selected, std::optional<std::uint64_t>{card.id()});
  const flecs::entity tabs = dev::templateTree(ui).parent().parent().parent();
  EXPECT_EQ(tabs.get<Tabs>().selected, 1) << "the Templates tab is shown";

  chooseInTree(part(card, "title"));
  EXPECT_FALSE(says("templates")) << "the breadcrumb starts at the template";
  EXPECT_THAT(templateRows(), ElementsAre("Card", "title: Text \"Title\"", "bar: Box"));
  const flecs::entity editor = dev::detailEditor(ui, world.component<TextVisual>(), "text");
  ASSERT_TRUE(editor.is_valid());
  inInspector(ui, [editor] {
    editor.ensure<TextField>().editor.setText("Heading");
    editor.emit<TextChanged>();
  });
  frame();
  EXPECT_EQ(part(card, "title").get<TextVisual>().text, "Heading");
  EXPECT_EQ(part(one, "title").get<TextVisual>().text, "Heading") << "in the same frame";
  EXPECT_EQ(part(two, "title").get<TextVisual>().text, "Own");
  undo();
  EXPECT_EQ(part(one, "title").get<TextVisual>().text, "Title");

  // An entity of the scene: back to the entity tree.
  chooseInTree(a);
  EXPECT_EQ(tabs.get<Tabs>().selected, 0);
  EXPECT_FALSE(preview().is_valid());
}

TEST_F(TemplateEditTest, OverridesAreMarkedAndRevertedAsUndoSteps) {
  chooseInTree(part(one, "title"));
  EXPECT_FALSE(says("Own"));
  const auto shownReverts = [&] {
    int count = 0;
    dev::inspectorWindow(ui).world().each([&](flecs::entity e, const Button& button) {
      count += !e.has<Hidden>() && button.label.is_alive() && button.label.get<TextVisual>().text == "Revert" ? 1 : 0;
    });
    return count;
  };
  EXPECT_EQ(shownReverts(), 0);
  chooseInTree(part(two, "title"));
  EXPECT_EQ(shownReverts(), 1);
  pressButton("Revert");
  EXPECT_EQ(part(two, "title").get<TextVisual>().text, "Title");
  EXPECT_EQ(shownReverts(), 0);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Revert TextVisual.text");
  undo();
  frame();
  EXPECT_EQ(part(two, "title").get<TextVisual>().text, "Own");
  EXPECT_EQ(shownReverts(), 1);

  part(two, "title").ensure<TextVisual>().size = 30;
  part(two, "title").add<Interactive>();
  frame();
  frame();
  EXPECT_EQ(shownReverts(), 2);
  EXPECT_TRUE(says("added here"));
  pressButton("Revert all");
  EXPECT_FALSE(isOverridden<TextVisual>(part(two, "title"), "text"));
  EXPECT_FALSE(isOverridden<TextVisual>(part(two, "title"), "size"));
  undo();  // one step
  EXPECT_EQ(part(two, "title").get<TextVisual>().text, "Own");
  EXPECT_EQ(part(two, "title").get<TextVisual>().size, 30.0F);
}

TEST_F(TemplateEditTest, StructureEditsOfATemplateReachItsInstances) {
  const flecs::entity title = part(card, "title");
  const flecs::entity bar = part(card, "bar");
  chooseInTree(card);
  choose({0, 1});  // Add child > Box, in the menu of either tree
  ASSERT_EQ(shownChildren(card).size(), 3U);
  EXPECT_EQ(shownChildren(one).size(), 3U);
  EXPECT_TRUE(dev::selected(ui).has(flecs::Prefab));
  undo();
  EXPECT_EQ(shownChildren(one).size(), 2U);

  chooseInTree(bar);
  keyInTree(Key::Up, {.alt = true});
  EXPECT_EQ(shownChildren(card), (std::vector<flecs::entity>{bar, title}));
  EXPECT_EQ(shownChildren(one)[0], part(one, "bar"));
  keyInTree(Key::D, primary());
  EXPECT_TRUE(part(one, "bar2").is_valid()) << "a name of its own";
  keyInTree(Key::Delete);
  EXPECT_FALSE(part(one, "bar2").is_valid());
  chooseInTree(title);
  keyInTree(Key::Delete);
  EXPECT_FALSE(part(one, "title").is_valid());
  undo();
  EXPECT_EQ(part(one, "title").get<TextVisual>().text, "Title");

  // Copies go both ways between the scene and a template, moves do not.
  chooseInTree(a);
  keyInTree(Key::C, primary());
  chooseInTree(card);
  keyInTree(Key::V, primary());
  EXPECT_EQ(shownChildren(one).size(), 3U);
  chooseInTree(a);
  keyInTree(Key::X, primary());
  chooseInTree(card);
  keyInTree(Key::V, primary());
  EXPECT_EQ(a.parent(), panel);
  // A template copied into the scene is an instance; into itself nothing.
  chooseInTree(card);
  keyInTree(Key::C, primary());
  keyInTree(Key::V, primary());
  EXPECT_EQ(shownChildren(card).size(), 3U);
  chooseInTree(panel);
  keyInTree(Key::V, primary());
  EXPECT_EQ(templateOf(shownChildren(panel).back()), card);
  // Add instance > Card.
  choose({1, 0});
  EXPECT_EQ(templateOf(dev::selected(ui)), card);
}

TEST_F(TemplateEditTest, ASelectionBecomesATemplateAndUndoMakesItPlainAgain) {
  int clicks = 0;
  panel.observe([&](Click&) { ++clicks; });
  chooseInTree(panel);
  choose({11});  // Make template
  const flecs::entity made = dev::selected(ui);
  ASSERT_TRUE(made.has<Template>());
  EXPECT_EQ(std::string{made.name().c_str()}, "Column");
  EXPECT_EQ(templateOf(panel), made);
  EXPECT_THAT(templateRows(), ElementsAre("Card", "Column"));
  panel.emit<Click>({});
  EXPECT_EQ(clicks, 1);
  chooseInTree(panel);
  choose({12});  // Edit template
  EXPECT_EQ(dev::selected(ui), made);
  undo();
  EXPECT_FALSE(templateOf(panel).is_valid());
  EXPECT_FALSE(a.has<InstanceOf>());
  EXPECT_FALSE(findTemplate(world, "Column").is_valid());
  redo();
  EXPECT_EQ(templateOf(panel), made);
  EXPECT_EQ(findTemplate(world, "Column"), made);
}

TEST_F(TemplateEditTest, TemplatesAreMadeNamedDuplicatedAndDeleted) {
  chooseInTree(card);
  pressButton("New");
  const flecs::entity fresh = dev::selected(ui);
  EXPECT_THAT(templateRows(), ElementsAre("Card", "Template"));
  chooseInTree(fresh);
  choose({1, 0});  // an instance of Card in it
  EXPECT_EQ(templateOf(dev::selected(ui)), card);
  chooseInTree(card);
  pressButton("Delete");
  EXPECT_TRUE(says("Template uses Card"));
  EXPECT_TRUE(findTemplate(world, "Card").is_valid());

  // Renaming, by the name field.
  chooseInTree(fresh);
  const auto rename = [&](const std::string& name) {
    flecs::entity field;
    dev::inspectorWindow(ui).world().each([&](flecs::entity e, const TextField& f) {
      // On the tree's page: the Theme panel has a name field too.
      field = f.placeholder == "Name" && e.parent() == dev::templateTree(ui).parent().parent() ? e : field;
    });
    inInspector(ui, [field, name] {
      field.ensure<TextField>().editor.setText(name);
      field.emit<TextSubmitted>();
    });
    frame();
    frame();
  };
  rename("Card");
  EXPECT_TRUE(says("Not a free name"));
  rename("Tool bar");
  EXPECT_EQ(std::string{fresh.name().c_str()}, "Template");
  rename("Toolbar");
  EXPECT_EQ(findTemplate(world, "Toolbar"), fresh);
  undo();
  EXPECT_EQ(findTemplate(world, "Template"), fresh);
  redo();

  pressButton("Duplicate");
  EXPECT_THAT(templateRows(), ElementsAre("Card", "Toolbar", "<Card> Column", "Toolbar2"));
  pressButton("Delete");
  chooseInTree(fresh);
  pressButton("Delete");
  chooseInTree(card);
  pressButton("Delete");
  EXPECT_THAT(templateRows(), ElementsAre());
  EXPECT_FALSE(templateOf(one).is_valid());
  EXPECT_TRUE(one.is_alive());
  undo();
  EXPECT_EQ(templateOf(one), card);
  writeField<TextVisual>(part(card, "title"), "text", "\"Back\"");
  frame();
  EXPECT_EQ(part(one, "title").get<TextVisual>().text, "Back");
}

TEST_F(TemplateEditTest, ADeletedTemplatesNameTakenMeanwhileGetsANumber) {
  chooseInTree(card);
  pressButton("Delete");
  const flecs::entity other = makeTemplate(world, "Card");
  ASSERT_TRUE(other.is_valid());
  undo();
  EXPECT_EQ(std::string{card.name().c_str()}, "Card2");
  EXPECT_EQ(findTemplate(world, "Card"), other);
}

TEST_F(TemplateEditTest, TheRenderViewShowsAnInstanceWhoseHandlesEditTheTemplate) {
  int runs = 0;
  struct Parts {
    PartRef gone{"gone"};
  };
  behavior<Parts>(world, "b", [&](flecs::entity, const Parts&) { ++runs; });
  card.set<Behaviors>({{"b"}}).set<Persist>({"card"});
  templateChanged(card);
  const flecs::entity bar = part(card, "bar");
  chooseInTree(bar);
  EXPECT_TRUE(says("needs the part \"gone\"")) << "problems of the template";
  const flecs::entity shown = preview();
  ASSERT_TRUE(shown.is_valid());
  EXPECT_EQ(templateOf(shown), card);
  EXPECT_FALSE(shown.has<Persist>());
  EXPECT_FALSE(shown.has<BehaviorErrors>());
  EXPECT_FALSE(dev::handlePosition(ui, dev::Handle::Right).has_value()) << "it is not in the application";
  ASSERT_TRUE(dev::renderViewTransform(ui).has_value());
  const std::optional<glm::vec2> right = dev::renderViewHandlePosition(ui, dev::Handle::Right);
  ASSERT_TRUE(right.has_value());
  const float zoom = (*dev::renderViewTransform(ui))[0][0];

  const flecs::entity view = dev::renderView(ui);
  const auto hold = [&](glm::vec2 at, bool released) {
    inInspector(ui, [view, at, released] { view.emit<PointerHeld>({.position = at, .released = released}); });
    frame();
  };
  hold(*right, false);
  hold(*right + glm::vec2{10.0F * zoom, 0}, false);
  EXPECT_EQ(part(shown, "bar").get<LayoutItem>().width.value, 40.0F) << "while dragging";
  EXPECT_EQ(bar.get<LayoutItem>().width.value, 30.0F);
  hold(*right + glm::vec2{10.0F * zoom, 0}, true);
  frame();
  EXPECT_EQ(dev::selected(ui), bar);
  EXPECT_EQ(bar.get<LayoutItem>().width.value, 40.0F);
  EXPECT_EQ(part(one, "bar").get<LayoutItem>().width.value, 40.0F);
  EXPECT_EQ(part(shown, "bar").get<LayoutItem>().width.value, 40.0F);
  EXPECT_FALSE(isOverridden<LayoutItem>(part(shown, "bar"), "width"));
  undo();
  frame();
  EXPECT_EQ(part(one, "bar").get<LayoutItem>().width.value, 30.0F);
  EXPECT_EQ(part(shown, "bar").get<LayoutItem>().width.value, 30.0F);
  EXPECT_EQ(runs, 0);

  // Closing the Inspector takes the preview away.
  dev::setEnabled(ui, false);
  frame();
  frame();
  EXPECT_FALSE(preview().is_valid());
}

TEST_F(TemplateEditTest, ThePreviewIsAsLargeAsItsContentAndEachTemplateIsFitted) {
  const auto zoom = [&] { return (*dev::renderViewTransform(ui))[0][0]; };
  // Without a LayoutItem, and one that grows: in the application a container around them
  // gives them their size; the preview must not fill the window (800 x 600) with them.
  const flecs::entity bare = makeTemplate(world, "Bare", LayoutContainer{.padding = {5, 5, 5, 5}}, BoxVisual{});
  spawn(bare, LayoutItem{SizeRule::fixed(40), SizeRule::fixed(20)}, BoxVisual{});
  const flecs::entity growing = makeTemplate(world, "Growing", LayoutContainer{}, BoxVisual{},
                                             LayoutItem{SizeRule::grow(), SizeRule::grow()});
  spawn(growing, LayoutItem{SizeRule::fixed(40), SizeRule::fixed(20)}, BoxVisual{});
  chooseInTree(bare);
  EXPECT_EQ(preview().get<LayoutRect>().size, glm::vec2(50, 30));
  const float fitted = zoom();
  EXPECT_GT(fitted, 1.0F);
  chooseInTree(growing);
  EXPECT_EQ(preview().get<LayoutRect>().size, glm::vec2(40, 20));

  // Zoomed out by hand; the next template is fitted, and the first again after it.
  const flecs::entity view = dev::renderView(ui);
  inInspector(ui, [view] {
    WheelTurned wheel{.steps = {0, -10}, .position = {400, 400}, .local = {}, .modifiers = {.control = true}};
    view.emit<WheelTurned>(wheel);
  });
  frame();
  ASSERT_LT(zoom(), 1.0F);
  chooseInTree(bare);
  EXPECT_FLOAT_EQ(zoom(), fitted);

  // Not laid out: as large as its visual says.
  const flecs::entity box = makeTemplate(world, "Box", BoxVisual{.size = {60, 30}}, Transform2D{});
  chooseInTree(box);
  EXPECT_FALSE(preview().has<LayoutRect>());
  EXPECT_GT(zoom(), 1.0F);
}

struct Score {
  int points{0};
};
struct Lives {
  int count{3};
};

TEST_F(DevModeTest, TheAddComponentListIsGroupedByWhatTheComponentsAreFor) {
  reflect<Score>(world, ComponentRole::Editable, "Gameplay").member(&Score::points, "points");
  reflect<Lives>(world).member(&Lives::count, "count");
  const flecs::entity box = spawn(root, Transform2D{.position = {100, 100}}, BoxVisual{.size = {30, 30}});
  dev::setEnabled(ui, true);
  dev::select(ui, box);
  frame();
  frame();
  const flecs::entity add =
      findInInspector<Dropdown>(ui, [](const Dropdown& d) { return d.placeholder == "Add component"; });
  ASSERT_TRUE(add.is_valid());
  const Dropdown& list = add.get<Dropdown>();
  std::vector<std::string> captions;
  for (const DropdownGroup& group : list.groups) {
    captions.push_back(group.label);
  }
  // The engine's groups in their order, then the application's, then those without a group.
  std::vector<std::string> expected(engineComponentGroups().begin(), engineComponentGroups().end());
  expected.emplace_back("Gameplay");
  expected.emplace_back("Application");
  EXPECT_EQ(captions, expected);
  const auto optionAt = [&](std::string_view caption, int offset) {
    const auto group = std::ranges::find(list.groups, caption, &DropdownGroup::label);
    return list.options[static_cast<std::size_t>(group->first + offset)];
  };
  EXPECT_EQ(optionAt("Placement", 0), "ClipsChildren") << "by name within a group";
  EXPECT_THAT(optionAt("Gameplay", 0), ::testing::HasSubstr("Score"));
  EXPECT_THAT(optionAt("Application", 0), ::testing::HasSubstr("Lives"));
  EXPECT_THAT(list.options, ::testing::Not(::testing::Contains("BoxVisual"))) << "the box has one";
}

TEST_F(DevModeTest, TheBreadcrumbSelectsAnAncestor) {
  const flecs::entity panel = spawn(root, Transform2D{.position = {100, 100}}, BoxVisual{.size = {200, 100}});
  const flecs::entity box = spawn(panel, Transform2D{}, BoxVisual{.size = {20, 20}});
  dev::setEnabled(ui, true);
  dev::select(ui, box);
  frame();
  frame();
  const flecs::entity crumb =
      findInInspector<Tooltip>(ui, [&](const Tooltip& t) { return t.text == dev::entityLabel(panel); });
  ASSERT_TRUE(crumb.is_valid());
  inInspector(ui, [crumb] { crumb.emit<Click>({}); });
  frame();
  EXPECT_EQ(dev::selected(ui), panel);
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
