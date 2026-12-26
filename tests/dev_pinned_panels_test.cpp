// SPDX-License-Identifier: MPL-2.0
// Details and render views that stay on an entity while others are selected.
#if PLUM_DEV_TOOLS

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "plum/dev/inspector_parts.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/settings/settings_store.hpp"
#include "dev_mode_fixture.hpp"
#include "entity_tree.hpp"
#include "handles.hpp"
#include "panel_parts.hpp"
#include "tree_edit.hpp"

namespace plum {
namespace {

using dev::PinKind;
using ::testing::IsEmpty;
using ::testing::SizeIs;
using testing_support::DevModeTest;
using testing_support::inInspector;

class PinnedPanelsTest : public DevModeTest {
 protected:
  void SetUp() override {
    DevModeTest::SetUp();
    ui.setSettings(&store, "window/main");
    dev::setEnabled(ui, true);
    settle();
    system.made.front()->setSize({1500, 800});  // room for panels beside each other
    settle();
  }
  void settle() {
    for (int i = 0; i < 4; ++i) {
      frame();
    }
  }
  void select(flecs::entity e) {
    dev::select(ui, e);
    settle();
  }
  void pin(flecs::entity e, PinKind kind) {
    dev::pin(ui, e, kind);
    settle();
  }
  [[nodiscard]] flecs::entity page(flecs::entity e, PinKind kind) const {
    for (const dev::PinnedPanel& pinned : dev::pinned(ui)) {
      if (pinned.entity == e && pinned.kind == kind) {
        return pinned.page;
      }
    }
    return {};
  }
  // The button that says `label` in `page`; invalid when it is hidden.
  [[nodiscard]] static flecs::entity button(flecs::entity page, std::string_view label) {
    flecs::entity found;
    page.world().each([&](flecs::entity e, const Button& b) {
      if (b.label.is_alive() && b.label.get<TextVisual>().text == label && dev::isShown(e)) {
        for (flecs::entity p = e; p.id() != 0; p = p.parent()) {
          found = p == page ? e : found;
        }
      }
    });
    return found;
  }
  void press(flecs::entity page, std::string_view label) {
    const flecs::entity at = button(page, label);
    ASSERT_TRUE(at.is_valid()) << label;
    inInspector(ui, [at] { at.emit<Click>({}); });
    settle();
  }
  [[nodiscard]] static bool says(flecs::entity page, std::string_view text) {
    bool found = false;
    page.world().each([&](flecs::entity e, const TextVisual& visual) {
      if (visual.text.contains(text) && dev::isShown(e)) {
        for (flecs::entity p = e; p.id() != 0; p = p.parent()) {
          found = found || p == page;
        }
      }
    });
    return found;
  }
  // The page with the panel that follows the selection.
  [[nodiscard]] flecs::entity mainPage(std::string_view key) const {
    flecs::entity found;
    dev::inspectorWindow(ui).world().each([&](flecs::entity stack, const Tabs& tabs) {
      std::vector<flecs::entity> pages;
      stack.children([&](flecs::entity c) {
        if (c.has<Transform2D>() && !c.has<TabBar>() && !c.has<Floating>()) {
          pages.push_back(c);
        }
      });
      for (std::size_t i = 0; i < tabs.labels.size() && i < pages.size(); ++i) {
        found = tabKey(tabs, i) == key ? pages[i] : found;
      }
    });
    return found;
  }
  [[nodiscard]] int previews() const {
    int count = 0;
    if (const flecs::entity all = world.lookup(dev::kPreviewName); all.is_valid()) {
      all.children([&](flecs::entity) { ++count; });
    }
    return count;
  }
  void clickAt(glm::vec2 at) {
    system.made.front()->pointerState = {.position = at, .primaryDown = true, .inside = true};
    frame();
    system.made.front()->pointerState = {.position = at, .inside = true};
    frame();
    settle();
  }

  // The lists at the top left, the render view below them, the details right of both.
  void expectDefaultPlaces() const {
    const auto at = [](flecs::entity e) { return glm::vec2{e.get<WorldTransform2D>().matrix[2]}; };
    const flecs::entity lists = mainPage("entities");
    const flecs::entity render = mainPage("render");
    const flecs::entity details = mainPage("details");
    EXPECT_NEAR(at(render).x, at(lists).x, 1.0F);
    EXPECT_GT(at(render).y, at(lists).y);
    EXPECT_GT(at(details).x, at(lists).x);
    EXPECT_NEAR(at(details).y, at(lists).y, 1.0F);
    EXPECT_NEAR(at(details).y + details.get<LayoutRect>().size.y, at(render).y + render.get<LayoutRect>().size.y, 1.0F);
  }

  SettingsStore store;
  int writes{0};  // of the test's own editor
  flecs::entity a = spawn(root, Transform2D{.position = {100, 100}}, BoxVisual{.size = {40, 40}});
  flecs::entity b = spawn(root, Transform2D{.position = {300, 100}}, BoxVisual{.size = {60, 30}});
};

TEST_F(PinnedPanelsTest, PinnedDetailsStayWhileOthersAreSelected) {
  select(a);
  press(mainPage("details"), "Pin");
  ASSERT_THAT(dev::pinned(ui), SizeIs(1));
  const flecs::entity pinned = page(a, PinKind::Details);
  ASSERT_TRUE(pinned.is_valid());
  EXPECT_NE(pinned.parent(), mainPage("details").parent()) << "beside it, both show";
  EXPECT_TRUE(dev::isShown(pinned));
  EXPECT_TRUE(dev::isShown(mainPage("details")));
  EXPECT_FALSE(button(pinned, "Pin").is_valid());
  EXPECT_FALSE(button(pinned, "\u2190").is_valid()) << "back and forward are the selection's";
  select(b);
  const flecs::entity box = world.component<BoxVisual>();
  EXPECT_EQ(dev::detailEditor(ui, box, "size.x").get<NumberField>().value, 60.0F);
  const flecs::entity editor = dev::detailEditor(ui, box, "size.x", a);
  ASSERT_TRUE(editor.is_valid());
  EXPECT_EQ(editor.get<NumberField>().value, 40.0F);

  // An edit there is its entity's, and can be undone.
  inInspector(ui, [editor] {
    editor.ensure<NumberField>().value = 70;
    editor.emit<ValueChanged>({70});
  });
  settle();
  EXPECT_EQ(a.get<BoxVisual>().size.x, 70.0F);
  EXPECT_EQ(b.get<BoxVisual>().size.x, 60.0F);
  EXPECT_EQ(dev::selected(ui), b);
  EXPECT_FALSE(button(pinned, "Undo").is_valid()) << "one pair for the whole window";
  press(dev::inspectorWindow(ui), "Undo");
  EXPECT_EQ(a.get<BoxVisual>().size.x, 40.0F);

  press(pinned, "Unpin");
  EXPECT_THAT(dev::pinned(ui), IsEmpty());
  EXPECT_FALSE(pinned.is_alive());
  EXPECT_TRUE(dev::isShown(mainPage("details")));
}

// Two details need more room than the Inspector's first size gives them; two render views do not.
TEST_F(PinnedPanelsTest, WhereTwoDetailsDoNotFitThePinnedOnesAreATabBehind) {
  system.made.front()->setSize({760, 680});
  settle();
  select(a);
  pin(a, PinKind::Details);
  pin(b, PinKind::Details);
  EXPECT_EQ(page(a, PinKind::Details).parent(), mainPage("details").parent());
  EXPECT_EQ(page(b, PinKind::Details).parent(), mainPage("details").parent());
  EXPECT_TRUE(dev::isShown(mainPage("details"))) << "it stays in front";
  pin(a, PinKind::Render);
  EXPECT_NE(page(a, PinKind::Render).parent(), mainPage("render").parent());
  pin(b, PinKind::Render);
  EXPECT_EQ(page(b, PinKind::Render).parent(), mainPage("render").parent()) << "room for one pin only";
  // The headers and all below them stay in their panes.
  const auto right = [](flecs::entity e) { return e.get<WorldTransform2D>().matrix[2].x + e.get<LayoutRect>().size.x; };
  for (const flecs::entity shown : {mainPage("render"), page(a, PinKind::Render)}) {
    shown.world().each([&](flecs::entity e, const Button&) {
      if (dev::isShown(e) && button(shown, e.get<Button>().label.get<TextVisual>().text) == e) {
        EXPECT_LE(right(e), right(shown) + 0.5F);
      }
    });
  }
}

TEST_F(PinnedPanelsTest, ABreadcrumbInPinnedDetailsMovesTheSelectionOnly) {
  const flecs::entity inner = spawn(a, Transform2D{}, BoxVisual{.size = {5, 5}});
  pin(inner, PinKind::Details);
  select(b);
  press(page(inner, PinKind::Details), dev::crumbLabel(a));
  EXPECT_EQ(dev::selected(ui), a);
  EXPECT_TRUE(says(page(inner, PinKind::Details), dev::entityLabel(inner)));
}

TEST_F(PinnedPanelsTest, APinnedRenderViewKeepsItsRootAndSelectsByClicks) {
  const flecs::entity turned =
      spawn(a, Transform2D{.position = {10, 0}, .rotation = 0.6F}, BoxVisual{.size = {14, 6}});
  pin(a, PinKind::Render);
  select(b);
  EXPECT_FALSE(dev::renderViewHandlePosition(ui, dev::Handle::Rotate, a)) << "the selection is not in it";
  const std::optional<glm::mat3> view = dev::renderViewTransform(ui, a);
  ASSERT_TRUE(view);

  // The turned box near its end, where it is drawn in the pinned view.
  clickAt(transformPoint(*view * turned.get<WorldTransform2D>().matrix, {6, 0}));
  EXPECT_EQ(dev::selected(ui), turned);
  EXPECT_EQ(dev::renderViewTransform(ui, a), view) << "still the whole of a";
  EXPECT_TRUE(dev::renderViewHandlePosition(ui, dev::Handle::Rotate, a));
  EXPECT_TRUE(dev::renderViewHandlePosition(ui, dev::Handle::Rotate)) << "the other view follows the selection";
  EXPECT_FALSE(button(page(a, PinKind::Render), "Show the selection").is_valid());
  select(b);
  EXPECT_EQ(dev::renderViewTransform(ui, a), view);
}

TEST_F(PinnedPanelsTest, EachPinnedTemplateHasAPreviewOfItsOwn) {
  const flecs::entity card = makeTemplate(world, "Card", LayoutContainer{.gap = 4});
  spawn(card, BoxVisual{.size = {30, 10}}, LayoutItem{SizeRule::fixed(30), SizeRule::fixed(10)}, Part{"bar"});
  const flecs::entity red = makeVariant(world, "Red", card);
  pin(part(card, "bar"), PinKind::Render);
  EXPECT_TRUE(page(card, PinKind::Render).is_valid()) << "the template as a whole";
  pin(red, PinKind::Render);
  select(a);
  EXPECT_EQ(previews(), 2);
  EXPECT_TRUE(dev::applicationInstances(card).empty()) << "previews do not count";
  EXPECT_TRUE(dev::renderViewTransform(ui, red)) << "beside each other";
  EXPECT_TRUE(dev::renderViewTransform(ui, card));
  dev::unpin(ui, red, PinKind::Render);
  settle();
  EXPECT_EQ(previews(), 1);
  EXPECT_TRUE(dev::renderViewTransform(ui, card));
  dev::unpin(ui, card, PinKind::Render);
  settle();
  EXPECT_EQ(previews(), 0);
}

TEST_F(PinnedPanelsTest, PinningTwiceBringsTheTabToTheFront) {
  pin(a, PinKind::Details);
  pin(b, PinKind::Details);
  const flecs::entity stack = page(a, PinKind::Details).parent();
  ASSERT_TRUE(dockTab(page(b, PinKind::Details).parent(), 0, stack, DockSide::Center));
  settle();
  EXPECT_FALSE(dev::isShown(page(a, PinKind::Details)));
  pin(a, PinKind::Details);
  EXPECT_THAT(dev::pinned(ui), SizeIs(2));
  EXPECT_TRUE(dev::isShown(page(a, PinKind::Details)));
}

// Each pin has a pane of its own beside the panel that follows the selection, all as wide.
TEST_F(PinnedPanelsTest, PinsStandBesideEachOther) {
  const flecs::entity c = spawn(root, Transform2D{}, BoxVisual{.size = {10, 10}});
  const float lists = mainPage("entities").parent().get<LayoutRect>().size.x;
  for (const flecs::entity e : {a, b, c}) {
    pin(e, PinKind::Render);
  }
  const float width = mainPage("render").parent().get<LayoutRect>().size.x;
  for (const flecs::entity e : {a, b, c}) {
    const flecs::entity stack = page(e, PinKind::Render).parent();
    EXPECT_EQ(stack.get<Tabs>().labels.size(), 1U);
    EXPECT_NEAR(stack.get<LayoutRect>().size.x, width, 1.0F);
  }
  EXPECT_NEAR(mainPage("entities").parent().get<LayoutRect>().size.x, lists, 1.0F) << "the rest keeps its width";
}

TEST_F(PinnedPanelsTest, APinDoesNotGoIntoTheWindowOfAnother) {
  pin(a, PinKind::Render);
  const flecs::entity window = detachTab(page(a, PinKind::Render).parent(), 0, {900, 100});
  settle();
  pin(b, PinKind::Render);
  EXPECT_EQ(windowRootOf(page(a, PinKind::Render)), window);
  EXPECT_EQ(windowRootOf(page(b, PinKind::Render)), dev::inspectorWindow(ui));
  EXPECT_NE(page(b, PinKind::Render).parent(), mainPage("render").parent());
}

// A panel's window closes: the panel is back where it was, not among the lists.
TEST_F(PinnedPanelsTest, ClosedPanelsGoBackToTheirPlaces) {
  using Keys = std::vector<std::string_view>;
  for (const Keys& torn : {Keys{"details"}, Keys{"render"}, Keys{"details", "render"}, Keys{"render", "details"}}) {
    SCOPED_TRACE(::testing::PrintToString(torn));
    const std::size_t made = system.made.size();
    detachTab(mainPage(torn.front()).parent(), 0, {900, 100});
    settle();
    if (torn.size() == 2) {  // both in one window
      ASSERT_TRUE(dockTab(mainPage(torn[1]).parent(), 0, mainPage(torn[0]).parent(), DockSide::Bottom));
      settle();
    }
    system.made.at(made)->closeRequested = true;
    frame();
    for (int i = 0; i < 10 && UiSystem::nextFrameIn(world) < 0.05F; ++i) {  // as a program that waits
      frame();
    }
    EXPECT_TRUE(system.destroyed());
    const flecs::entity details = mainPage("details");
    const flecs::entity render = mainPage("render");
    EXPECT_EQ(windowRootOf(details), dev::inspectorWindow(ui));
    EXPECT_EQ(windowRootOf(render), dev::inspectorWindow(ui));
    EXPECT_EQ(mainPage("entities").parent().get<Tabs>().labels.size(), 4U);
    EXPECT_TRUE(dev::isShown(mainPage("entities")));
    settle();
    expectDefaultPlaces();
  }
}

TEST_F(PinnedPanelsTest, TheDetailsHaveTheFullHeightAndTheRenderViewIsBelowTheLists) {
  expectDefaultPlaces();
  system.made.front()->setSize({760, 680});  // the size it opens with
  settle();
  expectDefaultPlaces();
  EXPECT_GT(mainPage("details").get<LayoutRect>().size.y, 550.0F);
}

TEST_F(PinnedPanelsTest, AnArrangementSavedBeforeIsKept) {
  // As it was up to 0.2: the render view below the details.
  ASSERT_TRUE(dockTab(mainPage("render").parent(), 0, mainPage("details").parent(), DockSide::Bottom));
  settle();
  dev::setEnabled(ui, false);
  settle();
  dev::setEnabled(ui, true);
  settle();
  const auto at = [](flecs::entity e) { return glm::vec2{e.get<WorldTransform2D>().matrix[2]}; };
  EXPECT_NEAR(at(mainPage("render")).x, at(mainPage("details")).x, 1.0F);
  EXPECT_GT(at(mainPage("render")).y, at(mainPage("details")).y);
}

// A window torn off has no Undo button of its own, but the keys.
TEST_F(PinnedPanelsTest, TheUndoAndTrailKeysWorkInATornOffWindow) {
  select(a);
  select(b);
  const flecs::entity stack = mainPage("details").parent();
  inInspector(ui, [stack] { stack.parent().parent().emit<TabDetachRequested>({.index = 0, .screenPosition = {900, 100}, .tabs = stack}); });
  settle();
  ASSERT_EQ(system.made.size(), 2U);
  const flecs::entity editor = dev::detailEditor(ui, world.component<BoxVisual>(), "size.x");
  inInspector(ui, [editor] {
    editor.ensure<NumberField>().value = 70;
    editor.emit<ValueChanged>({70});
  });
  settle();
  ASSERT_EQ(b.get<BoxVisual>().size.x, 70.0F);
  const KeyModifiers primary = shortcutStyleOf(world) == ShortcutStyle::Mac ? KeyModifiers{.super = true} : KeyModifiers{.control = true};
  const auto press = [&](Key key) {
    system.made[1]->events = {KeyEvent{.key = key, .action = KeyAction::Press, .modifiers = primary}};
    frame();
    system.made[1]->events.clear();
    settle();
  };
  system.made[0]->hasFocus = false;
  press(Key::Z);
  EXPECT_EQ(b.get<BoxVisual>().size.x, 60.0F);
  press(Key::LeftBracket);
  EXPECT_EQ(dev::selected(ui), a);
}

// A torn-off window takes other tabs beside its own, and what it covers takes none.
TEST_F(PinnedPanelsTest, TabsDockInATornOffWindow) {
  const flecs::entity window = detachTab(mainPage("details").parent(), 0, {900, 300});
  settle();
  testing_support::FakeWindow& inspector = *system.made[0];
  testing_support::FakeWindow& torn = *system.made[1];
  torn.setSize({500, 400});
  torn.place = inspector.place + glm::vec2{20, 40};  // over the lists
  inspector.hasFocus = false;
  settle();

  // The Render tab from the Inspector's window to the right edge of the torn-off one.
  const flecs::entity stack = mainPage("render").parent();
  flecs::entity tab;
  stack.world().each([&](flecs::entity e, const Tab&) { tab = e.parent().parent() == stack ? e : tab; });
  ASSERT_TRUE(tab.is_valid());
  const auto middle = [](flecs::entity e) {
    return transformPoint(e.get<WorldTransform2D>().matrix, e.get<LayoutRect>().size * 0.5F);
  };
  const glm::vec2 from = middle(tab);
  const flecs::entity target = mainPage("details").parent();
  const glm::vec2 edge = transformPoint(target.get<WorldTransform2D>().matrix, target.get<LayoutRect>().size * glm::vec2{0.95F, 0.5F});
  const glm::vec2 to = torn.place + edge - inspector.place;
  const auto pointer = [&](glm::vec2 at, bool down) {
    inspector.pointerState = {.position = at, .primaryDown = down, .inside = true};
    frame();
  };
  pointer(from, true);
  pointer(from + glm::vec2{0, 20}, true);
  pointer(to, true);
  pointer(to, true);
  bool preview = false;
  window.world().each([&](flecs::entity e, const BorderVisual&) {
    preview = preview || (e.has<DockPreview>() && !e.has<Hidden>() && windowRootOf(e) == window);
  });
  EXPECT_TRUE(preview) << "shows where it would go";
  pointer(to, false);
  settle();
  EXPECT_EQ(windowRootOf(mainPage("render")), window);
  EXPECT_NE(mainPage("render").parent(), mainPage("details").parent()) << "beside it";
  EXPECT_TRUE(dev::isShown(mainPage("render")));
  EXPECT_TRUE(dev::isShown(mainPage("details")));
  // One of them taken out again: the window stays with the other.
  ASSERT_TRUE(dockTab(mainPage("details").parent(), 0, mainPage("entities").parent(), DockSide::Right));
  settle();
  EXPECT_TRUE(window.is_alive());
  EXPECT_EQ(windowRootOf(mainPage("render")), window);
  ASSERT_TRUE(dockTab(mainPage("render").parent(), 0, mainPage("details").parent(), DockSide::Bottom));
  settle();
  EXPECT_FALSE(window.is_alive());
}

TEST_F(PinnedPanelsTest, ClosingATornOffWindowUnpins) {
  pin(a, PinKind::Details);
  const flecs::entity window = detachTab(page(a, PinKind::Details).parent(), 0, {900, 100});
  ASSERT_TRUE(window.is_valid());
  settle();
  ASSERT_EQ(system.made.size(), 2U);
  EXPECT_TRUE(says(page(a, PinKind::Details), dev::entityLabel(a)));
  system.made[1]->closeRequested = true;
  settle();
  EXPECT_THAT(dev::pinned(ui), IsEmpty());
  EXPECT_FALSE(window.is_alive());
  EXPECT_TRUE(mainPage("details").is_valid());
}

TEST_F(PinnedPanelsTest, ADeletedEntityComesBackWithUndo) {
  pin(a, PinKind::Details);
  pin(a, PinKind::Render);
  dev::StructureEditor editor{*dev::undoStack(ui), writes};
  ASSERT_TRUE(editor.remove(a));
  settle();
  EXPECT_TRUE(says(page(a, PinKind::Details), "Deleted: "));
  EXPECT_TRUE(says(page(a, PinKind::Render), "Deleted"));
  EXPECT_FALSE(dev::renderViewTransform(ui, a));
  dev::undoStack(ui)->undo();
  settle();
  EXPECT_FALSE(says(page(a, PinKind::Details), "Deleted: "));
  EXPECT_TRUE(dev::detailEditor(ui, world.component<BoxVisual>(), "size.x", a).is_valid());
  EXPECT_TRUE(dev::renderViewTransform(ui, a));
  // For good, by the application.
  a.destruct();
  settle();
  EXPECT_TRUE(says(page(a, PinKind::Details), "Deleted: "));
  press(page(a, PinKind::Render), "Unpin");
  EXPECT_THAT(dev::pinned(ui), SizeIs(1));
}

TEST_F(PinnedPanelsTest, PinsOutliveTheWindowAndKeepTheirPlace) {
  pin(a, PinKind::Details);
  pin(b, PinKind::Render);
  ASSERT_TRUE(dockTab(page(a, PinKind::Details).parent(), 0, mainPage("entities").parent(), DockSide::Bottom));
  settle();
  dev::setEnabled(ui, false);
  settle();
  ASSERT_THAT(dev::pinned(ui), SizeIs(2));
  EXPECT_FALSE(page(a, PinKind::Details).is_valid());
  dev::setEnabled(ui, true);
  settle();
  EXPECT_TRUE(dev::detailEditor(ui, world.component<BoxVisual>(), "size.x", a).is_valid());
  EXPECT_TRUE(dev::renderViewTransform(ui, b));
  EXPECT_EQ(page(a, PinKind::Details).parent().parent(), mainPage("entities").parent().parent()) << "below the tree";

  // Another run: its layout names pins that are no more.
  flecs::world other;
  UiSystem otherUi{other};
  otherUi.setWindowSystem(&system, &mainWindow);
  otherUi.setSettings(&store, "window/main");
  const flecs::entity otherRoot = other.entity().set<Transform2D>({});
  dev::setEnabled(otherUi, true);
  for (int i = 0; i < 4; ++i) {
    otherUi.update(otherRoot, {}, renderer);
  }
  EXPECT_THAT(dev::pinned(otherUi), IsEmpty());
  int stacks = 0;
  dev::inspectorWindow(otherUi).world().each([&](const Tabs& tabs) {
    ++stacks;
    EXPECT_FALSE(tabs.labels.empty());
  });
  EXPECT_EQ(stacks, 3);
}

TEST_F(PinnedPanelsTest, AnInstanceChosenInPinnedDetailsIsOutlinedUntilSomethingIsSelected) {
  const flecs::entity card = makeTemplate(world, "Card", LayoutContainer{.gap = 4}, BoxVisual{.size = {30, 10}});
  const flecs::entity one = instantiate(root, card);
  pin(card, PinKind::Details);
  const flecs::entity pinned = page(card, PinKind::Details);
  flecs::entity header;
  pinned.world().each([&](flecs::entity e, const TextVisual& text) {
    if (text.text == "Instances (1)" && dev::isShown(e)) {
      header = e.parent().parent();
    }
  });
  ASSERT_TRUE(header.is_valid());
  inInspector(ui, [header] { header.emit<Click>({}); });
  settle();
  const auto clickRow = [&] {
    flecs::entity row;
    pinned.world().each([&](flecs::entity e, const ListRow& r) { row = r.key == one.id() && dev::isShown(e) ? e : row; });
    ASSERT_TRUE(row.is_valid());
    inInspector(ui, [row] { row.emit<Click>({}); });
    settle();
  };
  const auto outlined = [&] { return dev::handlePosition(ui, dev::Handle::Move); };
  clickRow();
  const std::optional<glm::vec2> onInstance = outlined();
  ASSERT_TRUE(onInstance);
  EXPECT_FALSE(dev::selected(ui).is_valid());
  select(b);
  EXPECT_NE(outlined(), onInstance) << "the selection again";
  clickRow();  // the row chosen already
  EXPECT_EQ(outlined(), onInstance);
}

TEST_F(PinnedPanelsTest, TheTreesMenuPins) {
  select(b);
  const flecs::entity scroll = dev::entityTree(ui).parent();
  for (const int row : {15, 16}) {
    inInspector(ui, [scroll, row] { scroll.emit<MenuChosen>({.path = {row}}); });
    settle();
  }
  EXPECT_TRUE(page(b, PinKind::Details).is_valid());
  EXPECT_TRUE(page(b, PinKind::Render).is_valid());
}

}  // namespace
}  // namespace plum

#endif
