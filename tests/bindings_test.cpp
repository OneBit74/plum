#include <gtest/gtest.h>

#include <atomic>
#include <cmath>
#include <string>
#include <thread>
#include <vector>

#include "engine/core/state.hpp"
#include "engine/ecs/bindings.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/ui.hpp"
#include "engine/ecs/ui_thread.hpp"
#include "engine/ecs/widgets.hpp"
#include "mocks.hpp"

namespace {

using engine::State;
using ::testing::NiceMock;
using ::testing::Return;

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
  std::vector<engine::detail::StateRead> reads;
  (void)a.get();  // outside: nothing recorded anywhere
  {
    const engine::detail::StateReadScope scope(reads);
    (void)a.get();
    (void)a.get();  // once only
    (void)b.peek();
  }
  ASSERT_EQ(reads.size(), 1U);
  EXPECT_TRUE(engine::detail::readsCurrent(reads));
  a.set(5);
  EXPECT_FALSE(engine::detail::readsCurrent(reads));
}

// --- Bindings ---

class BindingsTest : public ::testing::Test {
 protected:
  void SetUp() override { ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600})); }

  void frame(std::vector<engine::InputEvent> events = {}) {
    ui.update(root, {.pointer = {.inside = true}, .events = events}, renderer);
  }
  static engine::InputEvent press(engine::Key key) {
    return engine::KeyEvent{.key = key, .action = engine::KeyAction::Press};
  }

  flecs::world world;
  engine::UiSystem ui{world};
  NiceMock<engine::testing_support::MockRenderer> renderer;
  flecs::entity root = world.entity().set<engine::Transform2D>({});
  flecs::entity window = engine::makeWindow(root, {});
};

TEST_F(BindingsTest, AFieldFollowsItsStateAndTheStateFollowsTheField) {
  State<bool> sound{true};
  const flecs::entity box = world.entity().child_of(window).set<engine::Checkbox>({.label = "Sound"});
  engine::bind(box, &engine::Checkbox::checked, sound);
  engine::updateBindings(world);
  EXPECT_TRUE(box.get<engine::Checkbox>().checked);  // the State is applied first

  sound.set(false);
  engine::updateBindings(world);
  EXPECT_FALSE(box.get<engine::Checkbox>().checked);

  box.ensure<engine::Checkbox>().checked = true;  // as a click does
  engine::updateBindings(world);
  EXPECT_TRUE(sound.get());

  // Both changed since the last update: the State (code) wins.
  box.ensure<engine::Checkbox>().checked = false;
  sound.set(true);
  sound.set(false);
  sound.set(true);
  engine::updateBindings(world);
  EXPECT_TRUE(box.get<engine::Checkbox>().checked);
  EXPECT_TRUE(sound.get());
}

TEST_F(BindingsTest, ComputedBindingsRunOnlyWhenAStateTheyReadChanged) {
  State<bool> showDetail{false};
  State<int> detail{1};
  State<int> unrelated{0};
  int runs = 0;
  engine::effect(window, [=, &runs](flecs::entity) {
    ++runs;
    if (showDetail.get()) {
      (void)detail.get();  // read only while shown: followed only then
    }
  });
  engine::updateBindings(world);
  EXPECT_EQ(runs, 1);
  engine::updateBindings(world);
  unrelated.set(3);
  detail.set(2);  // not read in the last run
  engine::updateBindings(world);
  EXPECT_EQ(runs, 1);
  showDetail.set(true);
  engine::updateBindings(world);
  EXPECT_EQ(runs, 2);
  detail.set(0);  // read now
  engine::updateBindings(world);
  EXPECT_EQ(runs, 3);
}

TEST_F(BindingsTest, TextAndVisibilityFollowTheirStates) {
  State<int> copies{1};
  const flecs::entity label = engine::makeLabel(window, "");
  const flecs::entity button = engine::makeButton(window, "Print");
  const flecs::entity extra = engine::makeLabel(window, "Many");
  engine::bindText(label, [=] { return std::to_string(copies.get()) + " copies"; });
  engine::bindText(button, [=] { return "Print " + std::to_string(copies.get()); });
  engine::bindShown(extra, [=] { return copies.get() > 5; });
  engine::updateBindings(world);
  EXPECT_EQ(label.get<engine::TextVisual>().text, "1 copies");
  EXPECT_EQ(button.get<engine::Button>().label.get<engine::TextVisual>().text, "Print 1");
  EXPECT_FALSE(button.has<engine::TextVisual>());  // the button's label, not the button
  EXPECT_TRUE(extra.has<engine::Hidden>());
  copies.set(8);
  engine::updateBindings(world);
  EXPECT_EQ(label.get<engine::TextVisual>().text, "8 copies");
  EXPECT_FALSE(extra.has<engine::Hidden>());
}

TEST_F(BindingsTest, StatesSetByBindingsReachTheirOwnBindingsInTheSameUpdate) {
  State<int> level{1};
  State<bool> high{false};
  const flecs::entity toggle = world.entity().child_of(window).set<engine::ToggleSwitch>({.label = "High"});
  engine::bind(toggle, &engine::ToggleSwitch::on, high);
  engine::effect(window, [=](flecs::entity) { high.set(level.get() >= 2); });
  engine::updateBindings(world);
  level.set(2);
  engine::updateBindings(world);
  EXPECT_TRUE(toggle.get<engine::ToggleSwitch>().on);
}

TEST_F(BindingsTest, BindingsThatKeepChangingEachOtherStop) {
  State<int> a{0};
  State<int> b{0};
  engine::effect(window, [=](flecs::entity) { b.set(a.get() + 1); });
  engine::effect(window, [=](flecs::entity) { a.set(b.get() + 1); });
  engine::updateBindings(world);  // returns after a bounded number of rounds
  EXPECT_GT(a.peek(), 0);
}

TEST_F(BindingsTest, BindingsEndWithTheirEntity) {
  State<int> value{1};
  int runs = 0;
  const flecs::entity holder = world.entity().child_of(window);
  engine::effect(holder, [=, &runs](flecs::entity) {
    (void)value.get();
    ++runs;
  });
  engine::updateBindings(world);
  holder.destruct();
  value.set(2);
  engine::updateBindings(world);
  EXPECT_EQ(runs, 1);
}

TEST_F(BindingsTest, AUserChangeReachesTheStateAndItsOtherViewsInTheSameFrame) {
  State<bool> sound{true};
  const flecs::entity box = world.entity().child_of(window).set<engine::Checkbox>({.label = "Sound"});
  const flecs::entity status = engine::makeLabel(window, "");
  engine::bind(box, &engine::Checkbox::checked, sound);
  engine::bindText(status, [=] { return sound.get() ? "on" : "off"; });
  frame();
  EXPECT_EQ(status.get<engine::TextVisual>().text, "on");
  ui.focus().focus(box);
  frame({press(engine::Key::Space)});
  EXPECT_FALSE(sound.peek());
  EXPECT_EQ(status.get<engine::TextVisual>().text, "off");  // no frame late
}

TEST_F(BindingsTest, AStateSetInAHandlerReachesItsWidgetInTheSameFrame) {
  State<int> detail{0};
  const flecs::entity radio =
      world.entity().child_of(window).set<engine::RadioGroup>({.options = {"Low", "Mid", "High"}});
  engine::bind(radio, &engine::RadioGroup::selected, detail);
  const flecs::entity button = engine::makeButton(window, "High");
  button.add<engine::Focusable>().observe<engine::Click>([detail](engine::Click&) { detail.set(2); });
  frame();
  ui.focus().focus(button);
  frame({press(engine::Key::Enter)});
  EXPECT_EQ(radio.get<engine::RadioGroup>().selected, 2);
}

TEST_F(BindingsTest, AStateChangedOutsideTheFrameAsksForAFrame) {
  State<int> value{1};
  engine::effect(window, [=](flecs::entity) { (void)value.get(); });
  frame();
  EXPECT_TRUE(std::isinf(engine::UiSystem::nextFrameIn(world)));
  value.set(2);  // e.g. between frames, from a timer
  EXPECT_EQ(engine::UiSystem::nextFrameIn(world), 0.0F);
  frame();
  EXPECT_TRUE(std::isinf(engine::UiSystem::nextFrameIn(world)));
}

TEST_F(BindingsTest, AMenuShowsCheckedItemsThatFollowAState) {
  State<bool> sound{true};
  window.set<engine::ContextMenu>({.items = {{.label = "Sound"}, {.label = "Quit"}}});
  engine::bindWith<engine::ContextMenu>(window, [=](engine::ContextMenu& m) { m.items[0].checked = sound.get(); });
  frame();
  engine::openContextMenu(window, {20, 20});
  frame();
  const auto marks = [&] {
    std::vector<std::string> result;
    window.get<engine::ContextMenu>().popup.children([&](flecs::entity row) {
      if (!row.has<engine::ContextMenuItem>()) {
        return;
      }
      bool first = true;
      row.children([&](flecs::entity part) {
        if (first && part.has<engine::TextVisual>()) {
          result.push_back(part.get<engine::TextVisual>().text);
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

// --- Posting from other threads ---

TEST_F(BindingsTest, WorkPostedFromAnotherThreadRunsOnTheUiThreadInOrderAndWakesIt) {
  State<int> progress{0};
  std::atomic<int> wakes{0};
  engine::setUiWakeup(world, [&wakes] { ++wakes; });
  const engine::UiPoster poster = engine::uiPoster(world);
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
  const flecs::entity label = engine::makeLabel(window, "");
  engine::bindText(label, [=] { return std::to_string(progress.get()); });
  frame();
  EXPECT_EQ(seen, (std::vector<int>{1, 2, 3}));
  EXPECT_EQ(label.get<engine::TextVisual>().text, "3");  // posts run before the bindings
}

}  // namespace
