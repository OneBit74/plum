// SPDX-License-Identifier: MPL-2.0
// Going back to what was selected before in the Inspector, and forward again.
#if PLUM_DEV_TOOLS

#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "plum/dev/inspector_parts.hpp"
#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/widgets.hpp"
#include "dev_mode_fixture.hpp"
#include "entity_tree.hpp"
#include "selection_trail.hpp"
#include "tree_edit.hpp"

namespace plum {
namespace {

using testing_support::DevModeTest;
using testing_support::findInInspector;
using testing_support::inInspector;

class SelectionTrailTest : public DevModeTest {
 protected:
  void SetUp() override {
    DevModeTest::SetUp();
    dev::setEnabled(ui, true);
    frame();
  }
  void select(flecs::entity e) {
    dev::select(ui, e);
    frame();
    frame();
  }
  [[nodiscard]] flecs::entity button(const std::string& name) const {
    return findInInspector<Accessible>(ui, [&](const Accessible& accessible) { return accessible.name == name; });
  }
  void click(const std::string& name) {
    inInspector(ui, [at = button(name)] { at.emit<Click>({}); });
    frame();
    frame();
  }
  void key(Key k, KeyModifiers modifiers = {}) {
    system.made[0]->events = {KeyEvent{.key = k, .action = KeyAction::Press, .modifiers = modifiers}};
    frame();
    system.made[0]->events = {};
    frame();
  }
  [[nodiscard]] std::string tip(const std::string& name) const { return button(name).get<Tooltip>().text; }

  flecs::entity a = spawn(root, Transform2D{}, BoxVisual{.size = {20, 20}});
  flecs::entity b = spawn(root, Transform2D{}, BoxVisual{.size = {20, 20}});
  flecs::entity c = spawn(root, Transform2D{}, BoxVisual{.size = {20, 20}});
};

TEST_F(SelectionTrailTest, TheButtonsGoBackAndForward) {
  EXPECT_EQ(tip("Back"), "Nothing to go back to");
  select(a);
  EXPECT_EQ(tip("Back"), "Nothing to go back to");
  select(b);
  select(c);
  EXPECT_TRUE(tip("Back").starts_with("Back to " + dev::entityLabel(b))) << tip("Back");
  EXPECT_EQ(tip("Forward"), "Nothing to go forward to");
  click("Back");
  EXPECT_EQ(dev::selected(ui), b);
  click("Back");
  EXPECT_EQ(dev::selected(ui), a);
  click("Back");  // the start: nothing happens
  EXPECT_EQ(dev::selected(ui), a);
  EXPECT_TRUE(tip("Forward").starts_with("Forward to " + dev::entityLabel(b))) << tip("Forward");
  click("Forward");
  EXPECT_EQ(dev::selected(ui), b);
  // Another choice drops what was ahead.
  select(a);
  EXPECT_EQ(tip("Forward"), "Nothing to go forward to");
  click("Back");
  EXPECT_EQ(dev::selected(ui), b);
}

TEST_F(SelectionTrailTest, AJumpByTheBreadcrumbIsTakenBack) {
  const flecs::entity inner = spawn(a, Transform2D{}, BoxVisual{.size = {5, 5}});
  select(inner);
  const flecs::entity crumb = findInInspector<Tooltip>(ui, [&](const Tooltip& t) { return t.text == dev::entityLabel(a); });
  ASSERT_TRUE(crumb.is_valid());
  inInspector(ui, [crumb] { crumb.emit<Click>({}); });
  frame();
  frame();
  ASSERT_EQ(dev::selected(ui), a);
  click("Back");
  EXPECT_EQ(dev::selected(ui), inner);
}

TEST_F(SelectionTrailTest, TheShortcutsGoBackAndForward) {
  const bool mac = shortcutStyleOf(dev::inspectorWindow(ui).world()) == ShortcutStyle::Mac;
  const KeyModifiers primary{.control = !mac, .super = mac};
  select(a);
  select(b);
  key(Key::LeftBracket);  // without the modifier it is nobody's
  EXPECT_EQ(dev::selected(ui), b);
  key(Key::LeftBracket, primary);
  EXPECT_EQ(dev::selected(ui), a);
  key(Key::RightBracket, primary);
  EXPECT_EQ(dev::selected(ui), b);
}

TEST_F(SelectionTrailTest, DeletedEntitiesArePassedOver) {
  select(a);
  select(b);
  select(c);
  b.destruct();
  frame();
  click("Back");
  EXPECT_EQ(dev::selected(ui), a);
  click("Forward");
  EXPECT_EQ(dev::selected(ui), c);
  // The selection itself gone: back to the one before it.
  c.destruct();
  frame();
  EXPECT_FALSE(dev::selected(ui).is_valid());
  click("Back");
  EXPECT_EQ(dev::selected(ui), a);
}

TEST_F(SelectionTrailTest, OutlivesTheWindow) {
  select(a);
  select(b);
  dev::setEnabled(ui, false);
  frame();
  dev::setEnabled(ui, true);
  frame();
  frame();
  click("Back");
  EXPECT_EQ(dev::selected(ui), a);
}

// The arrow keys select each row they pass: one step, not one for each row.
TEST_F(SelectionTrailTest, AWalkThroughTheTreeIsOneStep) {
  select(c);
  select(a);
  const flecs::entity tree = dev::entityTree(ui);
  flecs::entity row;
  tree.children([&](flecs::entity e) {
    if (const TreeRow* r = e.try_get<TreeRow>(); r != nullptr && r->key == a.id()) {
      row = e;
    }
  });
  ASSERT_TRUE(row.is_valid());
  inInspector(ui, [row] { requestFocus(row.world(), row); });
  frame();
  frame();
  key(Key::Down);
  ASSERT_EQ(dev::selected(ui), b);
  key(Key::Down);
  ASSERT_EQ(dev::selected(ui), c);
  click("Back");
  EXPECT_EQ(dev::selected(ui), a);
  click("Forward");
  EXPECT_EQ(dev::selected(ui), c);
}

TEST_F(SelectionTrailTest, AWalkBackToItsStartLeavesNoStep) {
  dev::SelectionTrail trail;
  trail.record(a, false);
  trail.record(b, true);
  trail.record(a, true);
  EXPECT_FALSE(trail.previous(a).is_valid());
  trail.record(b, true);  // the start is not replaced by the next walk
  EXPECT_EQ(trail.previous(b), a);
}

TEST_F(SelectionTrailTest, TheOldestStepsGoFirst) {
  dev::SelectionTrail trail;
  for (std::size_t i = 0; i < dev::SelectionTrail::kMost; ++i) {
    trail.record(i % 2 == 0 ? a : b, false);
  }
  trail.record(c, false);
  std::size_t steps = 0;
  for (dev::Selection at{c}; (at = trail.goBack(at)).is_valid();) {
    ++steps;
  }
  EXPECT_EQ(steps, dev::SelectionTrail::kMost - 1);
}

TEST_F(SelectionTrailTest, SeveralEntitiesAreOneStepAndComeBackTogether) {
  select(a);
  dev::selectSeveral(ui, {b, c});
  frame();
  frame();
  dev::selectSeveral(ui, {b, c, a});  // one more: the same step
  frame();
  frame();
  select(root);
  EXPECT_TRUE(tip("Back").starts_with("Back to 3 entities"));
  click("Back");
  EXPECT_EQ(dev::selectedAll(ui), (std::vector<flecs::entity>{b, c, a}));
  click("Back");
  EXPECT_EQ(dev::selectedAll(ui), std::vector<flecs::entity>{a});
  c.destruct();
  click("Forward");
  EXPECT_EQ(dev::selectedAll(ui), (std::vector<flecs::entity>{b, a})) << "without the one that is gone";
}

}  // namespace
}  // namespace plum

#endif
