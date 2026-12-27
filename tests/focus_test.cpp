// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include "key_fallbacks.hpp"

#include <GLFW/glfw3.h>

#include <string>
#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/scene.hpp"
#include "glfw_keys.hpp"

namespace {

using plum::BoxVisual;
using plum::Focusable;
using plum::Focused;
using plum::InputEvent;
using plum::Key;
using plum::KeyAction;
using plum::KeyEvent;
using plum::TextEvent;
using plum::Transform2D;

KeyEvent press(Key key, bool shift = false) {
  return {key, KeyAction::Press, {.shift = shift}};
}

class FocusTest : public ::testing::Test {
 protected:
  void SetUp() override {
    plum::registerSceneComponents(world);
    plum::registerInteractionComponents(world);
    plum::registerFocusComponents(world);
    root = world.entity().set<Transform2D>({});
  }

  flecs::entity field(glm::vec2 center, flecs::entity parent = {}) {
    return world.entity()
        .child_of(parent.is_valid() ? parent : root)
        .set<Transform2D>({.position = center})
        .set<BoxVisual>({.size = {40, 20}})
        .add<plum::Interactive>()
        .add<Focusable>();
  }

  void frame(std::vector<InputEvent> events, bool pressed = false, glm::vec2 at = {}) {
    plum::updateWorldTransforms(root);
    pointer.update(root, {.position = at, .primaryDown = pressed, .inside = true});
    focus.update(root, events, &pointer);
    if (pressed) {  // release, so the next press is a new one
      pointer.update(root, {.position = at, .primaryDown = false, .inside = true});
    }
  }

  flecs::world world;
  flecs::entity root;
  plum::PointerInteraction pointer;
  plum::FocusManager focus;
};

TEST_F(FocusTest, TabCyclesThroughFocusablesInSceneOrderAndWraps) {
  const flecs::entity a = field({50, 50});
  world.entity().child_of(root).set<Transform2D>({}).set<BoxVisual>({.size = {5, 5}});  // not focusable
  const flecs::entity b = field({150, 50});
  const flecs::entity c = field({250, 50});

  frame({press(Key::Tab)});
  EXPECT_EQ(focus.focused(), a);
  EXPECT_TRUE(a.has<Focused>());
  frame({press(Key::Tab), press(Key::Tab)});
  EXPECT_EQ(focus.focused(), c);
  EXPECT_FALSE(a.has<Focused>());
  frame({press(Key::Tab)});
  EXPECT_EQ(focus.focused(), a);  // wrapped
  frame({press(Key::Tab, /*shift=*/true)});
  EXPECT_EQ(focus.focused(), c);  // backwards, wrapped
  frame({press(Key::Tab, true)});
  EXPECT_EQ(focus.focused(), b);
}

TEST_F(FocusTest, TabPassesOverEntitiesOutOfTheTabOrderButClicksFocusThem) {
  const flecs::entity a = field({50, 50});
  const flecs::entity b = field({150, 50}).add<plum::OutOfTabOrder>();
  const flecs::entity c = field({250, 50});

  frame({press(Key::Tab)});
  EXPECT_EQ(focus.focused(), a);
  frame({press(Key::Tab)});
  EXPECT_EQ(focus.focused(), c);  // b skipped
  frame({press(Key::Tab, true)});
  EXPECT_EQ(focus.focused(), a);
  // A click focuses b; Tab goes on from there, Shift+Tab back.
  frame({}, true, {150, 50});
  EXPECT_EQ(focus.focused(), b);
  frame({press(Key::Tab)});
  EXPECT_EQ(focus.focused(), c);
  frame({}, true, {150, 50});
  frame({press(Key::Tab, true)});
  EXPECT_EQ(focus.focused(), a);
  // Nothing in the Tab order: Tab clears focus.
  a.add<plum::OutOfTabOrder>();
  c.add<plum::OutOfTabOrder>();
  frame({press(Key::Tab)});
  EXPECT_FALSE(focus.focused().is_valid());
}

TEST_F(FocusTest, TabSkipsHiddenSubtrees) {
  const flecs::entity group = world.entity().child_of(root).set<Transform2D>({}).add<plum::Hidden>();
  field({50, 50}, group);
  const flecs::entity visible = field({150, 50});
  frame({press(Key::Tab)});
  EXPECT_EQ(focus.focused(), visible);
}

TEST_F(FocusTest, ClickingFocusesAndClickingElsewhereClears) {
  const flecs::entity a = field({50, 50});
  frame({}, /*pressed=*/true, {50, 50});
  EXPECT_EQ(focus.focused(), a);
  frame({}, true, {400, 400});  // empty space
  EXPECT_FALSE(focus.focused().is_valid());
  EXPECT_FALSE(a.has<Focused>());
}

TEST_F(FocusTest, KeysAndTextGoOnlyToTheFocusedEntity) {
  const flecs::entity a = field({50, 50});
  const flecs::entity b = field({150, 50});
  std::u32string typedA;
  std::u32string typedB;
  std::vector<Key> keysA;
  a.observe<plum::TextInput>([&](plum::TextInput& t) { typedA += t.codepoint; });
  b.observe<plum::TextInput>([&](plum::TextInput& t) { typedB += t.codepoint; });
  a.observe<plum::KeyInput>([&](plum::KeyInput& k) { keysA.push_back(k.event.key); });

  frame({TextEvent{U'x'}});  // nothing focused: dropped
  frame({press(Key::Tab), TextEvent{U'h'}, TextEvent{U'é'}, press(Key::Left)});
  EXPECT_EQ(typedA, U"hé");
  EXPECT_TRUE(typedB.empty());
  EXPECT_EQ(keysA, std::vector<Key>{Key::Left});  // Tab is used for navigation
}

TEST_F(FocusTest, EnterAndSpaceActivateFocusedButtons) {
  const flecs::entity button = field({50, 50});
  int clicks = 0;
  button.observe<plum::Click>([&](plum::Click&) { ++clicks; });
  frame({press(Key::Tab), press(Key::Enter), press(Key::Space),
         KeyEvent{Key::Enter, KeyAction::Repeat, {}}});
  EXPECT_EQ(clicks, 2);  // repeats do not activate
}

TEST_F(FocusTest, AClickSaysWhichKeysWereHeld) {
  std::vector<bool> shift;
  field({50, 50}).observe<plum::Click>([&](plum::Click& click) { shift.push_back(click.modifiers.shift); });
  frame({press(Key::Tab), press(Key::Enter), KeyEvent{Key::Space, KeyAction::Press, {.shift = true}}});
  plum::updateWorldTransforms(root);
  pointer.update(root, {.position = {50, 50}, .primaryDown = true, .inside = true});
  pointer.update(root, {.position = {50, 50}, .inside = true, .modifiers = {.shift = true}});
  EXPECT_EQ(shift, (std::vector<bool>{false, true, true}));
}

TEST_F(FocusTest, TextEntitiesReceiveEnterAndSpaceAsInput) {
  const flecs::entity input = field({50, 50}).add<plum::AcceptsText>();
  int clicks = 0;
  std::vector<Key> keys;
  input.observe<plum::Click>([&](plum::Click&) { ++clicks; });
  input.observe<plum::KeyInput>([&](plum::KeyInput& k) { keys.push_back(k.event.key); });
  frame({press(Key::Tab), press(Key::Enter), press(Key::Space)});
  EXPECT_EQ(clicks, 0);
  EXPECT_EQ(keys, (std::vector<Key>{Key::Enter, Key::Space}));
}

TEST_F(FocusTest, FocusChangesEmitLostAndGained) {
  const flecs::entity a = field({50, 50});
  const flecs::entity b = field({150, 50});
  std::vector<std::string> log;
  a.observe<plum::FocusGained>([&] { log.push_back("a+"); });
  a.observe<plum::FocusLost>([&] { log.push_back("a-"); });
  b.observe<plum::FocusGained>([&] { log.push_back("b+"); });
  frame({press(Key::Tab), press(Key::Tab)});
  EXPECT_EQ(log, (std::vector<std::string>{"a+", "a-", "b+"}));
}

TEST_F(FocusTest, DropsFocusWhenTheEntityIsDeletedOrHidden) {
  const flecs::entity a = field({50, 50});
  const flecs::entity b = field({150, 50});
  frame({press(Key::Tab)});
  a.destruct();
  frame({TextEvent{U'x'}});
  EXPECT_FALSE(focus.focused().is_valid());

  focus.focus(b);
  b.add<plum::Hidden>();
  frame({});
  EXPECT_FALSE(focus.focused().is_valid());
  EXPECT_FALSE(b.has<Focused>());
}

TEST(GlfwKeysTest, MapsKeysAndModifiers) {
  using plum::detail::keyFromGlfw;
  EXPECT_EQ(keyFromGlfw(GLFW_KEY_A), Key::A);
  EXPECT_EQ(keyFromGlfw(GLFW_KEY_Z), Key::Z);
  EXPECT_EQ(keyFromGlfw(GLFW_KEY_7), Key::Num7);
  EXPECT_EQ(keyFromGlfw(GLFW_KEY_F12), Key::F12);
  EXPECT_EQ(keyFromGlfw(GLFW_KEY_KP_ENTER), Key::Enter);
  EXPECT_EQ(keyFromGlfw(GLFW_KEY_BACKSPACE), Key::Backspace);
  EXPECT_EQ(keyFromGlfw(GLFW_KEY_COMMA), Key::Comma);
  EXPECT_EQ(keyFromGlfw(GLFW_KEY_GRAVE_ACCENT), Key::GraveAccent);
  EXPECT_EQ(keyFromGlfw(GLFW_KEY_WORLD_1), Key::Unknown);
  const plum::KeyModifiers mods = plum::detail::modifiersFromGlfw(GLFW_MOD_SHIFT | GLFW_MOD_CONTROL);
  EXPECT_TRUE(mods.shift);
  EXPECT_TRUE(mods.control);
  EXPECT_FALSE(mods.alt);
}

// --- Bubbling, global shortcuts, Escape ---

TEST_F(FocusTest, KeysBubbleToAncestorsUntilHandled) {
  const flecs::entity group = world.entity().child_of(root).set<Transform2D>({});
  const flecs::entity a = field({50, 50}, group);
  std::vector<std::string> seen;
  a.observe<plum::KeyInput>([&](plum::KeyInput&) { seen.push_back("a"); });
  group.observe<plum::KeyInput>([&](plum::KeyInput& input) {
    seen.push_back("group");
    input.handled = input.event.key == Key::Enter;
  });
  root.observe<plum::KeyInput>([&](plum::KeyInput&) { seen.push_back("root"); });
  focus.focus(a);
  frame({press(Key::F1)});
  EXPECT_EQ(seen, (std::vector<std::string>{"a", "group", "root"}));
  seen.clear();
  frame({press(Key::Enter)});
  EXPECT_EQ(seen, (std::vector<std::string>{"a", "group"}));  // handled: stops there
}

TEST_F(FocusTest, WithNothingFocusedKeysGoToTheRoot) {
  int shortcuts = 0;
  std::u32string typed;
  root.observe<plum::KeyInput>([&](plum::KeyInput& input) {
    shortcuts += input.event.key == Key::S && input.event.modifiers.control ? 1 : 0;
  });
  root.observe<plum::TextInput>([&](plum::TextInput& input) { typed += input.codepoint; });
  frame({KeyEvent{Key::S, KeyAction::Press, {.control = true}}, TextEvent{U'x'}});
  EXPECT_EQ(shortcuts, 1);
  EXPECT_EQ(typed, U"x");
}

TEST_F(FocusTest, EscapeClearsFocusUnlessSomethingHandledIt) {
  const flecs::entity a = field({50, 50});
  int lost = 0;
  a.observe<plum::FocusLost>([&] { ++lost; });
  bool keep = true;
  a.observe<plum::KeyInput>([&](plum::KeyInput& input) { input.handled = keep; });
  focus.focus(a);
  frame({press(Key::Escape)});
  EXPECT_EQ(focus.focused(), a);  // the entity used it
  keep = false;
  frame({press(Key::Escape)});
  EXPECT_FALSE(focus.focused().is_valid());
  EXPECT_EQ(lost, 1);
}

TEST_F(FocusTest, ClicksBubbleToo) {
  const flecs::entity group = world.entity().child_of(root).set<Transform2D>({});
  const flecs::entity a = field({50, 50}, group);
  int groupClicks = 0;
  group.observe<plum::Click>([&](plum::Click&) { ++groupClicks; });
  frame({}, /*pressed=*/true, {50, 50});
  EXPECT_EQ(groupClicks, 1);
  a.observe<plum::Click>([&](plum::Click& click) { click.handled = true; });
  frame({}, /*pressed=*/true, {50, 50});
  EXPECT_EQ(groupClicks, 1);  // handled by the button itself
  focus.focus(a);
  frame({press(Key::Enter)});  // keyboard activation bubbles the same way
  EXPECT_EQ(groupClicks, 1);
}

}  // namespace

namespace {

TEST_F(FocusTest, CodeWithoutAFocusManagerCanRequestFocus) {
  const flecs::entity a = field({50, 50});
  const flecs::entity b = field({150, 50});
  // From inside an event handler, as widgets do.
  a.observe<plum::Click>([b](plum::Click&) { plum::requestFocus(b.world(), b); });
  frame({}, true, {50, 50});
  EXPECT_EQ(focus.focused(), a);  // the press focused a; the request applies next update
  frame({});
  EXPECT_EQ(focus.focused(), b);
  frame({});
  EXPECT_EQ(focus.focused(), b);  // applied once
  plum::requestFocus(world, flecs::entity{});
  frame({});
  EXPECT_FALSE(focus.focused().is_valid());
}

TEST_F(FocusTest, AHandlerMayAskForTheFocusWithAnEntityFromItsStage) {
  const flecs::entity a = field({50, 50});
  const flecs::entity inside = field({150, 50}, a);
  a.observe<plum::Click>([inside](flecs::entity self, plum::Click&) {
    self.children([inside](flecs::entity child) {
      if (child == inside) {
        plum::requestFocus(child.world(), child);
      }
    });
  });
  frame({}, true, {50, 50});
  frame({});
  frame({});
  EXPECT_EQ(focus.focused(), inside);
  EXPECT_TRUE(inside.has<Focused>());
}

TEST_F(FocusTest, NoFocusRingHidesTheRing) {
  const flecs::entity a = field({50, 50}).add<plum::NoFocusRing>();
  focus.focus(a);
  frame({});
  EXPECT_TRUE(focus.ring().has<plum::Hidden>());
  a.remove<plum::NoFocusRing>();
  frame({});
  EXPECT_FALSE(focus.ring().has<plum::Hidden>());
}

TEST_F(FocusTest, AnEntityThatIsNoLongerFocusableLosesTheFocus) {
  const flecs::entity a = field({50, 50});
  const flecs::entity b = field({150, 50});
  int lost = 0;
  int keys = 0;
  a.observe<plum::FocusLost>([&] { ++lost; });
  a.observe<plum::KeyInput>([&](plum::KeyInput&) { ++keys; });
  frame({press(Key::Tab)});
  ASSERT_TRUE(a.has<Focused>());
  a.remove<Focusable>();
  frame({press(Key::A)});
  EXPECT_FALSE(a.has<Focused>());
  EXPECT_FALSE(focus.focused().is_valid());
  EXPECT_EQ(lost, 1);
  EXPECT_EQ(keys, 0);
  frame({press(Key::Tab)});
  EXPECT_EQ(focus.focused(), b);
}

struct TakesTab {};

// What an editor in a table does with Tab: its own work, before the focus would move.
TEST_F(FocusTest, APreviewMayTakeKeysAndTabBeforeTheyAreDelivered) {
  world.component<TakesTab>();
  plum::detail::addInputPreview(world, [](plum::detail::ComingInput& input) {
    return input.focused.is_valid() && input.focused.has<TakesTab>() && input.key != nullptr && input.key->key == Key::Tab;
  });
  const flecs::entity a = field({50, 50});
  const flecs::entity b = field({150, 50});
  int keys = 0;
  a.observe<plum::KeyInput>([&](plum::KeyInput&) { ++keys; });
  a.add<TakesTab>();
  focus.focus(a);
  frame({press(Key::Tab), press(Key::A)});
  EXPECT_EQ(focus.focused(), a);
  EXPECT_EQ(keys, 1) << "other keys come as ever";
  a.remove<TakesTab>();
  frame({press(Key::Tab)});
  EXPECT_EQ(focus.focused(), b);
}

// Code can give the focus to anything; it keeps it.
TEST_F(FocusTest, AnEntityThatNeverWasFocusableKeepsTheFocusItWasGiven) {
  const flecs::entity a = world.entity().child_of(root).set<Transform2D>({});
  focus.focus(a);
  frame({});
  frame({});
  EXPECT_EQ(focus.focused(), a);
}

}  // namespace
