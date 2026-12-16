#include <gtest/gtest.h>

#include <GLFW/glfw3.h>

#include <string>
#include <vector>

#include "engine/ecs/components.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/scene.hpp"
#include "glfw_keys.hpp"

namespace {

using engine::BoxVisual;
using engine::Focusable;
using engine::Focused;
using engine::InputEvent;
using engine::Key;
using engine::KeyAction;
using engine::KeyEvent;
using engine::TextEvent;
using engine::Transform2D;

KeyEvent press(Key key, bool shift = false) {
  return {key, KeyAction::Press, {.shift = shift}};
}

class FocusTest : public ::testing::Test {
 protected:
  void SetUp() override {
    engine::registerSceneComponents(world);
    engine::registerInteractionComponents(world);
    engine::registerFocusComponents(world);
    root = world.entity().set<Transform2D>({});
  }

  flecs::entity field(glm::vec2 center, flecs::entity parent = {}) {
    return world.entity()
        .child_of(parent.is_valid() ? parent : root)
        .set<Transform2D>({.position = center})
        .set<BoxVisual>({.size = {40, 20}})
        .add<engine::Interactive>()
        .add<Focusable>();
  }

  void frame(std::vector<InputEvent> events, bool pressed = false, glm::vec2 at = {}) {
    engine::updateWorldTransforms(root);
    pointer.update(root, {.position = at, .primaryDown = pressed, .inside = true});
    focus.update(root, events, &pointer);
    if (pressed) {  // release, so the next press is a new one
      pointer.update(root, {.position = at, .primaryDown = false, .inside = true});
    }
  }

  flecs::world world;
  flecs::entity root;
  engine::PointerInteraction pointer;
  engine::FocusManager focus;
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
  const flecs::entity b = field({150, 50}).add<engine::OutOfTabOrder>();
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
  a.add<engine::OutOfTabOrder>();
  c.add<engine::OutOfTabOrder>();
  frame({press(Key::Tab)});
  EXPECT_FALSE(focus.focused().is_valid());
}

TEST_F(FocusTest, TabSkipsHiddenSubtrees) {
  const flecs::entity group = world.entity().child_of(root).set<Transform2D>({}).add<engine::Hidden>();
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
  a.observe<engine::TextInput>([&](engine::TextInput& t) { typedA += t.codepoint; });
  b.observe<engine::TextInput>([&](engine::TextInput& t) { typedB += t.codepoint; });
  a.observe<engine::KeyInput>([&](engine::KeyInput& k) { keysA.push_back(k.event.key); });

  frame({TextEvent{U'x'}});  // nothing focused: dropped
  frame({press(Key::Tab), TextEvent{U'h'}, TextEvent{U'é'}, press(Key::Left)});
  EXPECT_EQ(typedA, U"hé");
  EXPECT_TRUE(typedB.empty());
  EXPECT_EQ(keysA, std::vector<Key>{Key::Left});  // Tab is used for navigation
}

TEST_F(FocusTest, EnterAndSpaceActivateFocusedButtons) {
  const flecs::entity button = field({50, 50});
  int clicks = 0;
  button.observe<engine::Click>([&](engine::Click&) { ++clicks; });
  frame({press(Key::Tab), press(Key::Enter), press(Key::Space),
         KeyEvent{Key::Enter, KeyAction::Repeat, {}}});
  EXPECT_EQ(clicks, 2);  // repeats do not activate
}

TEST_F(FocusTest, TextEntitiesReceiveEnterAndSpaceAsInput) {
  const flecs::entity input = field({50, 50}).add<engine::AcceptsText>();
  int clicks = 0;
  std::vector<Key> keys;
  input.observe<engine::Click>([&](engine::Click&) { ++clicks; });
  input.observe<engine::KeyInput>([&](engine::KeyInput& k) { keys.push_back(k.event.key); });
  frame({press(Key::Tab), press(Key::Enter), press(Key::Space)});
  EXPECT_EQ(clicks, 0);
  EXPECT_EQ(keys, (std::vector<Key>{Key::Enter, Key::Space}));
}

TEST_F(FocusTest, FocusChangesEmitLostAndGained) {
  const flecs::entity a = field({50, 50});
  const flecs::entity b = field({150, 50});
  std::vector<std::string> log;
  a.observe<engine::FocusGained>([&] { log.push_back("a+"); });
  a.observe<engine::FocusLost>([&] { log.push_back("a-"); });
  b.observe<engine::FocusGained>([&] { log.push_back("b+"); });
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
  b.add<engine::Hidden>();
  frame({});
  EXPECT_FALSE(focus.focused().is_valid());
  EXPECT_FALSE(b.has<Focused>());
}

TEST(GlfwKeysTest, MapsKeysAndModifiers) {
  using engine::detail::keyFromGlfw;
  EXPECT_EQ(keyFromGlfw(GLFW_KEY_A), Key::A);
  EXPECT_EQ(keyFromGlfw(GLFW_KEY_Z), Key::Z);
  EXPECT_EQ(keyFromGlfw(GLFW_KEY_7), Key::Num7);
  EXPECT_EQ(keyFromGlfw(GLFW_KEY_F12), Key::F12);
  EXPECT_EQ(keyFromGlfw(GLFW_KEY_KP_ENTER), Key::Enter);
  EXPECT_EQ(keyFromGlfw(GLFW_KEY_BACKSPACE), Key::Backspace);
  EXPECT_EQ(keyFromGlfw(GLFW_KEY_WORLD_1), Key::Unknown);
  const engine::KeyModifiers mods = engine::detail::modifiersFromGlfw(GLFW_MOD_SHIFT | GLFW_MOD_CONTROL);
  EXPECT_TRUE(mods.shift);
  EXPECT_TRUE(mods.control);
  EXPECT_FALSE(mods.alt);
}

// --- Bubbling, global shortcuts, Escape ---

TEST_F(FocusTest, KeysBubbleToAncestorsUntilHandled) {
  const flecs::entity group = world.entity().child_of(root).set<Transform2D>({});
  const flecs::entity a = field({50, 50}, group);
  std::vector<std::string> seen;
  a.observe<engine::KeyInput>([&](engine::KeyInput&) { seen.push_back("a"); });
  group.observe<engine::KeyInput>([&](engine::KeyInput& input) {
    seen.push_back("group");
    input.handled = input.event.key == Key::Enter;
  });
  root.observe<engine::KeyInput>([&](engine::KeyInput&) { seen.push_back("root"); });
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
  root.observe<engine::KeyInput>([&](engine::KeyInput& input) {
    shortcuts += input.event.key == Key::S && input.event.modifiers.control ? 1 : 0;
  });
  root.observe<engine::TextInput>([&](engine::TextInput& input) { typed += input.codepoint; });
  frame({KeyEvent{Key::S, KeyAction::Press, {.control = true}}, TextEvent{U'x'}});
  EXPECT_EQ(shortcuts, 1);
  EXPECT_EQ(typed, U"x");
}

TEST_F(FocusTest, EscapeClearsFocusUnlessSomethingHandledIt) {
  const flecs::entity a = field({50, 50});
  int lost = 0;
  a.observe<engine::FocusLost>([&] { ++lost; });
  bool keep = true;
  a.observe<engine::KeyInput>([&](engine::KeyInput& input) { input.handled = keep; });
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
  group.observe<engine::Click>([&](engine::Click&) { ++groupClicks; });
  frame({}, /*pressed=*/true, {50, 50});
  EXPECT_EQ(groupClicks, 1);
  a.observe<engine::Click>([&](engine::Click& click) { click.handled = true; });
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
  a.observe<engine::Click>([b](engine::Click&) { engine::requestFocus(b.world(), b); });
  frame({}, true, {50, 50});
  EXPECT_EQ(focus.focused(), a);  // the press focused a; the request applies next update
  frame({});
  EXPECT_EQ(focus.focused(), b);
  frame({});
  EXPECT_EQ(focus.focused(), b);  // applied once
  engine::requestFocus(world, flecs::entity{});
  frame({});
  EXPECT_FALSE(focus.focused().is_valid());
}

TEST_F(FocusTest, NoFocusRingHidesTheRing) {
  const flecs::entity a = field({50, 50}).add<engine::NoFocusRing>();
  focus.focus(a);
  frame({});
  EXPECT_TRUE(focus.ring().has<engine::Hidden>());
  a.remove<engine::NoFocusRing>();
  frame({});
  EXPECT_FALSE(focus.ring().has<engine::Hidden>());
}

}  // namespace
