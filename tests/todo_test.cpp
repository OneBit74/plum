// SPDX-License-Identifier: MPL-2.0
// examples/todo: the program the tutorial ends with, driven as a person would.
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/widgets.hpp"
#include "saving.hpp"
#include "todo.hpp"
#include "ui_fixture.hpp"

namespace {

using plum::Key;

class TodoTest : public plum::testing_support::UiFixture {
 protected:
  void SetUp() override {
    const flecs::entity panel = plum::spawn(root, plum::LayoutContainer{.padding = glm::vec4{16}, .gap = 12, .align = plum::LayoutAlign::Stretch});
    todo::buildTodo(panel, tasks);
    frame();
    frame();
  }
  std::vector<flecs::entity> boxes() {
    std::vector<flecs::entity> found;
    world.each([&](flecs::entity e, const plum::Checkbox&) { found.push_back(e); });
    return found;
  }
  std::vector<std::string> titles() {
    std::vector<std::string> all;
    for (const todo::Task& task : tasks.peek()) {
      all.push_back(task.title);
    }
    return all;
  }
  // The button whose label has this text.
  flecs::entity button(const std::string& text) {
    flecs::entity found;
    world.each([&](flecs::entity e, const plum::TextVisual& label) {
      if (label.text == text && !e.parent().has<plum::Hidden>()) {
        found = e.parent();
      }
    });
    EXPECT_NE(found.id(), 0U) << text;
    return found;
  }
  void add(const std::u32string& title) {
    type(title);
    press(Key::Enter);
    frame();
  }

  todo::Tasks tasks;
};

using ::testing::ElementsAre;
using ::testing::IsEmpty;

TEST_F(TodoTest, TasksAreAddedByEnterAndByTheButton) {
  press(Key::Tab);  // the field is the first stop
  add(U"  write a lesson ");
  type(U"read it");
  click(center(button("Add")));
  frame();
  EXPECT_THAT(titles(), ElementsAre("write a lesson", "read it"));
  EXPECT_EQ(boxes().size(), 2U);
  world.each([](const plum::TextField& field) { EXPECT_EQ(field.text, ""); });
}

TEST_F(TodoTest, NothingIsAddedForAnEmptyTitle) {
  press(Key::Tab);
  add(U"");
  add(U"   ");
  EXPECT_THAT(titles(), IsEmpty());
}

TEST_F(TodoTest, TasksAreDoneAndRemoved) {
  todo::addTask(tasks, "one");
  todo::addTask(tasks, "two");
  todo::addTask(tasks, "three");
  frame();
  frame();
  ASSERT_EQ(boxes().size(), 3U);
  click(center(boxes()[1]));
  frame();
  EXPECT_TRUE(tasks.peek()[1].done);
  EXPECT_EQ(todo::summary(tasks.peek()), "2 tasks left");
  frame();
  click(center(button("Remove done")));
  frame();
  EXPECT_THAT(titles(), ElementsAre("one", "three"));
  click(center(button("Remove")));  // the last row's
  frame();
  EXPECT_THAT(titles().size(), 1U);
  EXPECT_EQ(todo::summary(tasks.peek()), "1 task left");
}

using Codec = plum::SettingCodec<std::vector<todo::Task>>;

TEST(TodoSaving, TasksBecomeTextAndBack) {
  const std::vector<todo::Task> tasks{{.id = 3, .title = "Learn  PLUM x - 2", .done = true}, {.id = 1, .title = "\u00fc"}};
  EXPECT_EQ(Codec::encode(tasks), "3 x Learn  PLUM x - 2\n1 - \u00fc\n");
  EXPECT_EQ(Codec::decode(Codec::encode(tasks)), tasks);
  EXPECT_EQ(Codec::decode(""), std::vector<todo::Task>{});
}

// A file is input: what makes no sense is not half read.
TEST(TodoSaving, UnreadableTextIsNoList) {
  for (const char* text : {"one - Learn PLUM\n", "1 - Learn PLUM\nwhat\n", "1\n", "1 -\n", "\n"}) {
    EXPECT_EQ(Codec::decode(text), std::nullopt) << text;
  }
}

TEST(TodoSummary, CountsWhatIsLeft) {
  EXPECT_EQ(todo::summary({}), "Nothing to do");
  EXPECT_EQ(todo::summary({{.id = 1, .title = "a", .done = true}}), "Nothing to do");
}

}  // namespace
