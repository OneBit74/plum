// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "plum/core/state.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/ui_thread.hpp"
#include "plum/ecs/widgets.hpp"
#include "ui_fixture.hpp"

namespace {

using plum::State;

// --- State ---

TEST(StateTest, SetChangesTheVersionOnlyWhenTheValueChanges) {
  State<int> count{1};
  EXPECT_EQ(count.get(), 1);
  const std::uint64_t first = count.version();
  EXPECT_FALSE(count.set(1));
  EXPECT_EQ(count.version(), first);
  EXPECT_TRUE(count.set(2));
  EXPECT_EQ(count.get(), 2);
  EXPECT_GT(count.version(), first);
}

TEST(StateTest, CopiesShareOneValueAndMutateAlwaysCounts) {
  State<std::vector<int>> items;
  // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): what is tested
  const State<std::vector<int>> copy = items;
  EXPECT_TRUE(copy.sameAs(items));
  const std::uint64_t before = items.version();
  items.mutate([](std::vector<int>& v) { v.push_back(7); });
  EXPECT_EQ(copy.get(), std::vector<int>{7});
  EXPECT_GT(copy.version(), before);
  EXPECT_FALSE(State<int>{1}.sameAs(State<int>{1}));
}

TEST(StateTest, ReadsAreRecordedOnlyInsideAScopeAndNotByPeek) {
  State<int> a{1};
  State<int> b{2};
  std::vector<plum::detail::StateRead> reads;
  (void)a.get();  // outside: nothing recorded anywhere
  {
    const plum::detail::StateReadScope scope(reads);
    (void)a.get();
    (void)a.get();  // once only
    (void)b.peek();
  }
  ASSERT_EQ(reads.size(), 1U);
  EXPECT_TRUE(plum::detail::readsCurrent(reads));
  a.set(5);
  EXPECT_FALSE(plum::detail::readsCurrent(reads));
}

// --- Bindings ---

class BindingsTest : public plum::testing_support::UiFixture {
 protected:
  void frame(std::vector<plum::InputEvent> events = {}) {
    ui.update(root, {.pointer = {.inside = true}, .events = events}, renderer);
  }
  static plum::InputEvent press(plum::Key key) {
    return plum::KeyEvent{.key = key, .action = plum::KeyAction::Press};
  }

  flecs::entity window = plum::makeWindow(root, {});
};

TEST_F(BindingsTest, AFieldFollowsItsStateAndTheStateFollowsTheField) {
  State<bool> sound{true};
  const flecs::entity box = world.entity().child_of(window).set<plum::Checkbox>({.label = "Sound"});
  plum::bind(box, &plum::Checkbox::checked, sound);
  plum::updateBindings(world);
  EXPECT_TRUE(box.get<plum::Checkbox>().checked);  // the State is applied first

  sound.set(false);
  plum::updateBindings(world);
  EXPECT_FALSE(box.get<plum::Checkbox>().checked);

  box.ensure<plum::Checkbox>().checked = true;  // as a click does
  plum::updateBindings(world);
  EXPECT_TRUE(sound.get());

  // Both changed since the last update: the State (code) wins.
  box.ensure<plum::Checkbox>().checked = false;
  sound.set(true);
  sound.set(false);
  sound.set(true);
  plum::updateBindings(world);
  EXPECT_TRUE(box.get<plum::Checkbox>().checked);
  EXPECT_TRUE(sound.get());
}

TEST_F(BindingsTest, ComputedBindingsRunOnlyWhenAStateTheyReadChanged) {
  State<bool> showDetail{false};
  State<int> detail{1};
  State<int> unrelated{0};
  int runs = 0;
  plum::effect(window, [=, &runs](flecs::entity) {
    ++runs;
    if (showDetail.get()) {
      (void)detail.get();  // read only while shown: followed only then
    }
  });
  plum::updateBindings(world);
  EXPECT_EQ(runs, 1);
  plum::updateBindings(world);
  unrelated.set(3);
  detail.set(2);  // not read in the last run
  plum::updateBindings(world);
  EXPECT_EQ(runs, 1);
  showDetail.set(true);
  plum::updateBindings(world);
  EXPECT_EQ(runs, 2);
  detail.set(0);  // read now
  plum::updateBindings(world);
  EXPECT_EQ(runs, 3);
}

TEST_F(BindingsTest, TextAndVisibilityFollowTheirStates) {
  State<int> copies{1};
  const flecs::entity label = plum::makeLabel(window, "");
  const flecs::entity button = plum::makeButton(window, "Print");
  const flecs::entity extra = plum::makeLabel(window, "Many");
  plum::bindText(label, [=] { return std::to_string(copies.get()) + " copies"; });
  plum::bindText(button, [=] { return "Print " + std::to_string(copies.get()); });
  plum::bindShown(extra, [=] { return copies.get() > 5; });
  plum::updateBindings(world);
  EXPECT_EQ(label.get<plum::TextVisual>().text, "1 copies");
  EXPECT_EQ(button.get<plum::Button>().label.get<plum::TextVisual>().text, "Print 1");
  EXPECT_FALSE(button.has<plum::TextVisual>());  // the button's label, not the button
  EXPECT_TRUE(extra.has<plum::Hidden>());
  copies.set(8);
  plum::updateBindings(world);
  EXPECT_EQ(label.get<plum::TextVisual>().text, "8 copies");
  EXPECT_FALSE(extra.has<plum::Hidden>());
}

TEST_F(BindingsTest, StatesSetByBindingsReachTheirOwnBindingsInTheSameUpdate) {
  State<int> level{1};
  State<bool> high{false};
  const flecs::entity toggle = world.entity().child_of(window).set<plum::ToggleSwitch>({.label = "High"});
  plum::bind(toggle, &plum::ToggleSwitch::on, high);
  plum::effect(window, [=](flecs::entity) { high.set(level.get() >= 2); });
  plum::updateBindings(world);
  level.set(2);
  plum::updateBindings(world);
  EXPECT_TRUE(toggle.get<plum::ToggleSwitch>().on);
}

TEST_F(BindingsTest, BindingsThatKeepChangingEachOtherStop) {
  State<int> a{0};
  State<int> b{0};
  plum::effect(window, [=](flecs::entity) { b.set(a.get() + 1); });
  plum::effect(window, [=](flecs::entity) { a.set(b.get() + 1); });
  plum::updateBindings(world);  // returns after a bounded number of rounds
  EXPECT_GT(a.peek(), 0);
}

TEST_F(BindingsTest, BindingsEndWithTheirEntity) {
  State<int> value{1};
  int runs = 0;
  const flecs::entity holder = world.entity().child_of(window);
  plum::effect(holder, [=, &runs](flecs::entity) {
    (void)value.get();
    ++runs;
  });
  plum::updateBindings(world);
  holder.destruct();
  value.set(2);
  plum::updateBindings(world);
  EXPECT_EQ(runs, 1);
}

TEST_F(BindingsTest, AUserChangeReachesTheStateAndItsOtherViewsInTheSameFrame) {
  State<bool> sound{true};
  const flecs::entity box = world.entity().child_of(window).set<plum::Checkbox>({.label = "Sound"});
  const flecs::entity status = plum::makeLabel(window, "");
  plum::bind(box, &plum::Checkbox::checked, sound);
  plum::bindText(status, [=] { return sound.get() ? "on" : "off"; });
  frame();
  EXPECT_EQ(status.get<plum::TextVisual>().text, "on");
  ui.focus().focus(box);
  frame({press(plum::Key::Space)});
  EXPECT_FALSE(sound.peek());
  EXPECT_EQ(status.get<plum::TextVisual>().text, "off");  // no frame late
}

TEST_F(BindingsTest, AStateSetInAHandlerReachesItsWidgetInTheSameFrame) {
  State<int> detail{0};
  const flecs::entity radio =
      world.entity().child_of(window).set<plum::RadioGroup>({.options = {"Low", "Mid", "High"}});
  plum::bind(radio, &plum::RadioGroup::selected, detail);
  const flecs::entity button = plum::makeButton(window, "High");
  button.add<plum::Focusable>().observe<plum::Click>([detail](plum::Click&) { detail.set(2); });
  frame();
  ui.focus().focus(button);
  frame({press(plum::Key::Enter)});
  EXPECT_EQ(radio.get<plum::RadioGroup>().selected, 2);
}

TEST_F(BindingsTest, AStateChangedOutsideTheFrameAsksForAFrame) {
  State<int> value{1};
  plum::effect(window, [=](flecs::entity) { (void)value.get(); });
  frame();
  EXPECT_TRUE(std::isinf(plum::UiSystem::nextFrameIn(world)));
  value.set(2);  // e.g. between frames, from a timer
  EXPECT_EQ(plum::UiSystem::nextFrameIn(world), 0.0F);
  frame();
  EXPECT_TRUE(std::isinf(plum::UiSystem::nextFrameIn(world)));
}

TEST_F(BindingsTest, AMenuShowsCheckedItemsThatFollowAState) {
  State<bool> sound{true};
  window.set<plum::ContextMenu>({.items = {{.label = "Sound"}, {.label = "Quit"}}});
  plum::bindWith<plum::ContextMenu>(window, [=](plum::ContextMenu& m) { m.items[0].checked = sound.get(); });
  frame();
  plum::openContextMenu(window, {20, 20});
  frame();
  const auto marks = [&] {
    std::vector<std::string> result;
    window.get<plum::ContextMenuState>().popup.children([&](flecs::entity row) {
      if (!row.has<plum::ContextMenuItem>()) {
        return;
      }
      bool first = true;
      row.children([&](flecs::entity part) {
        if (first && part.has<plum::TextVisual>()) {
          result.push_back(part.get<plum::TextVisual>().text);
          first = false;
        }
      });
    });
    return result;
  };
  EXPECT_EQ(marks(), (std::vector<std::string>{"✓", ""}));
  sound.set(false);  // while the menu is open
  frame();
  EXPECT_EQ(marks(), (std::vector<std::string>{"", ""}));
}

// --- Keyed lists ---

struct Task {
  int id{};
  std::string title;
  bool done{false};
  bool operator==(const Task&) const = default;
};

class EachTest : public BindingsTest {
 protected:
  // A row per task: a label whose text follows its item; counts how often rows are made
  // and how often their text binding runs.
  void bindTasks(flecs::entity container) {
    plum::bindEach(
        container, tasks, [](const Task& t) { return t.id; },
        [this](flecs::entity parent, const State<Task>& task) {
          ++made;
          const flecs::entity row = plum::makeLabel(parent, "");
          plum::bindText(row, [this, task] {
            ++textRuns;
            return task.get().title;
          });
          return row;
        });
  }
  std::vector<std::string> texts(flecs::entity container) {
    std::vector<std::string> result;
    container.children([&](flecs::entity c) {
      if (const auto* t = c.try_get<plum::TextVisual>(); t != nullptr) {
        result.push_back(t->text);
      }
    });
    return result;
  }
  std::vector<flecs::entity> rows(flecs::entity container) {
    std::vector<flecs::entity> result;
    container.children([&](flecs::entity c) {
      if (c.has<plum::TextVisual>()) {
        result.push_back(c);
      }
    });
    return result;
  }

  State<std::vector<Task>> tasks{std::vector<Task>{{1, "one"}, {2, "two"}, {3, "three"}}};
  int made{0};
  int textRuns{0};
};

TEST_F(EachTest, RowsAreMadeAddedDeletedAndReorderedByKey) {
  bindTasks(window);
  plum::updateBindings(world);
  EXPECT_EQ(texts(window), (std::vector<std::string>{"one", "two", "three"}));  // made and filled in one update
  EXPECT_EQ(made, 3);
  const std::vector<flecs::entity> before = rows(window);

  // Reverse, drop "two", add "four" in the middle.
  tasks.set({{3, "three"}, {4, "four"}, {1, "one"}});
  plum::updateBindings(world);
  EXPECT_EQ(texts(window), (std::vector<std::string>{"three", "four", "one"}));
  EXPECT_EQ(made, 4);  // only "four" is new
  const std::vector<flecs::entity> after = rows(window);
  EXPECT_EQ(after[0], before[2]);  // the same entities, moved
  EXPECT_EQ(after[2], before[0]);
  EXPECT_FALSE(before[1].is_alive());  // "two" is gone

  tasks.set({});
  plum::updateBindings(world);
  EXPECT_TRUE(rows(window).empty());
}

TEST_F(EachTest, AChangedItemUpdatesOnlyItsOwnRow) {
  bindTasks(window);
  plum::updateBindings(world);
  EXPECT_EQ(textRuns, 3);
  tasks.mutate([](std::vector<Task>& v) { v[1].title = "TWO"; });
  plum::updateBindings(world);
  EXPECT_EQ(texts(window), (std::vector<std::string>{"one", "TWO", "three"}));
  EXPECT_EQ(textRuns, 4);  // the other rows' items did not change: their bindings stay quiet
  EXPECT_EQ(made, 3);
}

TEST_F(EachTest, TheRowsStayBetweenTheContainersOtherChildren) {
  const flecs::entity list = world.entity().child_of(window).set<plum::LayoutContainer>({});
  world.entity("top").child_of(list).set<plum::Transform2D>({});
  bindTasks(list);
  plum::updateBindings(world);
  world.entity("bottom").child_of(list).set<plum::Transform2D>({});
  const auto names = [&] {
    std::vector<std::string> result;
    list.children([&](flecs::entity c) {
      if (const auto* t = c.try_get<plum::TextVisual>(); t != nullptr) {
        result.push_back(t->text);
      } else if (c.has<plum::Transform2D>()) {
        result.emplace_back(c.name().c_str());
      }
    });
    return result;
  };
  EXPECT_EQ(names(), (std::vector<std::string>{"top", "one", "two", "three", "bottom"}));
  tasks.set({{2, "two"}, {1, "one"}});
  plum::updateBindings(world);
  EXPECT_EQ(names(), (std::vector<std::string>{"top", "two", "one", "bottom"}));
  tasks.set({{7, "seven"}, {8, "eight"}});  // all rows replaced: still where they were
  plum::updateBindings(world);
  EXPECT_EQ(names(), (std::vector<std::string>{"top", "seven", "eight", "bottom"}));
}

TEST_F(EachTest, RowsCanFollowTheirIndexAndWriteTheirItemBack) {
  plum::bindEach(
      window, tasks, [](const Task& t) { return t.id; },
      [](flecs::entity parent, const State<Task>& task, const State<std::size_t>& index) {
        const flecs::entity row = plum::makeLabel(parent, "").add<plum::Interactive>();
        plum::bindText(row, [=] {
          return std::to_string(index.get() + 1) + ". " + task.get().title + (task.get().done ? " (done)" : "");
        });
        row.add<plum::Focusable>().observe<plum::Click>([task](plum::Click&) {
          task.mutate([](Task& t) { t.done = !t.done; });  // writes into the list
        });
        return row;
      });
  frame();
  const auto labels = [&] { return texts(window); };
  EXPECT_EQ(labels(), (std::vector<std::string>{"1. one", "2. two", "3. three"}));
  const flecs::entity second = rows(window)[1];
  ui.focus().focus(second);
  frame({press(plum::Key::Enter)});
  EXPECT_TRUE(tasks.peek()[1].done);
  EXPECT_EQ(labels(), (std::vector<std::string>{"1. one", "2. two (done)", "3. three"}));  // in the same frame

  tasks.set({{2, "two", true}, {1, "one"}});  // indexes follow
  frame();
  EXPECT_EQ(labels(), (std::vector<std::string>{"1. two (done)", "2. one"}));
  EXPECT_TRUE(second.has<plum::Focused>());  // the kept row keeps its focus
}

TEST_F(EachTest, TheListWinsWhenItAndARowChangedTheSameItem) {
  std::vector<State<Task>> items;
  plum::bindEach(
      window, tasks, [](const Task& t) { return t.id; },
      [&](flecs::entity parent, const State<Task>& task) {
        items.push_back(task);
        return plum::makeLabel(parent, "");
      });
  plum::updateBindings(world);
  ASSERT_EQ(items.size(), 3U);
  items[0].mutate([](Task& t) { t.title = "row"; });
  tasks.mutate([](std::vector<Task>& v) { v[0].title = "list"; });
  plum::updateBindings(world);
  EXPECT_EQ(tasks.peek()[0].title, "list");
  EXPECT_EQ(items[0].peek().title, "list");
  items[0].mutate([](Task& t) { t.title = "row"; });  // alone: it reaches the list
  plum::updateBindings(world);
  EXPECT_EQ(tasks.peek()[0].title, "row");
}

TEST_F(EachTest, EqualKeysMissingRowsAndRowsDeletedElsewhere) {
  tasks.set({{1, "a"}, {1, "b"}, {2, "skip"}});
  plum::bindEach(
      window, tasks, [](const Task& t) { return t.id; },
      [&](flecs::entity parent, const State<Task>& task) -> flecs::entity {
        ++made;
        if (task.peek().title == "skip") {
          return {};  // no row for this item
        }
        const flecs::entity row = plum::makeLabel(parent, "");
        plum::bindText(row, [=] { return task.get().title; });
        return row;
      });
  plum::updateBindings(world);
  EXPECT_EQ(texts(window), (std::vector<std::string>{"a", "b"}));
  EXPECT_EQ(made, 3);
  plum::updateBindings(world);
  EXPECT_EQ(made, 3);  // an item without a row is not asked again

  rows(window)[0].destruct();
  plum::updateBindings(world);
  EXPECT_EQ(texts(window), (std::vector<std::string>{"a", "b"}));  // made again
  EXPECT_EQ(made, 4);
}

TEST_F(EachTest, NewRowsAreLaidOutInTheFrameOfTheClick) {
  const flecs::entity add = plum::makeButton(window, "Add");
  add.add<plum::Focusable>().observe<plum::Click>([this](plum::Click&) {
    tasks.mutate([](std::vector<Task>& v) { v.push_back({9, "nine"}); });
  });
  const flecs::entity list = world.entity().child_of(window).set<plum::LayoutContainer>({.direction = plum::LayoutDirection::Column, .gap = 10});
  bindTasks(list);
  frame();
  ui.focus().focus(add);
  frame({press(plum::Key::Enter)});
  const std::vector<flecs::entity> all = rows(list);
  ASSERT_EQ(all.size(), 4U);
  EXPECT_TRUE(all[3].has<plum::LayoutRect>());
  EXPECT_EQ(all[3].get<plum::TextVisual>().text, "nine");
  EXPECT_GT(all[3].get<plum::Transform2D>().position.y, all[2].get<plum::Transform2D>().position.y);
}

// --- The focus of a removed row ---

class RowFocusTest : public EachTest {
 protected:
  // Rows with two buttons, "keep <title>" and "remove <title>"; the second removes the item.
  void makeList(bool tagged = true) {
    plum::makeLabel(window, "Tasks");  // the list has other children
    plum::bindEach(window, tasks, &Task::id, [this](flecs::entity parent, const State<Task>& task) {
      const flecs::entity row = plum::spawn(parent, plum::rowLayout(4));
      keep[task.peek().id] = plum::makeButton(row, "keep");
      remove[task.peek().id] = plum::makeButton(row, "remove");
      remove[task.peek().id].observe<plum::Click>([this, task](plum::Click&) { drop({task.peek().id}); });
      return row;
    });
    if (tagged) {
      window.add<plum::FocusMovesToNextRow>();
    }
    tasks.set({{1, "one"}, {2, "two"}, {3, "three"}, {4, "four"}});
    frame();
  }
  void drop(const std::vector<int>& ids) {
    tasks.mutate([&](std::vector<Task>& v) { std::erase_if(v, [&](const Task& t) { return std::ranges::contains(ids, t.id); }); });
  }
  flecs::entity focused() { return ui.focus().focused(); }

  std::map<int, flecs::entity> keep;
  std::map<int, flecs::entity> remove;
};

TEST_F(RowFocusTest, GoesToTheSameControlOfTheNextRowElseOfTheOneBefore) {
  makeList();
  ui.focus().focus(remove[3]);
  frame({press(plum::Key::Enter)});
  EXPECT_FLOAT_EQ(ui.nextFrameIn(world), 0.0F) << "a window that sleeps wakes for it";
  frame();
  EXPECT_EQ(focused(), remove[4]);
  frame({press(plum::Key::Enter)});  // the last one: back
  frame();
  EXPECT_EQ(focused(), remove[2]);
  frame({press(plum::Key::Enter)});
  frame({press(plum::Key::Enter)});  // in the very next frame
  frame();
  EXPECT_TRUE(tasks.peek().empty());
  EXPECT_FALSE(focused().is_valid());
}

TEST_F(RowFocusTest, PassesOverRowsThatGoTooAndThoseWithoutControls) {
  makeList();
  ui.focus().focus(keep[2]);
  keep[3].parent().add<plum::Hidden>();
  drop({1, 2});
  frame();
  frame();
  EXPECT_EQ(focused(), keep[4]);
  drop({4});
  frame();
  frame();
  EXPECT_FALSE(focused().is_valid()) << "the only row left is hidden";
}

TEST_F(RowFocusTest, FollowsTheOldOrderWhenTheListIsSortedMeanwhile) {
  makeList();
  ui.focus().focus(keep[2]);
  tasks.set({{4, "four"}, {3, "three"}, {1, "one"}});
  frame();
  frame();
  EXPECT_EQ(focused(), keep[3]);
}

TEST_F(RowFocusTest, StaysWhereItIsOrWhereTheProgramWantsIt) {
  makeList();
  ui.focus().focus(keep[1]);
  drop({2});  // another row
  frame();
  frame();
  EXPECT_EQ(focused(), keep[1]);
  plum::requestFocus(world, remove[4]);
  drop({1});
  plum::updateBindings(world);
  frame();
  EXPECT_EQ(focused(), remove[4]);
  // Asked for, but its row goes before the focus gets there.
  plum::requestFocus(world, remove[4]);
  drop({4});
  frame();
  frame();
  EXPECT_EQ(focused(), remove[3]);
}

TEST_F(RowFocusTest, IsLostWithoutTheTag) {
  makeList(false);
  ui.focus().focus(remove[2]);
  drop({2});
  frame();
  frame();
  EXPECT_FALSE(focused().is_valid());
}

// --- Posting from other threads ---

TEST_F(BindingsTest, WorkPostedFromAnotherThreadRunsOnTheUiThreadInOrderAndWakesIt) {
  State<int> progress{0};
  std::atomic<int> wakes{0};
  plum::setUiWakeup(world, [&wakes] { ++wakes; });
  const plum::UiPoster poster = plum::uiPoster(world);
  ASSERT_TRUE(poster);
  const std::thread::id uiThread = std::this_thread::get_id();
  std::vector<int> seen;
  std::thread worker([&] {
    for (int i = 1; i <= 3; ++i) {
      poster.post([&, i]() {
        EXPECT_EQ(std::this_thread::get_id(), uiThread);
        seen.push_back(i);
        progress.set(i);
      });
    }
  });
  worker.join();
  EXPECT_EQ(wakes.load(), 3);
  EXPECT_TRUE(seen.empty());  // nothing ran on the worker
  const flecs::entity label = plum::makeLabel(window, "");
  plum::bindText(label, [=] { return std::to_string(progress.get()); });
  frame();
  EXPECT_EQ(seen, (std::vector<int>{1, 2, 3}));
  EXPECT_EQ(label.get<plum::TextVisual>().text, "3");  // posts run before the bindings
}

TEST(UiPosterTest, AnExceptionReachesTheCallerAndWhatWasPostedAfterItRunsNextTime) {
  const flecs::world world;
  plum::registerUiThreadComponents(world);
  int wakes = 0;
  plum::setUiWakeup(world, [&wakes] { ++wakes; });
  const plum::UiPoster poster = plum::uiPoster(world);
  std::vector<int> ran;
  poster.post([&] { ran.push_back(1); });
  poster.post([&] {
    ran.push_back(2);
    poster.post([&] { ran.push_back(5); });  // posted meanwhile: after those that waited before it
    throw std::runtime_error("the second");
  });
  poster.post([&] { ran.push_back(3); });
  poster.post([&] { ran.push_back(4); });
  wakes = 0;
  EXPECT_THROW(plum::runPosted(world), std::runtime_error);
  EXPECT_EQ(ran, (std::vector<int>{1, 2}));
  EXPECT_EQ(wakes, 2);  // for the one posted, and for those left: a sleeping loop goes on
  plum::runPosted(world);
  EXPECT_EQ(ran, (std::vector<int>{1, 2, 3, 4, 5}));
  plum::runPosted(world);
  EXPECT_EQ(ran.size(), 5U);  // each ran once
}

TEST(UiPosterTest, AnExceptionOfTheLastActionLeavesNothingToRun) {
  const flecs::world world;
  plum::registerUiThreadComponents(world);
  int wakes = 0;
  const plum::UiPoster poster = plum::uiPoster(world);
  poster.post([] { throw std::runtime_error("the only one"); });
  plum::setUiWakeup(world, [&wakes] { ++wakes; });
  EXPECT_THROW(plum::runPosted(world), std::runtime_error);
  EXPECT_EQ(wakes, 0);
  EXPECT_NO_THROW(plum::runPosted(world));
}

// Tells on which thread the last copy of what holds it was destroyed.
std::shared_ptr<int> tellsWhereItEnds(std::optional<std::thread::id>& where) {
  return {new int{0}, [&where](const int* value) {
            delete value;
            where = std::this_thread::get_id();
          }};
}

TEST(UiPosterTest, ReplacingTheWakeFunctionWaitsForACallThatIsRunning) {
  const flecs::world world;
  plum::registerUiThreadComponents(world);
  std::promise<void> entered;
  std::promise<void> leave;
  std::atomic<bool> inside{false};
  plum::setUiWakeup(world, [&] {
    inside = true;
    entered.set_value();
    leave.get_future().wait();
    inside = false;
  });
  std::thread worker([poster = plum::uiPoster(world)] { poster.post([] {}); });
  entered.get_future().wait();
  std::thread releases([&leave] {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    leave.set_value();
  });
  plum::setUiWakeup(world, {});
  EXPECT_FALSE(inside);  // what it uses may be destroyed from here on
  worker.join();
  releases.join();
}

TEST(UiPosterTest, TheEndOfTheWorldEndsWakingWhileAWorkerPosts) {
  for (int round = 0; round < 50; ++round) {
    std::atomic<bool> stop{false};
    std::atomic<bool> windowLives{true};
    std::atomic<int> late{0};
    std::atomic<int> posts{0};
    std::thread worker;
    {
      const flecs::world world;
      plum::registerUiThreadComponents(world);
      plum::setUiWakeup(world, [&] { late += windowLives ? 0 : 1; });
      worker = std::thread([&, poster = plum::uiPoster(world)] {
        while (!stop) {
          poster.post([] {});
          ++posts;
        }
      });
      while (posts < 10) {
        std::this_thread::yield();
      }
    }
    windowLives = false;
    const int before = posts;
    while (posts < before + 10) {
      std::this_thread::yield();
    }
    stop = true;
    worker.join();
    ASSERT_EQ(late, 0);
  }
}

TEST(UiPosterTest, WhatWasNotRunIsDestroyedWithTheWorldOnItsThread) {
  std::optional<std::thread::id> where;
  plum::UiPoster poster;
  bool ran = false;
  {
    const flecs::world world;
    plum::registerUiThreadComponents(world);
    poster = plum::uiPoster(world);
    std::thread([&, held = tellsWhereItEnds(where)]() mutable {
      poster.post([&ran, held = std::move(held)] { ran = true; });
    }).join();
    EXPECT_FALSE(where.has_value());  // it waits for the next frame
  }
  EXPECT_EQ(where, std::this_thread::get_id());  // although the poster still lives
  EXPECT_FALSE(ran);
}

TEST(UiPosterTest, NothingIsKeptOrWokenAfterTheEndOfTheWorld) {
  std::optional<std::thread::id> where;
  plum::UiPoster poster;
  int wakes = 0;
  {
    const flecs::world world;
    plum::registerUiThreadComponents(world);
    plum::setUiWakeup(world, [&wakes] { ++wakes; });
    poster = plum::uiPoster(world);
  }
  poster.post([held = tellsWhereItEnds(where)] { ADD_FAILURE() << "nobody runs it"; });
  EXPECT_TRUE(where.has_value());
  EXPECT_EQ(wakes, 0);
}

}  // namespace
