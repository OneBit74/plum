// SPDX-License-Identifier: MPL-2.0
// Undo (plum/core/undo.hpp, plum/ecs/undo.hpp): steps, groups, merging, the limit and the
// clean mark of UndoStack; State and component field changes as steps; the shortcuts per
// shortcut style, with focused text fields keeping their own undo.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "plum/core/undo.hpp"
#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/ecs/undo.hpp"
#include "ui_fixture.hpp"

namespace {

using namespace plum;
using ::testing::ElementsAre;
using ::testing::Return;

// Appends to a log what it does.
class Logged final : public UndoCommand {
 public:
  Logged(std::vector<std::string>& log, std::string name) : log_(log), name_(std::move(name)) {}
  void undo() override { log_.push_back("undo " + name_); }
  void redo() override { log_.push_back("redo " + name_); }

 private:
  std::vector<std::string>& log_;
  std::string name_;
};

TEST(UndoStackTest, UndoAndRedoWalkTheStepsAndTheStatesFollow) {
  UndoStack stack;
  const State<int> value{0};
  EXPECT_FALSE(stack.canUndo().peek());
  setState(stack, "One", value, 1);
  setState(stack, "Two", value, 2);
  EXPECT_TRUE(stack.canUndo().peek());
  EXPECT_FALSE(stack.canRedo().peek());
  EXPECT_EQ(stack.undoLabel().peek(), "Two");

  EXPECT_TRUE(stack.undo());
  EXPECT_EQ(value.peek(), 1);
  EXPECT_EQ(stack.undoLabel().peek(), "One");
  EXPECT_EQ(stack.redoLabel().peek(), "Two");
  EXPECT_TRUE(stack.undo());
  EXPECT_EQ(value.peek(), 0);
  EXPECT_FALSE(stack.undo());
  EXPECT_FALSE(stack.canUndo().peek());

  EXPECT_TRUE(stack.redo());
  EXPECT_EQ(value.peek(), 1);
  EXPECT_TRUE(stack.redo());
  EXPECT_EQ(value.peek(), 2);
  EXPECT_FALSE(stack.redo());
}

TEST(UndoStackTest, ANewStepDropsWhatCouldBeRedone) {
  UndoStack stack;
  const State<int> value{0};
  setState(stack, "One", value, 1);
  setState(stack, "Two", value, 2);
  stack.undo();
  setState(stack, "Three", value, 3);
  EXPECT_FALSE(stack.canRedo().peek());
  EXPECT_EQ(stack.undoCount(), 2U);
  stack.undo();
  EXPECT_EQ(value.peek(), 1);
}

TEST(UndoStackTest, SettingAStateToItsValueRecordsNothing) {
  UndoStack stack;
  const State<int> value{4};
  EXPECT_FALSE(setState(stack, "Same", value, 4));
  EXPECT_EQ(stack.undoCount(), 0U);
}

TEST(UndoStackTest, WhatAFunctionDidToAStateIsAStep) {
  UndoStack stack;
  const State<std::vector<int>> values{{1, 2, 3}};
  const auto remove = [&](int which) { values.mutate([&](std::vector<int>& all) { std::erase(all, which); }); };
  EXPECT_TRUE(recordChange(stack, "Remove", values, [&] { remove(2); }));
  EXPECT_EQ(values.peek(), (std::vector<int>{1, 3}));
  EXPECT_FALSE(recordChange(stack, "Remove", values, [&] { remove(7); })) << "nothing was removed";
  EXPECT_FALSE(recordChange(stack, "Nothing", values, [] {}));
  EXPECT_EQ(stack.undoCount(), 1U);
  EXPECT_EQ(stack.undoLabel().peek(), "Remove");
  stack.undo();
  EXPECT_EQ(values.peek(), (std::vector<int>{1, 2, 3}));
  stack.redo();
  EXPECT_EQ(values.peek(), (std::vector<int>{1, 3}));
}

TEST(UndoStackTest, WhatAFunctionDidCanMergeAndIsNotRecordedWhenItThrows) {
  UndoStack stack;
  const State<int> value{0};
  for (int i = 1; i <= 3; ++i) {
    recordChange(stack, "Drag", value, [&] { value.set(i); }, true);
  }
  EXPECT_EQ(stack.undoCount(), 1U);
  EXPECT_THROW(recordChange(stack, "Throws", value, [] { throw std::runtime_error{"no"}; }), std::runtime_error);
  EXPECT_EQ(stack.undoCount(), 1U);
  stack.undo();
  EXPECT_EQ(value.peek(), 0);
}

TEST(UndoStackTest, AGroupIsOneStepUndoneInReverseOrder) {
  UndoStack stack;
  std::vector<std::string> log;
  {
    const UndoGroup outer{stack, "Both"};
    stack.push("a", std::make_unique<Logged>(log, "a"));
    {
      const UndoGroup inner{stack, "ignored"};  // joins the outer group
      stack.push("b", std::make_unique<Logged>(log, "b"));
    }
    EXPECT_EQ(stack.undoCount(), 0U) << "the group is open";
    EXPECT_FALSE(stack.undo()) << "no undo inside a group";
  }
  EXPECT_EQ(stack.undoCount(), 1U);
  EXPECT_EQ(stack.undoLabel().peek(), "Both");
  stack.undo();
  stack.redo();
  EXPECT_THAT(log, ElementsAre("undo b", "undo a", "redo a", "redo b"));

  { const UndoGroup empty{stack, "Nothing"}; }
  EXPECT_EQ(stack.undoCount(), 1U) << "an empty group adds no step";
}

TEST(UndoStackTest, MergeableChangesOfOneTargetBecomeOneStepUntilMergingEnds) {
  UndoStack stack;
  const State<float> x{0.0F};
  const State<float> y{0.0F};
  for (int i = 1; i <= 5; ++i) {
    setState(stack, "Drag", x, static_cast<float>(i), true);  // a drag, frame by frame
  }
  EXPECT_EQ(stack.undoCount(), 1U);
  setState(stack, "Other", y, 1.0F, true);  // another target: a step of its own
  EXPECT_EQ(stack.undoCount(), 2U);
  setState(stack, "Drag", x, 6.0F, true);  // the drag's step was closed by the other push
  EXPECT_EQ(stack.undoCount(), 3U);
  stack.endMerge();
  setState(stack, "Drag", x, 7.0F, true);
  EXPECT_EQ(stack.undoCount(), 4U);
  setState(stack, "Not merged", x, 8.0F);  // pushed without mergeable
  EXPECT_EQ(stack.undoCount(), 5U);

  stack.undo();
  stack.undo();
  stack.undo();
  stack.undo();
  EXPECT_EQ(x.peek(), 5.0F);
  EXPECT_EQ(y.peek(), 0.0F);
  stack.undo();
  EXPECT_EQ(x.peek(), 0.0F) << "the five frames of the drag are one step";
}

TEST(UndoStackTest, UndoClosesMerging) {
  UndoStack stack;
  const State<int> value{0};
  setState(stack, "A", value, 1, true);
  setState(stack, "A", value, 2, true);
  stack.undo();
  stack.redo();
  setState(stack, "A", value, 3, true);
  EXPECT_EQ(stack.undoCount(), 2U);
}

TEST(UndoStackTest, TheLimitDropsTheOldestSteps) {
  UndoStack stack;
  const State<int> value{0};
  stack.setLimit(3);
  for (int i = 1; i <= 5; ++i) {
    setState(stack, "Set", value, i);
  }
  EXPECT_EQ(stack.undoCount(), 3U);
  while (stack.undo()) {
  }
  EXPECT_EQ(value.peek(), 2);
  stack.setLimit(1);
  EXPECT_EQ(stack.redoCount(), 1U);
}

TEST(UndoStackTest, TheCleanMarkFollowsThePosition) {
  UndoStack stack;
  const State<int> value{0};
  EXPECT_TRUE(stack.clean().peek());
  setState(stack, "One", value, 1);
  EXPECT_FALSE(stack.clean().peek());
  stack.markClean();  // saved at 1
  EXPECT_TRUE(stack.clean().peek());
  setState(stack, "Two", value, 2);
  EXPECT_FALSE(stack.clean().peek());
  stack.undo();
  EXPECT_TRUE(stack.clean().peek()) << "back where it was saved";
  stack.undo();
  EXPECT_FALSE(stack.clean().peek());
  setState(stack, "Three", value, 3);  // the saved position is gone
  stack.undo();
  stack.redo();
  EXPECT_FALSE(stack.clean().peek());

  stack.markClean();
  setState(stack, "Merged", value, 4, true);
  setState(stack, "Merged", value, 5, true);
  stack.undo();
  EXPECT_TRUE(stack.clean().peek()) << "the merged step undoes to the saved state";
}

TEST(UndoStackTest, AStepThatTheLimitDropsTakesTheCleanMarkWithIt) {
  UndoStack stack;
  const State<int> value{0};
  stack.setLimit(2);
  stack.markClean();
  for (int i = 1; i <= 3; ++i) {
    setState(stack, "Set", value, i);
  }
  while (stack.undo()) {
  }
  EXPECT_FALSE(stack.clean().peek());
}

// A command whose undo changes something that would record a step: not recorded.
TEST(UndoStackTest, ChangesMadeWhileUndoingAreNotRecorded) {
  UndoStack stack;
  const State<int> other{0};
  class Recording final : public UndoCommand {
   public:
    Recording(UndoStack& s, State<int> o) : stack_(s), other_(std::move(o)) {}
    void undo() override { setState(stack_, "Inner", other_, other_.peek() + 1); }
    void redo() override {}

   private:
    UndoStack& stack_;
    State<int> other_;
  };
  stack.push("Outer", std::make_unique<Recording>(stack, other));
  stack.undo();
  EXPECT_EQ(stack.redoCount(), 1U);
  EXPECT_EQ(stack.undoCount(), 0U);
}

TEST(UndoStackTest, ClearForgetsTheSteps) {
  UndoStack stack;
  const State<int> value{0};
  setState(stack, "One", value, 1);
  stack.markClean();
  stack.clear();
  EXPECT_FALSE(stack.canUndo().peek());
  EXPECT_TRUE(stack.clean().peek());
}

// Runs what the test gives it.
class Scripted final : public UndoCommand {
 public:
  Scripted(std::function<void()> undo, std::function<void()> redo) : undo_(std::move(undo)), redo_(std::move(redo)) {}
  void undo() override { undo_(); }
  void redo() override { redo_(); }

 private:
  std::function<void()> undo_;
  std::function<void()> redo_;
};

// Undoing "New document" may well forget the history.
TEST(UndoStackTest, ClearFromACommandForgetsTheStepsOnceItIsDone) {
  for (const bool redoing : {false, true}) {
    UndoStack stack;
    std::vector<std::string> log;
    const auto clear = [&] {
      stack.clear();
      log.emplace_back("cleared");
    };
    const auto nothing = [] {};
    stack.beginGroup("Group");
    stack.push("", std::make_unique<Logged>(log, "a"));
    stack.push("", std::make_unique<Scripted>(redoing ? std::function<void()>{nothing} : clear, redoing ? clear : std::function<void()>{nothing}));
    stack.push("", std::make_unique<Logged>(log, "b"));
    stack.endGroup();
    EXPECT_TRUE(stack.undo());
    if (redoing) {
      log.clear();
      EXPECT_TRUE(stack.redo());
      EXPECT_THAT(log, ElementsAre("redo a", "cleared", "redo b"));
    } else {
      EXPECT_THAT(log, ElementsAre("undo b", "cleared", "undo a")) << "the whole step";
    }
    EXPECT_EQ(stack.undoCount(), 0U);
    EXPECT_EQ(stack.redoCount(), 0U);
    EXPECT_FALSE(stack.canUndo().peek());
    EXPECT_FALSE(stack.canRedo().peek());
    const State<int> value{0};
    setState(stack, "After", value, 1);
    EXPECT_EQ(stack.undoCount(), 1U) << "it records again";
  }
}

TEST(UndoStackTest, ALimitSetFromACommandDropsStepsOnceItIsDone) {
  UndoStack stack;
  std::vector<std::string> log;
  stack.push("a", std::make_unique<Logged>(log, "a"));
  stack.push("b", std::make_unique<Logged>(log, "b"));
  stack.push("c", std::make_unique<Scripted>([&] { stack.setLimit(1); }, [] {}));
  EXPECT_TRUE(stack.undo());
  EXPECT_EQ(stack.undoCount() + stack.redoCount(), 1U);

  UndoStack other;
  other.push("a", std::make_unique<Scripted>([] {}, [&] {
               other.setLimit(1);
               log.emplace_back("limited"); }));
  other.push("b", std::make_unique<Logged>(log, "b"));
  other.push("c", std::make_unique<Logged>(log, "c"));
  while (other.undo()) {
  }
  log.clear();
  EXPECT_TRUE(other.redo());
  EXPECT_THAT(log, ElementsAre("limited"));
  EXPECT_EQ(other.undoCount() + other.redoCount(), 1U);
}

TEST(UndoStackTest, ACommandCannotUndoOrRedoFurther) {
  UndoStack stack;
  std::vector<std::string> log;
  bool further = true;
  stack.push("a", std::make_unique<Logged>(log, "a"));
  stack.push("b", std::make_unique<Scripted>([&] { further = stack.undo() || stack.redo(); }, [&] { further = stack.undo() || stack.redo(); }));
  EXPECT_TRUE(stack.undo());
  EXPECT_FALSE(further);
  EXPECT_EQ(stack.undoCount(), 1U);
  further = true;
  EXPECT_TRUE(stack.redo());
  EXPECT_FALSE(further);
  EXPECT_EQ(stack.undoCount(), 2U);
  EXPECT_THAT(log, ElementsAre());
}

TEST(UndoStackTest, AStepThatFailsHalfwayIsPutBackAndTheStackGoesOn) {
  UndoStack stack;
  std::vector<std::string> log;
  bool fails = true;
  const auto mayFail = [&] {
    if (fails) {
      throw std::runtime_error{"disk full"};
    }
    log.emplace_back("middle");
  };
  stack.beginGroup("Group");
  stack.push("", std::make_unique<Logged>(log, "a"));
  stack.push("", std::make_unique<Scripted>(mayFail, mayFail));
  stack.push("", std::make_unique<Logged>(log, "b"));
  stack.endGroup();

  EXPECT_THROW((void)stack.undo(), std::runtime_error);
  EXPECT_THAT(log, ElementsAre("undo b", "redo b"));
  EXPECT_FALSE(stack.applying());
  EXPECT_EQ(stack.undoCount(), 1U);
  EXPECT_TRUE(stack.canUndo().peek());
  EXPECT_FALSE(stack.clean().peek());
  log.clear();
  fails = false;
  EXPECT_TRUE(stack.undo()) << "it can be tried again";
  EXPECT_THAT(log, ElementsAre("undo b", "middle", "undo a"));

  log.clear();
  fails = true;
  EXPECT_THROW((void)stack.redo(), std::runtime_error);
  EXPECT_THAT(log, ElementsAre("redo a", "undo a"));
  EXPECT_EQ(stack.undoCount(), 0U);
  EXPECT_EQ(stack.redoCount(), 1U);
  const State<int> value{0};
  setState(stack, "After", value, 1);
  EXPECT_EQ(stack.undoLabel().peek(), "After") << "it records again";
}

TEST(UndoShortcutTest, ShortcutsFollowTheStyle) {
  const auto key = [](Key k, KeyModifiers m) { return KeyEvent{.key = k, .action = KeyAction::Press, .modifiers = m}; };
  const KeyModifiers ctrl{.control = true};
  const KeyModifiers ctrlShift{.shift = true, .control = true};
  const KeyModifiers cmd{.super = true};
  const KeyModifiers cmdShift{.shift = true, .super = true};
  EXPECT_EQ(undoShortcut(key(Key::Z, ctrl), ShortcutStyle::Standard), UndoShortcut::Undo);
  EXPECT_EQ(undoShortcut(key(Key::Z, ctrlShift), ShortcutStyle::Standard), UndoShortcut::Redo);
  EXPECT_EQ(undoShortcut(key(Key::Y, ctrl), ShortcutStyle::Standard), UndoShortcut::Redo);
  EXPECT_FALSE(undoShortcut(key(Key::Z, cmd), ShortcutStyle::Standard));
  EXPECT_EQ(undoShortcut(key(Key::Z, cmd), ShortcutStyle::Mac), UndoShortcut::Undo);
  EXPECT_EQ(undoShortcut(key(Key::Z, cmdShift), ShortcutStyle::Mac), UndoShortcut::Redo);
  EXPECT_FALSE(undoShortcut(key(Key::Y, cmd), ShortcutStyle::Mac));
  EXPECT_FALSE(undoShortcut(key(Key::Z, ctrl), ShortcutStyle::Mac));
  EXPECT_FALSE(undoShortcut(key(Key::Z, {}), ShortcutStyle::Standard));
  KeyEvent release = key(Key::Z, ctrl);
  release.action = KeyAction::Release;
  EXPECT_FALSE(undoShortcut(release, ShortcutStyle::Standard));
}

class UndoEcsTest : public plum::testing_support::UiFixture {
 protected:
  UndoEcsTest() { root.set<LayoutContainer>({}); }
  void SetUp() override {
    ON_CALL(renderer, contentScale()).WillByDefault(Return(1.0F));
    registerReflection(world);
    setShortcutStyle(world, ShortcutStyle::Standard);
  }

  void frame(std::vector<InputEvent> events = {}) { ui.update(root, {.events = std::move(events)}, renderer); }
  static InputEvent ctrl(Key key, bool shift = false) {
    return KeyEvent{.key = key, .action = KeyAction::Press, .modifiers = {.shift = shift, .control = true}};
  }

  UndoStack stack;
};

TEST_F(UndoEcsTest, AFieldChangeIsUndoneThroughTheEnginesRules) {
  const flecs::entity box = spawn(root, BoxVisual{.size = {10, 10}}, LayoutItem{.width = SizeRule::fixed(50)});
  frame();
  ASSERT_TRUE(writeField<LayoutItem>(stack, "Width", box, "width.value", "120"));
  frame();
  EXPECT_EQ(box.get<LayoutRect>().size.x, 120.0F);
  EXPECT_EQ(stack.undoLabel().peek(), "Width");

  stack.undo();
  frame();
  EXPECT_EQ(box.get<LayoutRect>().size.x, 50.0F);
  stack.redo();
  frame();
  EXPECT_EQ(box.get<LayoutRect>().size.x, 120.0F);
}

TEST_F(UndoEcsTest, NoStepForAFailedOrUnchangingWrite) {
  const flecs::entity box = spawn(root, BoxVisual{.size = {10, 10}});
  EXPECT_FALSE(writeField<BoxVisual>(stack, "Bad", box, "size", "nonsense"));
  EXPECT_TRUE(writeField<BoxVisual>(stack, "Same", box, "size.x", "10"));
  EXPECT_EQ(stack.undoCount(), 0U);
}

TEST_F(UndoEcsTest, ADraggedFieldIsOneStepAndOtherFieldsAreNot) {
  const flecs::entity box = spawn(root, Transform2D{}, Floating{});
  for (int i = 1; i <= 10; ++i) {
    writeField<Transform2D>(stack, "Move", box, "position.x", std::to_string(i * 5), true);
  }
  writeField<Transform2D>(stack, "Turn", box, "rotation", "0.5", true);
  EXPECT_EQ(stack.undoCount(), 2U);
  stack.undo();
  stack.undo();
  EXPECT_EQ(box.get<Transform2D>().position.x, 0.0F);
  EXPECT_EQ(box.get<Transform2D>().rotation, 0.0F);
}

TEST_F(UndoEcsTest, UndoingAChangeOfADeletedEntityDoesNothing) {
  const flecs::entity box = spawn(root, BoxVisual{.size = {10, 10}});
  writeField<BoxVisual>(stack, "Resize", box, "size.x", "30");
  box.destruct();
  EXPECT_TRUE(stack.undo());
  EXPECT_TRUE(stack.redo());
}

TEST_F(UndoEcsTest, TheShortcutsUndoAndRedoTheStackOfTheirScope) {
  useUndoStack(root, stack);
  const State<int> value{0};
  setState(stack, "One", value, 1);
  setState(stack, "Two", value, 2);
  frame({ctrl(Key::Z)});
  EXPECT_EQ(value.peek(), 1);
  frame({ctrl(Key::Z)});
  EXPECT_EQ(value.peek(), 0);
  frame({ctrl(Key::Z, true)});
  EXPECT_EQ(value.peek(), 1);
  frame({ctrl(Key::Y)});
  EXPECT_EQ(value.peek(), 2);

  setShortcutStyle(world, ShortcutStyle::Mac);
  frame({ctrl(Key::Z)});
  EXPECT_EQ(value.peek(), 2) << "Ctrl+Z is not undo in the Mac style";
  frame({KeyEvent{.key = Key::Z, .action = KeyAction::Press, .modifiers = {.super = true}}});
  EXPECT_EQ(value.peek(), 1);
}

TEST_F(UndoEcsTest, AFocusedTextFieldUndoesItsOwnTyping) {
  useUndoStack(root, stack);
  const State<int> value{0};
  setState(stack, "One", value, 1);
  const flecs::entity field = spawn(root, TextField{}, LayoutItem{.width = SizeRule::fixed(100)});
  requestFocus(world, field);
  frame();
  frame({TextEvent{U'a'}});
  ASSERT_EQ(field.get<TextField>().text, "a");
  frame({ctrl(Key::Z)});
  EXPECT_EQ(field.get<TextField>().text, "");
  EXPECT_EQ(value.peek(), 1) << "the field took the shortcut";

  requestFocus(world, {});
  frame();
  frame({ctrl(Key::Z)});
  EXPECT_EQ(value.peek(), 0);
}

// Each drag of a slider is one step: its changes are pushed as mergeable, and the press
// that starts the next drag ends the step.
TEST_F(UndoEcsTest, APressInsideTheScopeEndsMerging) {
  useUndoStack(root, stack);
  const flecs::entity box = spawn(root, BoxVisual{}, LayoutItem{SizeRule::fixed(100), SizeRule::fixed(100)}, Interactive{});
  const flecs::entity outside = spawn(world.entity(), Transform2D{}, BoxVisual{});
  const auto drag = [&](float to) {
    for (float x = 1.0F; x <= to; x += 1.0F) {
      writeField<Transform2D>(stack, "Move", outside, "position.x", std::to_string(x), true);
    }
  };
  frame();
  drag(3);
  ui.update(root, {.pointer = {.position = {50, 50}, .primaryDown = true, .inside = true}}, renderer);
  ASSERT_TRUE(box.has<Pressed>());
  ui.update(root, {.pointer = {.position = {50, 50}, .inside = true}}, renderer);
  drag(6);
  EXPECT_EQ(stack.undoCount(), 2U);
}

// Each screen-reader step of a slider is an undo step of its own, though no press comes
// between them (found driving the sandbox through macOS accessibility).
TEST_F(UndoEcsTest, EachScreenReaderActionIsAStepOfItsOwn) {
  useUndoStack(root, stack);
  const State<float> volume{50.0F};
  const flecs::entity slider = spawn(root, LayoutItem{.width = SizeRule::fixed(100), .height = SizeRule::fixed(6)},
                                     Slider{.value = 50.0F, .min = 0.0F, .max = 100.0F, .step = 1.0F});
  slider.observe<ValueChanged>([&](ValueChanged& changed) { setState(stack, "Volume", volume, static_cast<float>(changed.value), true); });
  frame();
  const AccessActionRequest increment{.action = AccessAction::Increment, .target = slider.id()};
  applyAccessActions(root, {&increment, 1});
  applyAccessActions(root, {&increment, 1});
  EXPECT_EQ(volume.peek(), 52.0F);
  EXPECT_EQ(stack.undoCount(), 2U);
  stack.undo();
  EXPECT_EQ(volume.peek(), 51.0F);
}

// A key press is an action of its own; its repeats (a held key) are not.
TEST_F(UndoEcsTest, AKeyPressEndsMergingAndItsRepeatsDoNot) {
  useUndoStack(root, stack);
  const State<int> value{0};
  const auto key = [](KeyAction action) { return InputEvent{KeyEvent{.key = Key::Right, .action = action}}; };
  setState(stack, "Step", value, 1, true);
  frame({key(KeyAction::Press)});
  setState(stack, "Step", value, 2, true);
  frame({key(KeyAction::Repeat)});
  setState(stack, "Step", value, 3, true);
  frame({key(KeyAction::Repeat), key(KeyAction::Release)});
  setState(stack, "Step", value, 4, true);
  EXPECT_EQ(stack.undoCount(), 2U);
}

// Typing into a text field is one burst: its key presses do not end merging.
TEST_F(UndoEcsTest, TypingIntoATextFieldDoesNotEndMerging) {
  useUndoStack(root, stack);
  const flecs::entity field = spawn(root, TextField{}, LayoutItem{.width = SizeRule::fixed(100)});
  requestFocus(world, field);
  frame();
  const State<std::string> draft{std::string{}};
  for (const char c : std::string{"abc"}) {
    frame({KeyEvent{.key = static_cast<Key>(static_cast<int>(Key::A) + (c - 'a')), .action = KeyAction::Press},
           TextEvent{static_cast<char32_t>(c)}});
    setState(stack, "Typing", draft, field.get<TextField>().text, true);
  }
  EXPECT_EQ(draft.peek(), "abc");
  EXPECT_EQ(stack.undoCount(), 1U);
}

// The application reports its own input (a gamepad button, a MIDI controller) the same way;
// actions outside the scope leave its stack alone.
TEST_F(UndoEcsTest, ApplicationActionsInsideTheScopeEndMerging) {
  const flecs::entity panel = spawn(root, LayoutContainer{});
  const flecs::entity knob = spawn(panel, Transform2D{});
  const flecs::entity elsewhere = spawn(root, Transform2D{});
  useUndoStack(panel, stack);
  const State<int> value{0};
  int actions = 0;
  panel.observe<UserAction>([&] { ++actions; });
  setState(stack, "Turn", value, 1, true);
  emitUserAction(elsewhere);
  setState(stack, "Turn", value, 2, true);
  EXPECT_EQ(stack.undoCount(), 1U);
  emitUserAction(knob);
  setState(stack, "Turn", value, 3, true);
  EXPECT_EQ(stack.undoCount(), 2U);
  EXPECT_EQ(actions, 1);
}

}  // namespace
