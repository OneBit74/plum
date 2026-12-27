// SPDX-License-Identifier: MPL-2.0
#include <algorithm>
#include <limits>
#include <numeric>
#include <span>
#include <utility>
#include <vector>
#include <memory>
#include <string>

#include <gtest/gtest.h>

#include <map>

#include "persist_kinds.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/table_view.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/settings/settings_store.hpp"
#include "fake_windows.hpp"
#include "ui_fixture.hpp"

namespace plum {
namespace {

using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;
using testing_support::FakeWindow;
using testing_support::FakeWindowSystem;

// Saves into a map, after `delay` seconds.
class MapBackend final : public ISettingsBackend {
 public:
  MapBackend(SettingsValues* saved, double delay) : saved_(saved), delay_(delay) {}
  std::optional<SettingsValues> load() override { return *saved_; }
  bool update(const std::function<void(SettingsValues&)>& change) override {
    change(*saved_);
    return true;
  }
  [[nodiscard]] double flushDelay() const override { return delay_; }
  [[nodiscard]] std::string location() const override { return "map"; }

 private:
  SettingsValues* saved_;
  double delay_;
};

class PersistenceTest : public testing_support::UiFixture {
 protected:
  void frame(float seconds) { ui.update(root, {.seconds = seconds}, renderer); }

  SettingsValues saved;
};

TEST_F(PersistenceTest, UpdateSavesPersistentStatesAfterTheBackendsDelay) {
  SettingsStore store(std::make_unique<MapBackend>(&saved, 1.0));
  ui.setSettings(&store);
  const State<int> detail = persistent(store, "detail", 1);
  frame(0.0F);
  (void)UiSystem::nextFrameIn(world);
  detail.set(2);
  frame(5.0F);
  EXPECT_EQ(store.value("detail"), "2");
  EXPECT_TRUE(saved.empty());  // waits a second
  EXPECT_FLOAT_EQ(UiSystem::nextFrameIn(world), 1.0F);  // asks for the frame that writes
  frame(5.5F);
  EXPECT_TRUE(saved.empty());
  EXPECT_FLOAT_EQ(UiSystem::nextFrameIn(world), 0.5F);
  frame(6.0F);
  EXPECT_EQ(saved.at("detail"), "2");
  EXPECT_EQ(UiSystem::nextFrameIn(world), std::numeric_limits<float>::infinity());
}

// A scrolling list 100 px tall holding `rows` rows of 40 px.
flecs::entity makeList(flecs::entity parent, int rows) {
  const flecs::entity list = parent.world().entity().child_of(parent)
      .set<Transform2D>({})
      .set<LayoutContainer>({})
      .set<LayoutItem>({SizeRule::fixed(100), SizeRule::fixed(100)})
      .set<ScrollContainer>({.smooth = false});
  for (int i = 0; i < rows; ++i) {
    parent.world().entity().child_of(list).set<BoxVisual>({.color = {1, 1, 1, 1}})
        .set<LayoutItem>({SizeRule::fixed(100), SizeRule::fixed(40)});
  }
  return list;
}

TEST_F(PersistenceTest, AFreeWindowComesBackWhereItWasKeptInsideTheMainWindow) {
  SettingsStore store;
  ui.setSettings(&store);
  const flecs::entity panel = makeWindow(root, {.position = {20, 30}}).set<Persist>({"panel"});
  frame(0.0F);
  panel.ensure<Transform2D>().position = {300, 200};  // dragged
  frame(0.1F);
  EXPECT_EQ(store.get<glm::vec2>("panel/position"), (glm::vec2{300, 200}));

  // The next run: the same window code, placed where it was left.
  flecs::world next;
  UiSystem nextUi{next};
  nextUi.setSettings(&store);
  const flecs::entity nextRoot = next.entity().set<Transform2D>({});
  const flecs::entity again = makeWindow(nextRoot, {.position = {20, 30}}).set<Persist>({"panel"});
  nextUi.update(nextRoot, {}, renderer);
  EXPECT_EQ(again.get<Transform2D>().position, (glm::vec2{300, 200}));

  // Saved far outside a smaller window: pulled back so it can be reached.
  store.set("lost/position", glm::vec2{5000, -40});
  const flecs::entity lost = makeWindow(nextRoot, {}).set<Persist>({"lost"});
  nextUi.update(nextRoot, {}, renderer);
  EXPECT_EQ(lost.get<Transform2D>().position, (glm::vec2{800 - 48, 0}));
}

struct Shelf {
  std::string open;
};

// What a widget adds (persist_kinds.hpp): its state is kept like the engine's own.
TEST_F(PersistenceTest, AnAddedKindKeepsItsStateAndMayLeaveOutThePosition) {
  const auto keepShelves = [](flecs::world& w) {
    detail::persistComponent<Shelf>(
        w,
        [](flecs::entity e, const Persist& persist, const SettingsStore& kept) {
          if (auto open = kept.value(detail::persistKey(persist, "open"))) {
            e.set<Shelf>({std::move(*open)});
          }
        },
        [](flecs::entity e, const Persist& persist, SettingsStore& kept) {
          kept.setValue(detail::persistKey(persist, "open"), e.get<Shelf>().open);
        },
        true);
  };
  keepShelves(world);
  SettingsStore store;
  ui.setSettings(&store);
  world.entity().child_of(root).set<Transform2D>({.position = {5, 6}}).set<Shelf>({"books"}).set<Persist>({"shelf"});
  frame(0.0F);
  EXPECT_EQ(store.value("shelf/open"), "books");
  EXPECT_FALSE(store.value("shelf/position"));

  flecs::world next;
  UiSystem nextUi{next};
  keepShelves(next);
  nextUi.setSettings(&store);
  const flecs::entity nextRoot = next.entity().set<Transform2D>({});
  const flecs::entity again = next.entity().child_of(nextRoot).set<Transform2D>({}).set<Shelf>({}).set<Persist>({"shelf"});
  nextUi.update(nextRoot, {}, renderer);
  EXPECT_EQ(again.get<Shelf>().open, "books");
}

TEST_F(PersistenceTest, TwoEntitiesWithOneKeyAreReported) {
  SettingsStore store;
  ui.setSettings(&store);
  makeWindow(root, {}).set<Persist>({"panel"});
  makeWindow(root, {}).set<Persist>({"other"});
  frame(0.0F);
  ::testing::internal::CaptureStderr();
  makeWindow(root, {}).set<Persist>({"panel"});
  frame(0.1F);
  const std::string printed = ::testing::internal::GetCapturedStderr();
  EXPECT_NE(printed.find("Persist key \"panel\" is on two entities"), std::string::npos) << printed;
}

TEST_F(PersistenceTest, NothingIsSavedBeforeAnEntityWasRestored) {
  SettingsStore store;
  store.set("panel/position", glm::vec2{300, 200});
  ui.setSettings(&store);
  frame(0.0F);
  // Made after this update's restore step: the next update restores it first, so its
  // starting position never overwrites the saved one.
  const flecs::entity panel = makeWindow(root, {.position = {20, 30}}).set<Persist>({"panel"});
  EXPECT_EQ(store.get<glm::vec2>("panel/position"), (glm::vec2{300, 200}));
  frame(0.1F);
  EXPECT_EQ(panel.get<Transform2D>().position, (glm::vec2{300, 200}));
}

TEST_F(PersistenceTest, AScrollOffsetWaitsForContentLongEnoughAndAppliesInThatFrame) {
  SettingsStore store;
  store.set("list/scroll", glm::vec2{0, 150});
  ui.setSettings(&store);
  const flecs::entity holder = world.entity().child_of(root).set<Transform2D>({});
  const flecs::entity list = makeList(holder, 2).set<Persist>({"list"});  // 80 px: nothing to scroll
  frame(0.0F);
  EXPECT_EQ(list.get<ScrollState>().offset, glm::vec2(0));
  EXPECT_TRUE(list.has<PendingScroll>());
  EXPECT_EQ(store.get<glm::vec2>("list/scroll"), (glm::vec2{0, 150}));  // kept while waiting

  // The rows arrive (loaded later): 6 x 40 = 240, 140 to scroll... still short of 150.
  for (int i = 0; i < 4; ++i) {
    world.entity().child_of(list).set<BoxVisual>({.color = {1, 1, 1, 1}}).set<LayoutItem>(
        {SizeRule::fixed(100), SizeRule::fixed(40)});
  }
  frame(0.1F);
  EXPECT_EQ(list.get<ScrollState>().offset, glm::vec2(0));
  world.entity().child_of(list).set<BoxVisual>({.color = {1, 1, 1, 1}}).set<LayoutItem>(
      {SizeRule::fixed(100), SizeRule::fixed(40)});
  frame(0.2F);
  EXPECT_EQ(list.get<ScrollState>().offset, (glm::vec2{0, 150}));
  EXPECT_FALSE(list.has<PendingScroll>());
  // Laid out at the new offset in the same frame: the first row 150 px up.
  flecs::entity first;
  list.children([&](flecs::entity c) {
    if (!first.is_valid() && c.has<BoxVisual>() && !c.has<ScrollbarTrack>()) {
      first = c;
    }
  });
  EXPECT_FLOAT_EQ(first.get<Transform2D>().position.y, -150.0F);
}

TEST_F(PersistenceTest, AScrollOffsetThatContentNeverReachesScrollsAsFarAsItCanAfterAWhile) {
  SettingsStore store;
  store.set("list/scroll", glm::vec2{0, 500});  // the list was longer last time
  ui.setSettings(&store);
  const flecs::entity holder = world.entity().child_of(root).set<Transform2D>({});
  const flecs::entity list = makeList(holder, 5).set<Persist>({"list"});  // 200 px: 100 to scroll
  frame(10.0F);
  EXPECT_TRUE(list.has<PendingScroll>());
  EXPECT_FLOAT_EQ(UiSystem::nextFrameIn(world), kScrollWaitSeconds);  // asks for the frame that gives up
  frame(10.0F + kScrollWaitSeconds - 0.1F);
  EXPECT_EQ(list.get<ScrollState>().offset, glm::vec2(0));
  frame(10.0F + kScrollWaitSeconds);
  EXPECT_FALSE(list.has<PendingScroll>());
  EXPECT_EQ(list.get<ScrollState>().offset, (glm::vec2{0, 100}));
}

// A list knows its full height with its first rows: the place comes back at once.
TEST_F(PersistenceTest, AListViewComesBackWhereItWasScrolledTo) {
  SettingsStore store;
  store.set("list/scroll", glm::vec2{0, 8000});
  ui.setSettings(&store);
  const State<std::vector<int>> items{std::vector<int>(1000, 0)};
  items.mutate([](std::vector<int>& v) { std::ranges::iota(v, 0); });
  const flecs::entity list =
      spawn(root, Transform2D{}, LayoutContainer{.direction = LayoutDirection::Column},
            LayoutItem{SizeRule::fixed(100), SizeRule::fixed(100)}, ScrollContainer{.smooth = false}, Persist{"list"});
  bindList(list, items, [](int i) { return i; }, [](flecs::entity rows, const State<int>&) { return spawn(rows, LayoutItem{SizeRule::fixed(50), SizeRule::fixed(20)}); });
  frame(0.0F);
  frame(1.0F);
  EXPECT_EQ(list.get<ScrollState>().offset, (glm::vec2{0, 8000}));
  EXPECT_TRUE(listRow(list, 402).is_valid());
}

// Fruit (Apple, Pear), Shelves whose content comes when it is asked for.
std::vector<TreeItem> shelves() {
  return {{.key = 1, .label = "Fruit"},
          {.key = 2, .label = "Apple", .depth = 1},
          {.key = 3, .label = "Pear", .depth = 1},
          {.key = 4, .label = "Shelves", .hasChildren = true}};
}

TEST_F(PersistenceTest, ATreeOpensWhatWasOpenAndAsksForWhatItHasToLoad) {
  SettingsStore store;
  ui.setSettings(&store);
  const flecs::entity tree = spawn(root, TreeView{.items = shelves()}, Persist{"tree"});
  frame(0.0F);
  EXPECT_EQ(store.value("tree/expanded"), "");
  EXPECT_FALSE(store.value("tree/chosen")) << "the selection only when asked for";
  setTreeExpanded(tree, 4, true);
  setTreeExpanded(tree, 1, true);
  setTreeExpanded(tree, 40, true);  // inside Shelves
  frame(0.1F);
  EXPECT_EQ(store.value("tree/expanded"), "4,1,40,");

  flecs::world next;
  UiSystem nextUi{next};
  nextUi.setSettings(&store);
  const flecs::entity nextRoot = next.entity().set<Transform2D>({});
  const flecs::entity again = spawn(nextRoot, TreeView{.items = shelves(), .expanded = {2}}, Persist{"tree"});
  std::vector<std::uint64_t> asked;
  again.observe<TreeToggled>([&asked](flecs::entity self, TreeToggled& toggled) {
    asked.push_back(toggled.key);
    TreeView& view = self.ensure<TreeView>();
    if (toggled.key == 4) {
      view.items.push_back({.key = 40, .label = "Top", .depth = 1, .hasChildren = true});
    }  // the content of Top never comes
    self.modified<TreeView>();
  });
  nextUi.update(nextRoot, {}, renderer);
  EXPECT_EQ(again.get<TreeView>().expanded, (std::vector<std::uint64_t>{4, 1, 40}));
  EXPECT_TRUE(treeRow(again, 3).is_valid());
  EXPECT_EQ(asked, (std::vector<std::uint64_t>{4}));  // not for Fruit, whose items are there
  EXPECT_TRUE(treeRow(again, 40).is_valid()) << "in the first frame";
  for (int i = 0; i < 4; ++i) {
    nextUi.update(nextRoot, {}, renderer);
  }
  EXPECT_EQ(asked, (std::vector<std::uint64_t>{4, 40})) << "each once";
  EXPECT_EQ(store.value("tree/expanded"), "4,1,40,");
}

TEST_F(PersistenceTest, ExpandedItemsThatAreGoneDoNotPileUp) {
  SettingsStore store;
  std::string many;
  for (int i = 0; i < 1000; ++i) {
    many += std::to_string(1000 + i) + ",";
  }
  store.setValue("tree/expanded", "1," + many + "junk,4,");
  ui.setSettings(&store);
  spawn(root, TreeView{.items = shelves()}, Persist{"tree"});
  frame(0.0F);
  const auto kept = store.get<std::vector<std::string>>("tree/expanded").value();
  EXPECT_EQ(kept.size(), 2U + 256U);
  EXPECT_EQ(kept.front(), "1");
  EXPECT_EQ(kept[1], "1744") << "the last ones";
  EXPECT_EQ(kept.back(), "4");
}

TEST_F(PersistenceTest, TheSelectionOfATreeComesBackWhenAskedFor) {
  for (const SelectionMode mode : {SelectionMode::None, SelectionMode::Multiple}) {
    SettingsStore store;
    flecs::world first;
    UiSystem firstUi{first};
    firstUi.setSettings(&store);
    const flecs::entity firstRoot = first.entity().set<Transform2D>({});
    const flecs::entity tree = spawn(firstRoot, TreeView{.items = shelves(), .selection = {.mode = mode}},
                                     Persist{.key = "tree", .selection = true});
    firstUi.update(firstRoot, {}, renderer);
    tree.ensure<TreeView>().selected = 4;
    firstUi.update(firstRoot, {}, renderer);
    flecs::world next;
    UiSystem nextUi{next};
    nextUi.setSettings(&store);
    const flecs::entity nextRoot = next.entity().set<Transform2D>({});
    const flecs::entity again = spawn(nextRoot, TreeView{.items = shelves(), .selected = 1, .selection = {.mode = mode}},
                                      Persist{.key = "tree", .selection = true});
    int told = 0;
    again.observe<TreeSelectionChanged>([&told](TreeSelectionChanged&) { ++told; });
    nextUi.update(nextRoot, {}, renderer);
    nextUi.update(nextRoot, {}, renderer);
    EXPECT_EQ(again.get<TreeView>().selected, 4U);
    EXPECT_EQ(isSelected(again.get<TreeView>().selection, 4), mode == SelectionMode::Multiple);
    EXPECT_EQ(told, 0);
  }
}

// A list or a table of 1000 numbers, 100 px of 20 px rows.
class ChosenItemsTest : public PersistenceTest {
 protected:
  ChosenItemsTest() {
    items.mutate([](std::vector<int>& v) { std::ranges::iota(v, 0); });
  }
  flecs::entity makeList(const Persist& persist, SelectionMode mode = SelectionMode::Multiple) {
    const flecs::entity list =
        spawn(root, Transform2D{}, LayoutContainer{.direction = LayoutDirection::Column},
              LayoutItem{SizeRule::fixed(100), SizeRule::fixed(100)}, ScrollContainer{.smooth = false},
              ListView{.selection = {.mode = mode}, .rowHeight = 20.0F}, persist);
    bindList(list, items, [](int i) { return i; }, [](flecs::entity rows, const State<int>&) { return spawn(rows, LayoutItem{SizeRule::fixed(50), SizeRule::fixed(20)}); });
    return list;
  }
  void frames() {
    for (int i = 0; i < 4; ++i) {
      frame(static_cast<float>(i));
    }
  }
  State<std::vector<int>> items{std::vector<int>(1000, 0)};
};

TEST_F(ChosenItemsTest, AreKeptOnlyWhenAskedFor) {
  SettingsStore store;
  store.set("plain/chosen", std::vector<std::string>{"7"});
  ui.setSettings(&store);
  const flecs::entity plain = makeList(Persist{"plain"});
  const flecs::entity list = makeList(Persist{.key = "list", .selection = true});
  frames();
  EXPECT_TRUE(plain.get<ListView>().selection.keys.empty());
  for (const flecs::entity e : {plain, list}) {
    e.ensure<ListView>().selection.keys = {3, 5};
    e.ensure<ListView>().selection.current = 5;
  }
  frames();
  EXPECT_EQ(store.value("plain/chosen"), "7,");
  EXPECT_EQ(store.value("list/chosen"), "3,5,");
  EXPECT_EQ(store.value("list/current"), "5");
  // All of a long list are not written down one by one.
  selectAllItems(list.ensure<ListView>().selection, std::vector<std::uint64_t>(1001, 1));
  frames();
  EXPECT_EQ(store.value("list/chosen"), "");
  EXPECT_EQ(store.value("list/current"), "5");
}

TEST_F(ChosenItemsTest, ComeBackWithoutMovingWhatWasScrolledTo) {
  SettingsStore store;
  store.set("list/scroll", glm::vec2{0, 8000});
  store.setValue("list/chosen", "3,500,");
  store.setValue("list/current", "500");
  ui.setSettings(&store);
  const flecs::entity list = makeList(Persist{.key = "list", .selection = true});
  frames();
  EXPECT_EQ(list.get<ListView>().selection.keys, (std::vector<std::uint64_t>{3, 500}));
  EXPECT_EQ(list.get<ListView>().selection.current, 500U);
  EXPECT_EQ(list.get<ScrollState>().offset, (glm::vec2{0, 8000}));
  EXPECT_TRUE(listRow(list, 500).has<RowSelected>());
  // A current item set later is shown as ever.
  list.ensure<ListView>().selection.current = 3;
  frames();
  EXPECT_LE(list.get<ScrollState>().offset.y, 60.0F);
}

TEST_F(ChosenItemsTest, AreShownWhereTheScrollOffsetIsNotKept) {
  SettingsStore store;
  store.setValue("list/chosen", "500,");
  store.setValue("list/current", "500");
  ui.setSettings(&store);
  const flecs::entity outer = spawn(root, Transform2D{}, LayoutContainer{}, LayoutItem{SizeRule::fixed(100), SizeRule::fixed(100)}, ScrollContainer{.smooth = false});
  const flecs::entity list = spawn(outer, ListView{.selection = {.mode = SelectionMode::Single}, .rowHeight = 20.0F}, Persist{.key = "list", .selection = true});
  bindList(list, items, [](int i) { return i; }, [](flecs::entity rows, const State<int>&) { return spawn(rows, LayoutItem{SizeRule::fixed(50), SizeRule::fixed(20)}); });
  frames();
  EXPECT_NEAR(outer.get<ScrollState>().offset.y, 500.0F * 20.0F, 100.0F);
}

TEST_F(ChosenItemsTest, OfATableTooAndItsScrollOffsetWins) {
  SettingsStore store;
  store.set("table/scroll", glm::vec2{0, 8000});
  store.setValue("table/chosen", "500,");
  store.setValue("table/current", "500");
  ui.setSettings(&store);
  const flecs::entity table = spawn(root, Transform2D{}, LayoutItem{SizeRule::fixed(200), SizeRule::fixed(200)},
                                    TableView{.columns = {{.title = "Number"}}, .selection = {.mode = SelectionMode::Single}, .rowHeight = 20.0F},
                                    Persist{.key = "table", .selection = true});
  bindTable(table, items, [](int i) { return i; }, [](int i) { return std::to_string(i); });
  frames();
  EXPECT_EQ(table.get<TableView>().selection.keys, (std::vector<std::uint64_t>{500}));
  EXPECT_EQ(store.get<glm::vec2>("table/scroll"), (glm::vec2{0, 8000}));
  EXPECT_TRUE(listRow(table, 402).is_valid());
}

TEST_F(PersistenceTest, AScrollOffsetIsGivenUpWhenTheUserScrollsFirst) {
  SettingsStore store;
  store.set("list/scroll", glm::vec2{0, 150});
  ui.setSettings(&store);
  const flecs::entity holder = world.entity().child_of(root).set<Transform2D>({});
  const flecs::entity list = makeList(holder, 3).set<Persist>({"list"});
  frame(0.0F);
  list.ensure<ScrollState>().offset = {0, 10};  // the user scrolled
  frame(0.1F);
  EXPECT_FALSE(list.has<PendingScroll>());
  EXPECT_EQ(store.get<glm::vec2>("list/scroll"), (glm::vec2{0, 10}));
}

TEST_F(PersistenceTest, TabsComeBackInTheirOrderWithTheSameTabSelectedMatchedByLabel) {
  SettingsStore store;
  // Saved by an older version: "Old" is gone, "New" was added since.
  store.set("tabs/order", std::vector<std::string>{"Paths", "Old", "General"});
  store.setValue("tabs/selected", "General");
  ui.setSettings(&store);
  const flecs::entity tabs = world.entity().child_of(makeWindow(root, {}))
                                 .set<Tabs>({.labels = {"General", "New", "Paths"}, .reorderable = true})
                                 .set<Persist>({"tabs"});
  const flecs::entity general = makeLabel(tabs, "general page");
  const flecs::entity added = makeLabel(tabs, "new page");
  const flecs::entity paths = makeLabel(tabs, "paths page");
  frame(0.0F);
  const Tabs& t = tabs.get<Tabs>();
  EXPECT_EQ(t.labels, (std::vector<std::string>{"Paths", "General", "New"}));
  EXPECT_EQ(t.selected, 1);
  EXPECT_FALSE(general.has<Hidden>());  // pages followed their labels
  EXPECT_TRUE(paths.has<Hidden>());
  EXPECT_TRUE(added.has<Hidden>());
  std::vector<flecs::entity> pages;
  tabs.children([&](flecs::entity c) {
    if (c == general || c == added || c == paths) {
      pages.push_back(c);
    }
  });
  EXPECT_EQ(pages, (std::vector<flecs::entity>{paths, general, added}));
  // Saved back as shown.
  frame(0.1F);
  EXPECT_EQ(store.get<std::vector<std::string>>("tabs/order"), (std::vector<std::string>{"Paths", "General", "New"}));
  tabs.ensure<Tabs>().selected = 2;
  frame(0.2F);
  EXPECT_EQ(store.value("tabs/selected"), "New");
}

TEST_F(PersistenceTest, TabsThatCannotBeReorderedKeepTheOrderOfTheCode) {
  SettingsStore store;
  store.set("tabs/order", std::vector<std::string>{"B", "A"});
  store.setValue("tabs/selected", "B");
  ui.setSettings(&store);
  const flecs::entity tabs = world.entity().child_of(makeWindow(root, {}))
                                 .set<Tabs>({.labels = {"A", "B"}})
                                 .set<Persist>({"tabs"});
  makeLabel(tabs, "a");
  makeLabel(tabs, "b");
  frame(0.0F);
  EXPECT_EQ(tabs.get<Tabs>().labels, (std::vector<std::string>{"A", "B"}));
  EXPECT_EQ(tabs.get<Tabs>().selected, 1);
}

TEST_F(PersistenceTest, AResizeGripRestoresTheSizeItsTargetWasDraggedTo) {
  SettingsStore store;
  store.set("panel/grip/size", glm::vec2{900, 0});  // more than the grip allows
  ui.setSettings(&store);
  const flecs::entity panel = makeWindow(root, {});
  makeLabel(panel, "content");
  const flecs::entity grip = world.entity().child_of(panel)
                                 .set<ResizeHandle>({.max = {400, 0}})
                                 .set<Persist>({"panel/grip"});
  frame(0.0F);
  EXPECT_EQ(panel.get<LayoutItem>().width, SizeRule::fixed(400));
  panel.ensure<LayoutItem>().width = SizeRule::fixed(320);  // dragged
  panel.modified<LayoutItem>();
  frame(0.1F);
  EXPECT_EQ(store.get<glm::vec2>("panel/grip/size"), (glm::vec2{320, 0}));
  (void)grip;
}

TEST_F(PersistenceTest, KeyedTabsAreMatchedByKeyNotByLabel) {
  SettingsStore store;
  store.set("docs/order", std::vector<std::string>{"notes", "second", "first"});
  store.setValue("docs/selected", "second");
  ui.setSettings(&store);
  // Two tabs with the same label: only their keys tell them apart.
  const flecs::entity tabs = world.entity().child_of(makeWindow(root, {}))
                                 .set<Tabs>({.labels = {"Doc", "Doc", "Notes"}, .reorderable = true,
                                             .keys = {"first", "second", "notes"}})
                                 .set<Persist>({"docs"});
  const flecs::entity first = makeLabel(tabs, "1");
  const flecs::entity second = makeLabel(tabs, "2");
  makeLabel(tabs, "3");
  frame(0.0F);
  EXPECT_EQ(tabs.get<Tabs>().keys, (std::vector<std::string>{"notes", "second", "first"}));
  EXPECT_EQ(tabs.get<Tabs>().selected, 1);
  // The pages went with their keys.
  std::vector<flecs::entity> pages;
  tabs.children([&pages](flecs::entity c) {
    if (c.has<TextVisual>()) {
      pages.push_back(c);
    }
  });
  ASSERT_EQ(pages.size(), 3U);
  EXPECT_EQ(pages[1], second);
  EXPECT_EQ(pages[2], first);
  // A moved tab takes its key along; a bar without keys gets them (its labels so far).
  const flecs::entity other = world.entity().child_of(makeWindow(root, {})).set<Tabs>({.labels = {"Other"}});
  makeLabel(other, "o");
  frame(0.1F);
  ASSERT_TRUE(moveTab(tabs, 2, other, 1));
  EXPECT_EQ(other.get<Tabs>().keys, (std::vector<std::string>{"Other", "first"}));
  EXPECT_EQ(tabs.get<Tabs>().keys, (std::vector<std::string>{"notes", "second"}));
  frame(0.2F);
  EXPECT_EQ(store.get<std::vector<std::string>>("docs/order"), (std::vector<std::string>{"notes", "second"}));
  EXPECT_EQ(store.value("docs/selected"), "second");
}

TEST_F(PersistenceTest, ADockSpaceKeepsItsLayoutAroundTheTabsTheAppBuilds) {
  // Saved: a column of (a2, then a split row of b1 | a1 and c-gone), b1 selected.
  SettingsStore store;
  store.set("dock/layout", std::vector<std::string>{"split", "column", "2", "1", "stack", "", "1", "a2",
                                                    "3", "split", "row", "2", "1", "stack", "b1", "2", "b1",
                                                    "gone", "2", "stack", "", "1", "a1"});
  ui.setSettings(&store);
  // As the application builds it: A (a1, a2) beside B (b1), and a new tab n1.
  const flecs::entity dock = world.entity().child_of(root).set<DockSpace>({.group = "d"})
                                 .set<LayoutItem>({SizeRule::fixed(600), SizeRule::fixed(400)})
                                 .set<Persist>({"dock"});
  const flecs::entity split = world.entity().child_of(dock).set<SplitPane>({});
  std::map<std::string, flecs::entity> pages;
  const auto stack = [&](const std::vector<std::string>& labels) {
    const flecs::entity s = world.entity().child_of(split).set<Tabs>({.labels = labels, .detachable = true, .group = "d"});
    for (const std::string& label : labels) {
      pages[label] = makeLabel(s, label);
    }
    return s;
  };
  stack({"a1", "a2"});
  stack({"b1", "n1"});
  frame(0.0F);
  frame(0.1F);
  // The saved tree: a column whose top is a2, whose bottom is a row of (b1, n1) | a1.
  flecs::entity top;
  dock.children([&top](flecs::entity c) {
    if (c.has<SplitPane>() || c.has<Tabs>()) {
      top = c;
    }
  });
  ASSERT_TRUE(top.has<SplitPane>());
  EXPECT_TRUE(top.get<SplitPane>().vertical);
  EXPECT_EQ(top.get<SplitPane>().ratios, (std::vector<float>{1, 3}));
  EXPECT_FALSE(split.is_alive());  // the application's tree went
  const flecs::entity upper = pages["a2"].parent();
  EXPECT_EQ(upper.parent(), top);
  EXPECT_EQ(upper.get<Tabs>().labels, (std::vector<std::string>{"a2"}));
  const flecs::entity b = pages["b1"].parent();
  EXPECT_EQ(b.get<Tabs>().keys, (std::vector<std::string>{"b1", "n1"}));  // not saved: beside b1, as built
  EXPECT_EQ(b.get<Tabs>().selected, 0);
  EXPECT_FALSE(b.parent().get<SplitPane>().vertical);
  EXPECT_EQ(pages["a1"].parent().parent(), b.parent());
  // Saved back as it is (n1 now in it).
  frame(0.2F);
  EXPECT_EQ(store.get<std::vector<std::string>>("dock/layout"),
            (std::vector<std::string>{"split", "column", "2", "1", "stack", "a2", "1", "a2", "3", "split", "row", "2",
                                      "1", "stack", "b1", "2", "b1", "n1", "2", "stack", "a1", "1", "a1"}));
}

TEST_F(PersistenceTest, ASplitPaneKeepsItsPanesShares) {
  SettingsStore store;
  store.set("split/ratios", std::vector<std::string>{"1", "3", "junk"});
  ui.setSettings(&store);
  const flecs::entity split = world.entity().child_of(root).set<SplitPane>({.ratios = {1, 1}}).set<Persist>({"split"});
  frame(0.0F);
  EXPECT_EQ(split.get<SplitPane>().ratios, (std::vector<float>{1, 3, 1}));  // unreadable: 1
  split.ensure<SplitPane>().ratios = {0.25F, 1.75F};  // a divider moved
  split.modified<SplitPane>();
  frame(0.1F);
  EXPECT_EQ(store.get<std::vector<std::string>>("split/ratios"), (std::vector<std::string>{"0.25", "1.75"}));
}

TEST_F(PersistenceTest, SavedSharesAreNotTheOnesADoubleClickBringsBack) {
  SettingsStore store;
  store.set("split/ratios", std::vector<std::string>{"1", "3"});
  ui.setSettings(&store);
  const flecs::entity split = world.entity()
                                  .child_of(root)
                                  .set<SplitPane>({.ratios = {1, 1}})
                                  .set<LayoutItem>({SizeRule::fixed(406), SizeRule::fixed(100)})
                                  .set<Persist>({"split"});
  world.entity().child_of(split).set<Transform2D>({});
  world.entity().child_of(split).set<Transform2D>({});
  frame(0.0F);
  frame(0.1F);
  ASSERT_EQ(split.get<SplitPane>().ratios, (std::vector<float>{1, 3}));
  flecs::entity divider;
  split.children([&](flecs::entity c) {
    if (c.has<SplitDivider>()) {
      divider = c;
    }
  });
  ASSERT_TRUE(divider.is_valid());
  const auto click = [&] {
    divider.emit<PointerHeld>({});
    divider.emit<PointerHeld>({.released = true});
  };
  click();
  click();
  frame(0.2F);
  EXPECT_EQ(split.get<SplitPane>().ratios, (std::vector<float>{1, 1}));
}

TEST_F(PersistenceTest, NativeWindowsOpenWhereTheyWereAndFollowTheUsersMoves) {
  FakeWindowSystem system{1.0F};
  NiceMock<testing_support::MockWindow> mainWindow;
  ON_CALL(mainWindow, isVisible()).WillByDefault(Return(true));
  ON_CALL(renderer, addSurface(_)).WillByDefault(Return(SurfaceId{1}));
  ui.setWindowSystem(&system, &mainWindow);
  SettingsStore store;
  store.set("inspector/position", glm::vec2{640, 120});
  store.set("inspector/size", glm::vec2{320, 260});
  ui.setSettings(&store);
  const flecs::entity inspector =
      makeNativeWindow(world, {.title = "Inspector", .size = {260, 200}}).set<Persist>({"inspector"});
  frame(0.0F);
  ASSERT_EQ(system.made.size(), 1U);
  EXPECT_EQ(system.made[0]->config.position, (glm::vec2{640, 120}));  // opened in place
  EXPECT_EQ(system.made[0]->config.width, 320);
  // The user moves and resizes it: the component and the saved values follow.
  system.made[0]->place = {700, 90};
  system.made[0]->size = {400, 300};
  frame(0.1F);
  EXPECT_EQ(inspector.get<NativeWindow>().position, (glm::vec2{700, 90}));
  EXPECT_EQ(store.get<glm::vec2>("inspector/position"), (glm::vec2{700, 90}));
  EXPECT_EQ(store.get<glm::vec2>("inspector/size"), (glm::vec2{400, 300}));
  // Code moves it: the OS window follows.
  inspector.ensure<NativeWindow>().position = glm::vec2{10, 20};
  frame(0.2F);
  EXPECT_EQ(system.made[0]->place, (glm::vec2{10, 20}));
}

TEST_F(PersistenceTest, MaximizedAndFullScreenNativeWindowsComeBackSoAndKeepTheirNormalPlace) {
  FakeWindowSystem system{1.0F};
  NiceMock<testing_support::MockWindow> mainWindow;
  ON_CALL(renderer, addSurface(_)).WillByDefault(Return(SurfaceId{1}));
  ui.setWindowSystem(&system, &mainWindow);
  SettingsStore store;
  store.set("tool/position", glm::vec2{300, 200});
  store.set("tool/size", glm::vec2{320, 240});
  store.set("tool/maximized", true);
  ui.setSettings(&store);
  const flecs::entity tool = makeNativeWindow(world, {.title = "Tool"}).set<Persist>({"tool"});
  frame(0.0F);
  ASSERT_EQ(system.made.size(), 1U);
  FakeWindow& window = *system.made[0];
  EXPECT_TRUE(window.config.maximized);  // opened maximized, over its normal place
  EXPECT_EQ(window.config.position, (glm::vec2{300, 200}));
  // Maximized, it shows another place and size: the normal ones stay saved.
  window.place = {0, 25};
  window.size = {1400, 850};
  frame(0.1F);
  EXPECT_EQ(tool.get<NativeWindow>().size, (glm::vec2{1400, 850}));
  EXPECT_EQ(store.get<glm::vec2>("tool/position"), (glm::vec2{300, 200}));
  EXPECT_EQ(store.get<glm::vec2>("tool/size"), (glm::vec2{320, 240}));
  // The user leaves maximized: the component follows, the place is saved again.
  window.maximized = false;
  window.place = {300, 200};
  window.size = {320, 240};
  frame(0.2F);
  EXPECT_FALSE(tool.get<NativeWindow>().maximized);
  EXPECT_EQ(store.get<bool>("tool/maximized"), false);
  // Code asks for full screen: the window follows, and it is saved.
  tool.ensure<NativeWindow>().fullscreen = true;
  frame(0.3F);
  EXPECT_TRUE(window.fullscreen);
  EXPECT_EQ(store.get<bool>("tool/fullscreen"), true);
}

TEST_F(PersistenceTest, AnInCanvasWindowSavedOutsideTheSmallerPageOpensInsideIt) {
  SettingsStore store;  // no window system: native windows become windows in the page
  store.set("tool/position", glm::vec2{1500, 900});
  ui.setSettings(&store);
  const flecs::entity tool = makeNativeWindow(world, {.title = "Tool", .size = {200, 100}}).set<Persist>({"tool"});
  frame(0.0F);
  ASSERT_TRUE(tool.has<InCanvasWindow>());
  // Inside the 800 x 600 page (keep-in-view may pull it in further than the clamp).
  const glm::vec2 at = tool.get<Transform2D>().position;
  EXPECT_LE(at.x, 800.0F - 48.0F);
  EXPECT_LE(at.y, 600.0F - 48.0F);
  EXPECT_GE(at.x, 0.0F);
  EXPECT_GE(at.y, 0.0F);
}

TEST_F(PersistenceTest, AnInCanvasWindowKeepsTheSizeItsGripGaveIt) {
  SettingsStore store;
  store.set("tool/size", glm::vec2{320, 180});
  ui.setSettings(&store);
  const flecs::entity tool = makeNativeWindow(world, {.title = "Tool", .size = {200, 100}}).set<Persist>({"tool"});
  frame(0.0F);
  ASSERT_TRUE(tool.has<InCanvasWindow>());
  EXPECT_EQ(tool.get<LayoutItem>().width.value, 320.0F);
  tool.ensure<LayoutItem>().width = SizeRule::fixed(350);  // as the grip does
  tool.modified<LayoutItem>();
  frame(0.1F);
  EXPECT_EQ(store.get<glm::vec2>("tool/size"), (glm::vec2{350, 180}));
}

TEST_F(PersistenceTest, TheMainWindowIsSavedUnderItsKeyAndOpensFromIt) {
  FakeWindowSystem system{1.0F};
  FakeWindow mainWindow({.width = 1000, .height = 700, .position = glm::vec2{50, 60}}, 1.0F);
  ui.setWindowSystem(&system, &mainWindow);
  SettingsStore store;
  ui.setSettings(&store, "window/main");
  frame(0.0F);
  EXPECT_EQ(store.get<glm::vec2>("window/main/position"), (glm::vec2{50, 60}));
  EXPECT_EQ(store.get<glm::vec2>("window/main/size"), (glm::vec2{1000, 700}));
  mainWindow.visible = false;  // minimized: what it reports then is not kept
  mainWindow.place = {-32000, -32000};
  frame(0.1F);
  EXPECT_EQ(store.get<glm::vec2>("window/main/position"), (glm::vec2{50, 60}));
  mainWindow.visible = true;
  mainWindow.maximized = true;  // the place it returns to stays saved
  mainWindow.place = {0, 25};
  frame(0.2F);
  EXPECT_EQ(store.get<glm::vec2>("window/main/position"), (glm::vec2{50, 60}));
  EXPECT_EQ(store.get<bool>("window/main/maximized"), true);

  const WindowConfig config = restoredWindowConfig(store, "window/main", {.title = "App", .width = 1280, .height = 720});
  EXPECT_EQ(config.title, "App");
  EXPECT_EQ(config.width, 1000);
  EXPECT_EQ(config.height, 700);
  EXPECT_EQ(config.position, (glm::vec2{50, 60}));
  EXPECT_TRUE(config.maximized);
  EXPECT_FALSE(config.fullscreen);
  const WindowConfig fresh = restoredWindowConfig(SettingsStore{}, "window/main", {.width = 1280, .height = 720});
  EXPECT_EQ(fresh.width, 1280);
  EXPECT_FALSE(fresh.position);
}

// As on Wayland, where the window says (0, 0) wherever it is.
TEST_F(PersistenceTest, WithoutPlacesTheSavedOneStays) {
  saved = {{"window/main/position", "50 60"}, {"window/main/size", "1000 700"}};
  testing_support::FakeWindowSystem system(1.0F);
  system.places = false;
  testing_support::FakeWindow mainWindow({.width = 640, .height = 480, .position = glm::vec2{0, 0}}, 1.0F);
  ui.setWindowSystem(&system, &mainWindow);
  {
    SettingsStore store(std::make_unique<MapBackend>(&saved, 0.0));
    ui.setSettings(&store, "window/main");
    frame(0.0F);
    frame(1.0F);
    store.flush();
    ui.setSettings(nullptr);
  }
  EXPECT_EQ(saved.at("window/main/position"), "50 60");  // for a run that has places
  EXPECT_EQ(saved.at("window/main/size"), "640 480");
}

// Tabs A, B, C with a page each, detachable, kept under "tabs".
flecs::entity makeDetachableTabs(flecs::entity root) {
  const flecs::entity tabs = root.world().entity().child_of(makeWindow(root, {}))
                                 .set<Tabs>({.labels = {"A", "B", "C"}, .detachable = true, .group = "g"})
                                 .set<Persist>({"tabs"});
  makeLabel(tabs, "page a");
  makeLabel(tabs, "page b");
  makeLabel(tabs, "page c");
  return tabs;
}

// The Tabs inside each window detachTab() made, by the window's position.
std::vector<std::pair<glm::vec2, std::vector<std::string>>> detachedWindows(const flecs::world& world) {
  std::vector<std::pair<glm::vec2, std::vector<std::string>>> found;
  world.each([&](flecs::entity window, const NativeWindow& native) {
    if (!window.has<DetachedTabsWindow>()) {
      return;
    }
    window.children([&](flecs::entity c) {
      if (c.has<Tabs>()) {
        found.emplace_back(native.position.value_or(glm::vec2{-1.0F}), c.get<Tabs>().labels);
      }
    });
  });
  return found;
}

TEST_F(PersistenceTest, TornOffTabsAreTornOffAgainIntoWindowsWhereTheyWere) {
  SettingsStore store;
  ui.setSettings(&store);
  const flecs::entity tabs = makeDetachableTabs(root);
  frame(0.0F);
  // The user tears B off, then moves C into B's window and drags that window.
  const flecs::entity window = detachTab(tabs, 1, {400, 300});
  frame(0.1F);
  flecs::entity tornOff;
  window.children([&](flecs::entity c) {
    if (c.has<Tabs>()) {
      tornOff = c;
    }
  });
  ASSERT_TRUE(moveTab(tabs, 1, tornOff, 1));
  window.ensure<NativeWindow>().position = glm::vec2{500, 320};
  window.ensure<NativeWindow>().size = glm::vec2{300, 220};
  frame(0.2F);
  EXPECT_EQ(store.value("tabs/detached/count"), "1");
  EXPECT_EQ(store.get<std::vector<std::string>>("tabs/detached/0/labels"), (std::vector<std::string>{"B", "C"}));
  EXPECT_EQ(store.value("tabs/detached/0/selected"), "C");
  EXPECT_EQ(store.get<glm::vec2>("tabs/detached/0/position"), (glm::vec2{500, 320}));

  // The next run builds all three tabs into the bar; B and C go back into their window.
  flecs::world next;
  UiSystem nextUi{next};
  nextUi.setSettings(&store);
  const flecs::entity nextRoot = next.entity().set<Transform2D>({});
  const flecs::entity again = makeDetachableTabs(nextRoot);
  nextUi.update(nextRoot, {}, renderer);
  EXPECT_EQ(again.get<Tabs>().labels, (std::vector<std::string>{"A"}));
  const auto windows = detachedWindows(next);
  ASSERT_EQ(windows.size(), 1U);
  EXPECT_EQ(windows[0].first, (glm::vec2{500, 320}));
  EXPECT_EQ(windows[0].second, (std::vector<std::string>{"B", "C"}));

  // Moved back into the bar: nothing is torn off any more, and nothing is saved as such.
  next.each([&](flecs::entity w, const NativeWindow&) {
    w.children([&](flecs::entity c) {
      if (c.has<Tabs>()) {
        moveTab(c, 0, again, 1);
        moveTab(c, 0, again, 2);
      }
    });
  });
  nextUi.update(nextRoot, {}, renderer);
  nextUi.update(nextRoot, {}, renderer);
  EXPECT_TRUE(store.keys("tabs/detached/").empty());
}

// A detachable bar of group "g" with a page per label, kept under `key`.
flecs::entity makeBar(flecs::entity root, const char* key, const std::vector<std::string>& labels) {
  const flecs::entity tabs = root.world().entity().child_of(makeWindow(root, {}))
                                 .set<Tabs>({.labels = labels, .detachable = true, .group = "g"})
                                 .set<Persist>({key});
  for (const std::string& label : labels) {
    makeLabel(tabs, "page " + label);
  }
  return tabs;
}

TEST_F(PersistenceTest, ATabMovedToAnotherBarOfTheGroupGoesBackThere) {
  SettingsStore store;
  // Last run, the user dragged "x" from the left bar into the right one.
  store.set("left/order", std::vector<std::string>{"a", "b"});
  store.set("right/order", std::vector<std::string>{"c", "x"});
  store.setValue("right/selected", "c");
  for (const bool rightFirst : {false, true}) {
    flecs::world w;
    UiSystem u{w};
    u.setSettings(&store);
    const flecs::entity r = w.entity().set<Transform2D>({});
    // The code builds "x" into the left bar, as always.
    flecs::entity left;
    flecs::entity right;
    if (rightFirst) {
      right = makeBar(r, "right", {"c"});
      left = makeBar(r, "left", {"a", "b", "x"});
    } else {
      left = makeBar(r, "left", {"a", "b", "x"});
      right = makeBar(r, "right", {"c"});
    }
    u.update(r, {}, renderer);
    EXPECT_EQ(left.get<Tabs>().labels, (std::vector<std::string>{"a", "b"})) << rightFirst;
    EXPECT_EQ(right.get<Tabs>().labels, (std::vector<std::string>{"c", "x"})) << rightFirst;
    EXPECT_EQ(right.get<Tabs>().selected, 0) << rightFirst;
    // Its page went with it.
    bool pageMoved = false;
    right.children([&](flecs::entity c) {
      pageMoved = pageMoved || (c.has<TextVisual>() && c.get<TextVisual>().text == "page x");
    });
    EXPECT_TRUE(pageMoved) << rightFirst;
  }
}

TEST_F(PersistenceTest, ATabBothBarsClaimStaysWhereTheCodePutIt) {
  SettingsStore store;
  store.set("left/order", std::vector<std::string>{"a", "x"});
  store.set("right/order", std::vector<std::string>{"c", "x"});
  ui.setSettings(&store);
  const flecs::entity left = makeBar(root, "left", {"a", "x"});
  const flecs::entity right = makeBar(root, "right", {"c"});
  frame(0.0F);
  EXPECT_EQ(left.get<Tabs>().labels, (std::vector<std::string>{"a", "x"}));
  EXPECT_EQ(right.get<Tabs>().labels, (std::vector<std::string>{"c"}));
}

// A run of a program with settings: a world, its UI and a root.
struct Session {
  explicit Session(SettingsStore& store) { ui.setSettings(&store); }
  void frame(IRenderer& renderer) { ui.update(root, {}, renderer); }
  flecs::world world;
  UiSystem ui{world};
  flecs::entity root = world.entity().set<Transform2D>({});
};

using Labels = std::vector<std::string>;

flecs::entity rememberingBar(flecs::entity root, const char* key, const Labels& labels) {
  const flecs::entity tabs = makeBar(root, key, labels);
  tabs.ensure<Tabs>().rememberClosed = true;
  return tabs;
}

TEST_F(PersistenceTest, ClosedTabsStayClosedAndTabsNewSinceThenAreShown) {
  SettingsStore store;
  {
    Session run{store};
    const flecs::entity tabs = rememberingBar(run.root, "tabs", {"a", "b", "c", "d"});
    run.frame(renderer);
    // Two closed in one event handler, where flecs only queues what is added.
    tabs.observe<TabCloseRequested>([](TabCloseRequested& request) {
      closeTab(request.tabs, 1);
      closeTab(request.tabs, 0);
    });
    tabs.emit<TabCloseRequested>({.index = 1, .tabs = tabs});
    run.frame(renderer);
    run.frame(renderer);
    EXPECT_EQ(tabs.get<Tabs>().labels, (Labels{"c", "d"}));
    EXPECT_EQ(store.get<Labels>("tabs/closed"), (Labels{"b", "a"}));
  }
  Session next{store};
  const flecs::entity tabs = rememberingBar(next.root, "tabs", {"a", "new", "b", "c", "d"});
  next.frame(renderer);
  EXPECT_EQ(tabs.get<Tabs>().labels, (Labels{"c", "d", "new"}));
  EXPECT_EQ(tabs.get<ClosedTabs>().keys, (Labels{"b", "a"}));
  // The application adds one of them again: it is not closed any more.
  makeLabel(tabs, "page b");
  tabs.ensure<Tabs>().labels.emplace_back("b");
  next.frame(renderer);
  EXPECT_EQ(store.get<Labels>("tabs/closed"), (Labels{"a"}));
}

TEST_F(PersistenceTest, WithoutTheOptionClosedTabsComeBack) {
  SettingsStore store;
  {
    Session run{store};
    const flecs::entity tabs = makeBar(run.root, "tabs", {"a", "b"});
    run.frame(renderer);
    closeTab(tabs, 0);
    run.frame(renderer);
    EXPECT_FALSE(tabs.has<ClosedTabs>());
  }
  Session next{store};
  const flecs::entity tabs = makeBar(next.root, "tabs", {"a", "b"});
  next.frame(renderer);
  EXPECT_EQ(tabs.get<Tabs>().labels.size(), 2U);
}

TEST_F(PersistenceTest, ABarBuiltAnewWithItsOwnClosedTabsShowsAllAgain) {
  SettingsStore store;
  store.set("tabs/closed", Labels{"a", "b"});
  store.set("tabs/order", Labels{"c"});
  Session run{store};
  const flecs::entity tabs = rememberingBar(run.root, "tabs", {"a", "b", "c"}).set<ClosedTabs>({.keys = {"b"}});
  run.frame(renderer);
  EXPECT_EQ(tabs.get<Tabs>().labels, (Labels{"c", "a"}));
  EXPECT_EQ(store.get<Labels>("tabs/closed"), (Labels{"b"}));
}

TEST_F(PersistenceTest, ATabClosedInAWindowOfItsOwnStaysClosedAndAllTabsMayBeClosed) {
  SettingsStore store;
  {
    Session run{store};
    const flecs::entity tabs = rememberingBar(run.root, "tabs", {"a", "b", "c"});
    run.frame(renderer);
    const flecs::entity window = detachTab(tabs, 1, {400, 300});
    detachTab(tabs, 1, {500, 300});  // c, left open in its window
    run.frame(renderer);
    window.children([](flecs::entity e) {
      if (e.has<Tabs>()) {
        closeTab(e, 0);
      }
    });
    closeTab(tabs, 0);  // the bar is empty now
    run.frame(renderer);
    run.frame(renderer);
    EXPECT_EQ(store.get<Labels>("tabs/closed"), (Labels{"b", "a"}));
  }
  Session next{store};
  const flecs::entity tabs = rememberingBar(next.root, "tabs", {"a", "b", "c"});
  next.frame(renderer);
  EXPECT_TRUE(tabs.get<Tabs>().labels.empty());
  const auto windows = detachedWindows(next.world);
  ASSERT_EQ(windows.size(), 1U);
  EXPECT_EQ(windows[0].second, (Labels{"c"}));
}

TEST_F(PersistenceTest, ATabMovedToAnotherBarAndClosedThereStaysClosed) {
  for (const bool rightFirst : {false, true}) {
    SettingsStore store;
    store.set("left/order", Labels{"a"});
    store.set("right/order", Labels{"c"});
    store.set("right/closed", Labels{"x"});  // moved from left to right, then closed
    Session run{store};
    flecs::entity left;
    flecs::entity right;
    if (rightFirst) {
      right = rememberingBar(run.root, "right", {"c"});
      left = rememberingBar(run.root, "left", {"a", "x"});
    } else {
      left = rememberingBar(run.root, "left", {"a", "x"});
      right = rememberingBar(run.root, "right", {"c"});
    }
    run.frame(renderer);
    EXPECT_EQ(left.get<Tabs>().labels, (Labels{"a"})) << rightFirst;
    EXPECT_EQ(right.get<Tabs>().labels, (Labels{"c"})) << rightFirst;
  }
  // Opened again in the left bar, which has saved it since: it stays there.
  SettingsStore store;
  store.set("left/order", Labels{"a", "x"});
  store.set("right/closed", Labels{"x"});
  Session run{store};
  const flecs::entity left = rememberingBar(run.root, "left", {"a", "x"});
  rememberingBar(run.root, "right", {"c"});
  run.frame(renderer);
  EXPECT_EQ(left.get<Tabs>().labels, (Labels{"a", "x"}));
}

TEST_F(PersistenceTest, TabsWithTheSameLabelAreToldApartByTheirKeys) {
  SettingsStore store;
  for (int turn = 0; turn < 2; ++turn) {
    Session run{store};
    const flecs::entity tabs = rememberingBar(run.root, "tabs", {"Doc", "Doc"});
    tabs.ensure<Tabs>().keys = {"first", "second"};
    run.frame(renderer);
    if (turn == 0) {
      closeTab(tabs, 0);
      run.frame(renderer);
    }
    EXPECT_EQ(tabs.get<Tabs>().keys, (Labels{"second"})) << turn;
  }
}

TEST_F(PersistenceTest, TabsClosedInADockSpaceStayClosed) {
  SettingsStore store;
  const auto build = [](flecs::entity parent) {
    const flecs::entity dock = spawn(parent, DockSpace{.group = "d", .rememberClosed = true},
                                     LayoutItem{SizeRule::fixed(600), SizeRule::fixed(400)}, Persist{"dock"});
    const flecs::entity split = spawn(dock, SplitPane{});
    for (const Labels& labels : {Labels{"a", "b"}, Labels{"c"}}) {
      const flecs::entity stack = spawn(split, Tabs{.labels = labels, .detachable = true, .group = "d"});
      for (const std::string& label : labels) {
        makeLabel(stack, "page " + label);
      }
    }
    return dock;
  };
  const auto labelsIn = [](const flecs::world& in) {
    Labels found;
    in.each([&found](const Tabs& tabs) { found.insert(found.end(), tabs.labels.begin(), tabs.labels.end()); });
    std::ranges::sort(found);
    return found;
  };
  const auto stackWith = [](const flecs::world& in, const std::string& label) {
    flecs::entity found;
    in.each([&](flecs::entity e, const Tabs& tabs) {
      if (!tabs.labels.empty() && tabs.labels.front() == label) {
        found = e;
      }
    });
    return found;
  };
  {
    Session run{store};
    const flecs::entity dock = build(run.root);
    run.frame(renderer);
    closeTab(stackWith(run.world, "c"), 0);  // its stack goes with it
    detachTab(stackWith(run.world, "a"), 0, {100, 100});
    run.frame(renderer);
    run.frame(renderer);
    closeTab(stackWith(run.world, "a"), 0);  // in its window
    run.frame(renderer);
    EXPECT_EQ(dock.get<ClosedTabs>().keys, (Labels{"c", "a"}));
  }
  Session next{store};
  build(next.root);
  next.frame(renderer);
  next.frame(renderer);
  EXPECT_EQ(labelsIn(next.world), (Labels{"b"}));
}

TEST_F(PersistenceTest, ATextFieldKeepsItsDraftButAPasswordFieldNever) {
  // Saved by an older version: a draft, and a PIN it should not have kept.
  saved = {{"note/text", "half a sentence\nand a line"}, {"pin/text", "1234"}};
  SettingsStore store(std::make_unique<MapBackend>(&saved, 0.0));
  ui.setSettings(&store);
  const flecs::entity form = makeWindow(root, {});
  const flecs::entity note = world.entity().child_of(form).set<TextField>({.multiline = true}).set<Persist>({"note"});
  const flecs::entity pin = world.entity().child_of(form).set<TextField>({.password = true}).set<Persist>({"pin"});
  // Read-only: the program's text, not the user's.
  world.entity().child_of(form).set<TextField>({.text = "code", .readOnly = true}).set<Persist>({"code"});
  frame(0.0F);
  EXPECT_EQ(note.get<TextField>().text, "half a sentence\nand a line");
  EXPECT_EQ(pin.get<TextField>().text, "");
  note.ensure<TextField>().text = "edited";
  pin.ensure<TextField>().text = "9876";
  frame(0.1F);
  // Written at once (no delay): the draft, and no PIN, old or new.
  EXPECT_EQ(saved, (SettingsValues{{"note/text", "edited"}}));
}

}  // namespace
}  // namespace plum
