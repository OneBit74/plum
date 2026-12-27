// SPDX-License-Identifier: MPL-2.0
// ListView and bindList (rows only for what is in view), and the selection model lists share.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "plum/ecs/after_events.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/clone.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/widgets.hpp"
#include "ui_fixture.hpp"
#include "widgets/item_keys.hpp"

namespace {

using namespace plum;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

// --- The selection model ---

constexpr SelectionGesture kToggle{.toggle = true};
constexpr SelectionGesture kExtend{.extend = true};
constexpr SelectionGesture kExtendAdding{.toggle = true, .extend = true};

TEST(ItemSelectionTest, ClicksChooseOneToggleOrTakeARange) {
  const std::vector<std::uint64_t> order{10, 20, 30, 40, 50};
  ItemSelection s{.mode = SelectionMode::Multiple};
  EXPECT_TRUE(selectItem(s, order, 20));
  EXPECT_FALSE(selectItem(s, order, 20)) << "nothing new";
  EXPECT_TRUE(selectItem(s, order, 40, kExtend));
  EXPECT_THAT(s.keys, ElementsAre(20, 30, 40));
  EXPECT_EQ(s.current, 40U);
  EXPECT_TRUE(selectItem(s, order, 10, kExtend)) << "the anchor stays";
  EXPECT_THAT(s.keys, ElementsAre(10, 20));
  EXPECT_TRUE(selectItem(s, order, 40, kToggle));
  EXPECT_THAT(s.keys, ElementsAre(10, 20, 40));
  EXPECT_TRUE(selectItem(s, order, 50, kExtendAdding));
  EXPECT_THAT(s.keys, ElementsAre(10, 20, 40, 50));
  EXPECT_TRUE(selectItem(s, order, 20, kToggle));
  EXPECT_THAT(s.keys, ElementsAre(10, 40, 50));
  EXPECT_FALSE(isSelected(s, 20));
  EXPECT_TRUE(selectAllItems(s, order));
  EXPECT_FALSE(selectAllItems(s, order));
  EXPECT_THAT(s.keys, ElementsAre(10, 20, 30, 40, 50));
}

TEST(ItemSelectionTest, SingleKnowsNoGesturesAndNoneSelectsNothing) {
  const std::vector<std::uint64_t> order{1, 2, 3};
  ItemSelection s{.mode = SelectionMode::Single};
  EXPECT_TRUE(selectItem(s, order, 1));
  EXPECT_TRUE(selectItem(s, order, 3, kExtendAdding));
  EXPECT_THAT(s.keys, ElementsAre(3));
  EXPECT_FALSE(selectAllItems(s, order));
  s.mode = SelectionMode::None;
  EXPECT_FALSE(selectItem(s, order, 1));
  EXPECT_THAT(s.keys, ElementsAre(3));
}

TEST(ItemSelectionTest, ARangeFromAnItemThatIsGoneStartsAnew) {
  const std::vector<std::uint64_t> order{1, 2, 3};
  ItemSelection s{.mode = SelectionMode::Multiple, .keys = {9}, .current = 9, .anchor = 9};
  EXPECT_TRUE(selectItem(s, order, 2, kExtend));
  EXPECT_THAT(s.keys, ElementsAre(2));
  EXPECT_EQ(s.anchor, 2U);
}

TEST(ItemSelectionTest, KeysOfAnyKindBecomeNumbers) {
  enum class Kind : std::uint8_t { Two = 2 };
  EXPECT_EQ(itemKey(7), 7U);
  EXPECT_EQ(itemKey(Kind::Two), 2U);
  EXPECT_EQ(itemKey(std::string{"a"}), 0xaf63dc4c8601ec8cULL) << "the same on every system: it may be saved";
  EXPECT_NE(itemKey(1.5), itemKey(1.25));
}

TEST(ItemKeysTest, FindsKeysInOrderOutOfOrderAndDoubled) {
  detail::ItemKeys keys;
  keys.set({1, 5, 9});
  EXPECT_EQ(keys.find(5), 1U);
  EXPECT_EQ(keys.find(4), std::nullopt);
  keys.set({9, 1, 5, 1, 1});
  EXPECT_EQ(keys.find(5), 2U);
  EXPECT_EQ(keys.find(1), 1U);
  EXPECT_EQ(keys.idAt(3), (detail::ItemId{.key = 1, .nth = 1}));
  EXPECT_EQ(keys.find(detail::ItemId{.key = 1, .nth = 2}), 4U);
  EXPECT_EQ(keys.find(detail::ItemId{.key = 1, .nth = 3}), std::nullopt);
  EXPECT_EQ(keys.find(detail::ItemId{.key = 5, .nth = 1}), std::nullopt);
}

// --- The widget ---

struct Task {
  int id{0};
  std::string title{};
  bool done{false};
  friend bool operator==(const Task&, const Task&) = default;
};

constexpr float kHeight = 20.0F;
constexpr float kView = 100.0F;  // five rows
constexpr int kCount = 1000;
constexpr KeyModifiers kShift{.shift = true};
constexpr KeyModifiers kControl{.control = true};
constexpr KeyModifiers kCommand{.super = true};

class ListViewTest : public testing_support::UiFixture {
 protected:
  void SetUp() override {
    setShortcutStyle(world, ShortcutStyle::Standard);
    tasks.mutate([](std::vector<Task>& v) {
      for (int i = 0; i < kCount; ++i) {
        v.push_back({.id = i, .title = "Task " + std::to_string(i)});
      }
    });
  }

  // A list that is its own scroll container, as people write them.
  void makeList(SelectionMode mode = SelectionMode::None, Transform2D placement = {.position = {50, 50}}) {
    list = spawn(root, placement, LayoutContainer{.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch},
                 LayoutItem{SizeRule::fixed(200), SizeRule::fixed(kView)}, ScrollContainer{.smooth = false},
                 ListView{.selection = {.mode = mode}});
    bindRows();
    observe();
    step();
  }
  void bindRows() {
    const auto makeRow = [this](flecs::entity parent, const State<Task>& task) {
      ++made;
      const flecs::entity row = spawn(parent, LayoutContainer{}, LayoutItem{SizeRule::grow(), SizeRule::fixed(rowSize)});
      const flecs::entity label = spawn(row, TextVisual{});
      bindText(label, [task] { return task.get().title; });
      states[task.peek().id] = task;
      return row;
    };
    bindList(list, tasks, [](const Task& t) { return t.id; }, makeRow);
  }
  void observe() {
    list.observe<ListSelectionChanged>([this](ListSelectionChanged& e) { changes.push_back(e.index); });
    list.observe<ListActivated>([this](ListActivated& e) { activated.push_back(e.key); });
  }

  void step(PointerState pointer = {}, std::vector<InputEvent> events = {}) {
    seconds += 1.0F;  // clicks are apart
    frame(std::move(pointer), std::move(events), seconds);
  }
  void key(Key k, KeyModifiers modifiers = {}) {
    step({}, {KeyEvent{.key = k, .action = KeyAction::Press, .modifiers = modifiers}});
    step();  // the focus and the scrolling follow
  }
  void clickRow(int id, KeyModifiers modifiers = {}) {
    const glm::vec2 at = center(row(id));
    step({.position = at, .primaryDown = true, .modifiers = modifiers});
    step({.position = at, .modifiers = modifiers});
    step();
  }
  void scrollTo(float y) {
    scroller().ensure<ScrollState>().offset.y = y;
    scroller().modified<ScrollState>();
    step();
  }
  flecs::entity scroller() {
    flecs::entity e = list;
    while (!e.has<ScrollContainer>()) {
      e = e.parent();
    }
    return e;
  }
  flecs::entity row(int id) { return listRow(list, itemKey(id)); }
  std::vector<flecs::entity> rows() {
    std::vector<flecs::entity> found;
    list.children([&](flecs::entity child) {
      if (child.has<ListRow>()) {
        found.push_back(child);
      }
    });
    return found;
  }
  std::string text(flecs::entity r) {
    std::string found;
    r.children([&](flecs::entity child) {
      if (const TextVisual* visual = child.try_get<TextVisual>()) {
        found = visual->text;
      }
    });
    return found;
  }
  // A row's top in the scroll container's view.
  float topOf(flecs::entity r) {
    const glm::mat3 toView = glm::inverse(scroller().get<WorldTransform2D>().matrix);
    return glm::vec2{toView * r.get<WorldTransform2D>().matrix * glm::vec3{0.0F, 0.0F, 1.0F}}.y;
  }
  // Every place in view shows its item, complete.
  void expectViewFilled(const std::string& what) {
    SCOPED_TRACE(what);
    const float offset = scroller().get<ScrollState>().offset.y;
    const int first = static_cast<int>(offset / kHeight);
    for (int i = first; i < first + 5; ++i) {
      ASSERT_TRUE(row(i).is_valid()) << i;
      EXPECT_EQ(text(row(i)), "Task " + std::to_string(i));
      EXPECT_NEAR(topOf(row(i)), (static_cast<float>(i) * kHeight) - offset, 0.5F);
      EXPECT_FLOAT_EQ(row(i).get<LayoutRect>().size.y, kHeight);
    }
  }
  std::vector<std::uint64_t> selected() { return list.get<ListView>().selection.keys; }
  flecs::entity focused() { return ui.focus().focused(); }

  State<std::vector<Task>> tasks;
  std::map<int, State<Task>> states;  // of the rows made, by id
  flecs::entity list;
  std::vector<std::size_t> changes;
  std::vector<std::uint64_t> activated;
  float rowSize{kHeight};
  float seconds{0.0F};
  int made{0};
};

TEST_F(ListViewTest, TheFocusOfARemovedRowGoesToTheSameControlOfTheNextItem) {
  for (const SelectionMode mode : {SelectionMode::None, SelectionMode::Single}) {
    SCOPED_TRACE(static_cast<int>(mode));
    tasks.mutate([](std::vector<Task>& v) {
      v.clear();
      for (int i = 0; i < kCount; ++i) {
        v.push_back({.id = i, .title = "Task " + std::to_string(i)});
      }
    });
    std::map<int, flecs::entity> buttons;
    list = spawn(root, LayoutContainer{.align = LayoutAlign::Stretch}, LayoutItem{SizeRule::fixed(200), SizeRule::fixed(kView)},
                 ScrollContainer{.smooth = false}, ListView{.selection = {.mode = mode}, .rowHeight = kHeight}, FocusMovesToNextRow{});
    bindList(list, tasks, &Task::id, [&buttons](flecs::entity parent, const State<Task>& task) {
      const flecs::entity row = spawn(parent, LayoutContainer{.direction = LayoutDirection::Row});
      spawn(row, LayoutItem{SizeRule::fixed(20), SizeRule::fixed(10)}, Interactive{}, Focusable{});
      buttons[task.peek().id] = spawn(row, LayoutItem{SizeRule::fixed(20), SizeRule::fixed(10)}, Interactive{}, Focusable{});
      return row;
    });
    step();
    step();
    const auto drop = [this](int first, int end) {
      tasks.mutate([=](std::vector<Task>& v) { std::erase_if(v, [=](const Task& t) { return t.id >= first && t.id < end; }); });
      step();
      step();
    };
    ui.focus().focus(buttons[2]);
    drop(2, 3);
    EXPECT_EQ(focused(), buttons[3]);
    drop(3, 500);  // the next one had no row yet
    ASSERT_TRUE(row(500).is_valid());
    EXPECT_EQ(focused(), buttons[500]);
    step();
    EXPECT_GE(topOf(row(500)), 0.0F);
    EXPECT_LE(topOf(row(500)), kView - kHeight);
    drop(500, kCount);  // the last ones: back
    EXPECT_EQ(focused(), buttons[1]);
    drop(0, 2);
    EXPECT_FALSE(focused().is_valid());
    list.destruct();
    step();
  }
}

TEST_F(ListViewTest, OnlyWhatIsInViewHasRowsAndTheContentIsAsHighAsAll) {
  makeList();
  EXPECT_LE(rows().size(), 5U + 9U);
  EXPECT_LE(made, 32) << "what is made before the height is known";
  EXPECT_FLOAT_EQ(list.get<ScrollState>().content.y, kCount * kHeight);
  expectViewFilled("in the first frame");
  EXPECT_FALSE(row(0).has<Interactive>()) << "without a selection rows are as with bindEach";
  EXPECT_FALSE(row(0).has<Focusable>());
}

TEST_F(ListViewTest, AJumpToTheMiddleShowsCompleteRowsInThatFrame) {
  makeList();
  scrollTo(500.0F * kHeight);
  expectViewFilled("after the jump");
  EXPECT_LE(rows().size(), 5U + 18U);
  EXPECT_FALSE(row(0).is_valid());
  EXPECT_FLOAT_EQ(list.get<ScrollState>().content.y, kCount * kHeight);
  // The scrollbar's thumb pulled down.
  const glm::vec4 thumb = scrollbarThumb(list.get<ScrollContainer>(), list.get<ScrollState>(), 1);
  const glm::vec2 on = glm::vec2{50.0F} + glm::vec2{thumb.x + (thumb.z * 0.5F), thumb.y + (thumb.w * 0.5F)};
  step({.position = on, .primaryDown = true});
  step({.position = on + glm::vec2{0.0F, 20.0F}, .primaryDown = true});
  EXPECT_GT(list.get<ScrollState>().offset.y, 600.0F * kHeight);
  expectViewFilled("after the thumb");
  scrollTo(1.0e6F);
  EXPECT_TRUE(row(kCount - 1).is_valid());
}

TEST_F(ListViewTest, ItWorksInAnyScrollContainerAfterOtherContentAndTurned) {
  const flecs::entity scroll = spawn(root, Transform2D{.position = {300, 60}, .rotation = 0.5F, .scale = {1.2F, 1.2F}},
                                     LayoutContainer{.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch},
                                     LayoutItem{SizeRule::fixed(200), SizeRule::fixed(kView)}, ScrollContainer{.smooth = false});
  spawn(scroll, LayoutItem{SizeRule::grow(), SizeRule::fixed(300)});
  const flecs::entity inner = spawn(scroll, LayoutContainer{.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch});
  list = spawn(inner, ListView{.selection = {.mode = SelectionMode::Single}},
               LayoutContainer{.direction = LayoutDirection::Column, .padding = {0, 7, 0, 0}, .gap = 5, .align = LayoutAlign::Stretch});
  const flecs::entity header = spawn(list, LayoutItem{SizeRule::grow(), SizeRule::fixed(33)});
  bindRows();
  observe();
  step();
  const float top = 300.0F + 7.0F + 33.0F + 5.0F;
  scrollTo(top + (400.0F * (kHeight + 5.0F)));
  EXPECT_LE(rows().size(), 5U + 18U);
  for (int i = 400; i < 404; ++i) {
    ASSERT_TRUE(row(i).is_valid()) << i;
    EXPECT_NEAR(topOf(row(i)), static_cast<float>(i - 400) * (kHeight + 5.0F), 0.5F);
  }
  EXPECT_TRUE(header.is_alive());
  clickRow(402);
  EXPECT_THAT(selected(), ElementsAre(402));
  key(Key::PageDown);  // four rows fit: three further
  EXPECT_THAT(selected(), ElementsAre(405));
  step();
  EXPECT_GE(topOf(row(405)), -0.5F);
  EXPECT_LE(topOf(row(405)) + kHeight, kView + 0.5F);
}

TEST_F(ListViewTest, OutsideAScrollContainerEveryItemHasARow) {
  tasks.mutate([](std::vector<Task>& v) { v.resize(60); });
  list = spawn(root, Transform2D{}, ListView{});
  bindRows();
  step();
  EXPECT_EQ(rows().size(), 60U);
}

// A page that is not shown must not make all rows; shown, it is complete at once.
TEST_F(ListViewTest, AHiddenListMakesFewRows) {
  makeList();
  const flecs::entity page = spawn(root, Transform2D{}, LayoutContainer{}, Hidden{});
  list = spawn(page, LayoutContainer{.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch},
               LayoutItem{SizeRule::fixed(200), SizeRule::fixed(kView)}, ScrollContainer{.smooth = false}, ListView{});
  bindRows();
  step();
  EXPECT_LE(rows().size(), 32U);
  page.remove<Hidden>();
  step();
  expectViewFilled("when shown");
  EXPECT_LE(rows().size(), 5U + 9U);
}

TEST_F(ListViewTest, AGivenRowHeightHoldsForAllRowsAndMakesNoMore) {
  list = spawn(root, Transform2D{}, LayoutContainer{.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch},
               LayoutItem{SizeRule::fixed(200), SizeRule::fixed(kView)}, ScrollContainer{.smooth = false}, ListView{.rowHeight = 25.0F});
  bindRows();
  step();
  EXPECT_FLOAT_EQ(list.get<ScrollState>().content.y, kCount * 25.0F);
  EXPECT_FLOAT_EQ(row(1).get<LayoutRect>().size.y, 25.0F);
}

// Another text size, say: all rows change, and the places of those that do not exist follow.
TEST_F(ListViewTest, RowsThatAllBecomeHigherAreMeasuredAgain) {
  makeList();
  rowSize = 30.0F;
  for (const flecs::entity r : rows()) {
    r.ensure<LayoutItem>().height = SizeRule::fixed(rowSize);
    r.modified<LayoutItem>();
  }
  step();
  EXPECT_FLOAT_EQ(list.get<ScrollState>().content.y, kCount * 30.0F);
}

TEST_F(ListViewTest, ChangesOfTheListAndOfRowsMeetAsInBindEach) {
  makeList();
  const flecs::entity third = row(2);
  // A row writes its item: the list has it, others stay.
  states[2].mutate([](Task& t) { t.title = "changed"; });
  step();
  EXPECT_EQ(tasks.peek()[2].title, "changed");
  EXPECT_EQ(text(third), "changed");
  // The list moves items: the row goes with its item, new ones are complete.
  tasks.mutate([](std::vector<Task>& v) { v.insert(v.begin(), {.id = 5000, .title = "first"}); });
  step();
  EXPECT_EQ(row(2), third);
  EXPECT_EQ(third.get<ListRow>().index, 3U);
  EXPECT_EQ(text(row(5000)), "first");
  states[2].mutate([](Task& t) { t.done = true; });  // at its new place
  step();
  EXPECT_TRUE(tasks.peek()[3].done);
  // Both at once: the list wins.
  states[2].mutate([](Task& t) { t.title = "row"; });
  tasks.mutate([](std::vector<Task>& v) { v[3].title = "list"; });
  step();
  EXPECT_EQ(tasks.peek()[3].title, "list");
  EXPECT_EQ(text(third), "list");
  tasks.mutate([](std::vector<Task>& v) { v.clear(); });
  step();
  EXPECT_THAT(rows(), IsEmpty());
}

// Two rows that write in one frame, in two rounds of the bindings: neither is lost.
TEST_F(ListViewTest, ARowThatFollowsAnotherOneWritesToo) {
  makeList();
  effect(row(3), [this](flecs::entity) {
    if (tasks.get()[2].done) {
      states[3].mutate([](Task& t) { t.done = true; });
    }
  });
  step();
  states[2].mutate([](Task& t) { t.done = true; });
  step();
  step();
  EXPECT_TRUE(tasks.peek()[2].done);
  EXPECT_TRUE(tasks.peek()[3].done);
}

// What a handler does to the list shows in the frame of the handler.
TEST_F(ListViewTest, AListChangedByAHandlerIsCompleteInThatFrame) {
  makeList();
  const flecs::entity button = spawn(root, Transform2D{.position = {400, 400}}, BoxVisual{.size = {40, 40}}, Interactive{});
  button.observe<Click>([this](Click&) {
    tasks.mutate([](std::vector<Task>& v) {
      std::ranges::reverse(v);
      v[1].title = "renamed";
    });
  });
  step({.position = {400, 400}, .primaryDown = true});
  step({.position = {400, 400}});
  EXPECT_EQ(text(row(999)), "Task 999");
  EXPECT_EQ(text(row(998)), "renamed");
  EXPECT_NEAR(topOf(row(998)), kHeight, 0.5F);
}

TEST_F(ListViewTest, EqualKeysKeepARowEach) {
  tasks.set({{.id = 1, .title = "a"}, {.id = 2, .title = "b"}, {.id = 1, .title = "c"}});
  makeList();
  ASSERT_EQ(rows().size(), 3U);
  const std::vector<flecs::entity> before = rows();
  tasks.mutate([](std::vector<Task>& v) { v.push_back({.id = 3, .title = "d"}); });
  step();
  ASSERT_EQ(rows().size(), 4U);
  std::vector<flecs::entity> after = rows();
  EXPECT_EQ(text(after[2]), "c");
  after.pop_back();
  EXPECT_EQ(after, before) << "matched in order";
}

TEST_F(ListViewTest, ARowSomeoneDeletedIsMadeAgainAndAnItemMayHaveNone) {
  makeList();
  row(2).destruct();
  step();
  EXPECT_EQ(text(row(2)), "Task 2");
  const State<std::vector<int>> numbers{std::vector{1, 2, 3}};
  const flecs::entity other = spawn(root, Transform2D{}, ListView{.rowHeight = 10.0F});
  const auto makeRow = [](flecs::entity parent, const State<int>& n, const State<std::size_t>& index) {
    EXPECT_EQ(index.peek() + 1, static_cast<std::size_t>(n.peek()));
    return n.peek() == 2 ? flecs::entity{} : spawn(parent, LayoutItem{SizeRule::fixed(10), SizeRule::fixed(10)});
  };
  bindList(other, numbers, [](int n) { return n; }, makeRow);
  step();
  EXPECT_FLOAT_EQ(listRow(other, 3).get<Transform2D>().position.y, 20.0F);
}

TEST_F(ListViewTest, BindingAgainReplacesTheRowsAndDeletingTheListIsFine) {
  makeList();
  const flecs::entity old = row(0);
  const State<std::vector<Task>> others{std::vector<Task>{{.id = 0, .title = "other"}}};
  const auto makeRow = [](flecs::entity parent, const State<Task>& t) {
    return spawn(parent, TextVisual{.text = t.peek().title}, LayoutItem{SizeRule::grow(), SizeRule::fixed(kHeight)});
  };
  bindList(list, others, [](const Task& t) { return t.id; }, makeRow);
  step();
  EXPECT_FALSE(old.is_alive());
  EXPECT_EQ(rows().size(), 1U);
  EXPECT_EQ(list.get<Bindings>().list.size(), 1U);
  tasks.mutate([](std::vector<Task>& v) { v.clear(); });
  step();
  EXPECT_EQ(rows().size(), 1U);
  list.destruct();
  step();
}

// A copy has the look of the list, not its items: it is given its own.
TEST_F(ListViewTest, ACopyTakesItemsOfItsOwn) {
  makeList(SelectionMode::Single);
  list = cloneSubtree(list, root);
  step();
  bindRows();
  step();
  expectViewFilled("the copy");
}

// --- Rows that must stay ---

TEST_F(ListViewTest, RowsWithTheFocusOrThePressStayWhileScrolledAway) {
  makeList();
  const flecs::entity field = spawn(row(1), TextField{}, LayoutItem{SizeRule::fixed(60), SizeRule::fixed(15)});
  const flecs::entity knob = spawn(row(2), LayoutItem{SizeRule::fixed(15), SizeRule::fixed(15)}, Interactive{});
  step();
  requestFocus(world, field);
  step();
  ASSERT_EQ(focused(), field);
  scrollTo(500.0F * kHeight);
  ASSERT_TRUE(field.is_alive());
  EXPECT_EQ(focused(), field);
  EXPECT_FALSE(knob.is_alive());
  expectViewFilled("with a row kept above");
  scrollTo(0.0F);
  const flecs::entity held = spawn(row(3), LayoutItem{SizeRule::fixed(15), SizeRule::fixed(15)}, Interactive{});
  step();
  const glm::vec2 at = center(held);
  step({.position = at, .primaryDown = true});
  list.ensure<ScrollState>().offset.y = 300.0F * kHeight;
  list.modified<ScrollState>();
  step({.position = at, .primaryDown = true});
  EXPECT_TRUE(held.is_alive());
  EXPECT_FALSE(row(5).is_valid());
}

// --- Selection ---

TEST_F(ListViewTest, ClicksSelectWithModifiersAndTellTheApplication) {
  makeList(SelectionMode::Multiple);
  clickRow(1);
  EXPECT_THAT(selected(), ElementsAre(1));
  EXPECT_TRUE(row(1).has<RowSelected>());
  EXPECT_EQ(focused(), row(1));
  clickRow(3, kShift);
  EXPECT_THAT(selected(), ElementsAre(1, 2, 3));
  clickRow(2, kControl);
  EXPECT_THAT(selected(), ElementsAre(1, 3));
  EXPECT_FALSE(row(2).has<RowSelected>());
  clickRow(4);
  EXPECT_THAT(selected(), ElementsAre(4));
  EXPECT_THAT(changes, ElementsAre(1, 3, 2, 4));
  clickRow(4);
  EXPECT_EQ(changes.size(), 4U) << "nothing changed";
  EXPECT_THAT(activated, IsEmpty()) << "the clicks were seconds apart";
}

TEST_F(ListViewTest, ADoubleClickActivatesAlsoInATurnedList) {
  makeList(SelectionMode::Single, {.position = {400, 100}, .rotation = 0.7F, .scale = {1.5F, 1.5F}});
  scrollTo(200.0F * kHeight);
  const glm::vec2 at = center(row(202));
  frame({.position = at, .primaryDown = true}, {}, seconds);
  frame({.position = at}, {}, seconds + 0.05F);
  frame({.position = at, .primaryDown = true}, {}, seconds + 0.1F);
  frame({.position = at}, {}, seconds + 0.15F);
  EXPECT_THAT(selected(), ElementsAre(202));
  EXPECT_THAT(activated, ElementsAre(202));
  EXPECT_THAT(changes, ElementsAre(202));
}

TEST_F(ListViewTest, TheKeyboardMovesExtendsAndKeepsTheItemInView) {
  makeList(SelectionMode::Multiple);
  step({}, {KeyEvent{.key = Key::Tab}});
  ASSERT_EQ(focused(), row(0)) << "one Tab stop: the first row";
  key(Key::Down);
  EXPECT_THAT(selected(), ElementsAre(1));
  EXPECT_EQ(list.get<ScrollState>().offset.y, 0.0F) << "the arrow does not scroll the container too";
  key(Key::Down, kShift);
  key(Key::Down, kShift);
  EXPECT_THAT(selected(), ElementsAre(1, 2, 3));
  key(Key::Up, kShift);
  EXPECT_THAT(selected(), ElementsAre(1, 2));
  key(Key::Down, kControl);
  key(Key::Down, kControl);
  EXPECT_THAT(selected(), ElementsAre(1, 2)) << "only gone there";
  EXPECT_EQ(focused(), row(4));
  key(Key::Space);
  EXPECT_THAT(selected(), ElementsAre(1, 2, 4));
  key(Key::PageDown);
  EXPECT_THAT(selected(), ElementsAre(8));
  EXPECT_NEAR(topOf(row(8)), kView - kHeight, 0.5F);
  key(Key::End);
  EXPECT_THAT(selected(), ElementsAre(kCount - 1));
  EXPECT_EQ(focused(), row(kCount - 1));
  EXPECT_NEAR(topOf(row(kCount - 1)), kView - kHeight, 0.5F);
  key(Key::Enter);
  EXPECT_THAT(activated, ElementsAre(kCount - 1));
  key(Key::Home);
  EXPECT_THAT(selected(), ElementsAre(0));
  EXPECT_NEAR(topOf(row(0)), 0.0F, 0.5F);
  key(Key::End, kShift);
  EXPECT_EQ(selected().size(), static_cast<std::size_t>(kCount));
  key(Key::Home);
  key(Key::A, kControl);
  EXPECT_EQ(selected().size(), static_cast<std::size_t>(kCount));
}

TEST_F(ListViewTest, ExtendingWithNothingSelectedStartsAtTheFocusedRow) {
  makeList(SelectionMode::Multiple);
  step({}, {KeyEvent{.key = Key::Tab}});
  ASSERT_EQ(focused(), row(0));
  key(Key::Down, kShift);
  EXPECT_THAT(selected(), ElementsAre(0, 1));
  key(Key::Down, kShift);
  EXPECT_THAT(selected(), ElementsAre(0, 1, 2));
}

TEST_F(ListViewTest, SeveralKeysInOneFrameCountEach) {
  makeList(SelectionMode::Single);
  clickRow(0);
  step({}, {KeyEvent{.key = Key::Down}, KeyEvent{.key = Key::Down}, KeyEvent{.key = Key::Down}});
  EXPECT_THAT(selected(), ElementsAre(3));
}

TEST_F(ListViewTest, TypingGoesToTheNextItemWhoseTextStartsWithIt) {
  makeList(SelectionMode::Single);
  requestFocus(world, row(0));
  step();
  type(U"t");
  EXPECT_TRUE(selected().empty()) << "without a text function typing is nobody's";
  bindList(
      list, tasks, [](const Task& t) { return t.id; },
      [](flecs::entity parent, const State<Task>&) { return spawn(parent, LayoutItem{SizeRule::grow(), SizeRule::fixed(kHeight)}); },
      &Task::title);
  tasks.mutate([](std::vector<Task>& v) {
    v[700].title = "zebra";
    v[701].title = "Zoo";
    v[3].title = "\u00C4pfel";
  });
  step();
  requestFocus(world, row(0));
  step();
  const auto typed = [this](const std::u32string& text) {
    std::vector<InputEvent> events;
    for (const char32_t c : text) {
      events.emplace_back(TextEvent{c});
    }
    seconds += 2.0F;
    step({}, std::move(events));
    step();
  };
  typed(U"Z");  // out of view: no row yet
  EXPECT_THAT(selected(), ElementsAre(700));
  EXPECT_EQ(focused(), row(700));
  EXPECT_GE(topOf(row(700)), 0.0F);
  EXPECT_LT(topOf(row(700)), kView);
  EXPECT_THAT(changes, ElementsAre(700U));
  typed(U"z");  // the next one
  EXPECT_THAT(selected(), ElementsAre(701));
  typed(U"z");  // and round
  EXPECT_THAT(selected(), ElementsAre(700));
  typed(U"zo");  // a longer start
  EXPECT_THAT(selected(), ElementsAre(701));
  typed(U"\u00C4");
  EXPECT_THAT(selected(), ElementsAre(3));
  typed(U"task ");  // the space selects (as a key), it is no part of the search
  EXPECT_THAT(selected(), ElementsAre(4));
  typed(U"q");
  EXPECT_THAT(selected(), ElementsAre(4)) << "nothing starts with it";
}

TEST_F(ListViewTest, OnAMacCommandTogglesAndGoesToTheEnds) {
  makeList(SelectionMode::Multiple);
  setShortcutStyle(world, ShortcutStyle::Mac);
  clickRow(1);
  clickRow(3, kCommand);
  EXPECT_THAT(selected(), ElementsAre(1, 3));
  key(Key::Down, kCommand);
  EXPECT_THAT(selected(), ElementsAre(kCount - 1));
  key(Key::A, kCommand);
  EXPECT_EQ(selected().size(), static_cast<std::size_t>(kCount));
}

TEST_F(ListViewTest, KeysOfControlsInARowAreTheirs) {
  makeList(SelectionMode::Single);
  int pressed = 0;
  makeButton(row(1), "x").observe<Click>([&](Click& click) {
    ++pressed;
    click.handled = true;
  });
  const flecs::entity field = spawn(row(2), TextField{}, LayoutItem{SizeRule::fixed(60), SizeRule::fixed(15)});
  step();
  flecs::entity button;
  row(1).children([&](flecs::entity child) { button = child.has<Button>() ? child : button; });
  requestFocus(world, button);
  step();
  key(Key::Enter);
  key(Key::Space);
  EXPECT_EQ(pressed, 2);
  EXPECT_THAT(activated, IsEmpty());
  EXPECT_THAT(selected(), IsEmpty());
  key(Key::Down);  // the button has no use for it: from its row on
  EXPECT_THAT(selected(), ElementsAre(2));
  requestFocus(world, field);
  step();
  key(Key::Home);
  EXPECT_THAT(selected(), ElementsAre(2));
  EXPECT_EQ(focused(), field);
}

TEST_F(ListViewTest, AnItemWithoutARowIsScrolledIntoView) {
  makeList();
  scrollToItem(list, itemKey(700));
  step();
  step();
  ASSERT_TRUE(row(700).is_valid());
  EXPECT_NEAR(topOf(row(700)), kView - kHeight, 0.5F);
  expectViewFilled("there");
  scrollToItem(list, itemKey(123456));  // not in the list
  step();
  step();
  expectViewFilled("still there");
}

TEST_F(ListViewTest, ACurrentItemSetFromCodeIsScrolledIntoViewWithoutTakingTheFocus) {
  makeList(SelectionMode::Single);
  const State<ItemSelection> selection{ItemSelection{.mode = SelectionMode::Single, .keys = {400}}};
  bind(list, &ListView::selection, selection);
  step();
  step();
  ASSERT_TRUE(row(400).is_valid());
  EXPECT_TRUE(row(400).has<RowSelected>());
  EXPECT_LE(topOf(row(400)) + kHeight, kView + 0.5F);
  EXPECT_FALSE(focused().is_valid());
  EXPECT_THAT(changes, IsEmpty());
  clickRow(399);
  EXPECT_THAT(selection.peek().keys, ElementsAre(399));
}

// Deleting the current item: the keyboard goes on from its place.
TEST_F(ListViewTest, AfterTheCurrentItemIsDeletedTheOneInItsPlaceIsCurrent) {
  makeList(SelectionMode::Single);
  scrollTo(100.0F * kHeight);
  clickRow(102);
  tasks.mutate([](std::vector<Task>& v) { v.erase(v.begin() + 102); });
  step();
  step();
  step();
  EXPECT_EQ(focused(), row(103));
  EXPECT_FLOAT_EQ(list.get<ScrollState>().offset.y, 100.0F * kHeight);
  key(Key::Down);
  EXPECT_THAT(selected(), ElementsAre(104));
}

TEST_F(ListViewTest, TheModeMayChange) {
  makeList(SelectionMode::Multiple);
  const flecs::entity first = row(0);
  clickRow(0);
  list.ensure<ListView>().selection.mode = SelectionMode::None;
  list.modified<ListView>();
  step();
  EXPECT_EQ(row(0), first);
  EXPECT_FALSE(first.has<Interactive>() || first.has<Focusable>() || first.has<RowSelected>());
  list.ensure<ListView>().selection = {.mode = SelectionMode::Single};
  list.modified<ListView>();
  step();
  clickRow(0);
  EXPECT_THAT(selected(), ElementsAre(0));
  EXPECT_THAT(changes, ElementsAre(0, 0)) << "one handler for each click";
}

// The handler deletes the list, or changes its items, while it is told.
TEST_F(ListViewTest, HandlersMayDeleteTheList) {
  makeList(SelectionMode::Single);
  list.observe<ListActivated>([this](ListActivated&) {
    afterEvents(world, [this] { list.destruct(); });
  });
  clickRow(1);
  key(Key::Enter);
  EXPECT_FALSE(list.is_alive());
}

TEST_F(ListViewTest, AnIdleListMakesNothingAndWritesNothing) {
  makeList(SelectionMode::Multiple);
  clickRow(1);
  step();
  const int before = made;
  int written = 0;
  world.observer<const BoxVisual>().event(flecs::OnSet).each([&](flecs::entity e, const BoxVisual&) {
    written += e.has<ScrollbarTrack>() ? 0 : 1;  // PLUM_VERIFY_LAYOUT places those again
  });
  world.observer<const ListRow>().event(flecs::OnSet).each([&](flecs::entity, const ListRow&) { ++written; });
  step();
  step();
  EXPECT_EQ(made, before);
  EXPECT_EQ(written, 0);
}

TEST_F(ListViewTest, TheSelectionIsDescribedForTools) {
  registerReflection(world);
  makeList(SelectionMode::Multiple);
  clickRow(1);
  EXPECT_EQ(readField<ListView>(list, "selection.keys"), "[1]");
  EXPECT_TRUE(writeField<ListView>(list, "selection.mode", "\"Single\""));
  EXPECT_TRUE(writeField<ListView>(list, "selection.keys", "[2]"));
  EXPECT_THAT(selected(), ElementsAre(2));
}

}  // namespace
