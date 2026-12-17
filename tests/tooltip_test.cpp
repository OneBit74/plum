#include <gtest/gtest.h>

#include <vector>

#include "engine/ecs/components.hpp"
#include "engine/ecs/ui.hpp"
#include "engine/ecs/widgets.hpp"
#include "mocks.hpp"

namespace {

using engine::Tooltip;
using engine::TooltipPopup;
using engine::Transform2D;
using ::testing::NiceMock;
using ::testing::Return;

class TooltipTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
    button = world.entity().child_of(root)
                 .set<Transform2D>({.position = {100, 100}})
                 .set<engine::BoxVisual>({.size = {80, 30}})
                 .add<engine::Interactive>()
                 .set<Tooltip>({.text = "Saves the file", .delay = 0.5F});
  }

  // One frame at `seconds` with the pointer at `at` (button down when `down`).
  void frame(float seconds, glm::vec2 at, bool down = false, std::vector<engine::InputEvent> events = {}) {
    ui.update(root, {.pointer = {.position = at, .primaryDown = down, .inside = true}, .events = events,
                     .seconds = seconds},
              renderer);
  }
  std::vector<flecs::entity> popups() {
    std::vector<flecs::entity> found;
    world.each([&](flecs::entity e, const TooltipPopup&) { found.push_back(e); });
    return found;
  }

  flecs::world world;
  engine::UiSystem ui{world};
  NiceMock<engine::testing_support::MockRenderer> renderer;
  flecs::entity root = world.entity().set<Transform2D>({});
  flecs::entity button;
  const glm::vec2 over{100, 100};
  const glm::vec2 away{500, 500};
};

TEST_F(TooltipTest, AppearsBelowAfterTheDelayAndGoesWhenThePointerLeaves) {
  frame(0.0F, over);  // hovered from now on (hover updates after widgets)
  frame(0.1F, over);
  frame(0.4F, over);
  EXPECT_TRUE(popups().empty());
  frame(0.7F, over);
  ASSERT_EQ(popups().size(), 1U);
  const flecs::entity popup = popups().front();
  EXPECT_EQ(popup.get<TooltipPopup>().owner, button);
  // Below the button (its bottom is at y 115), aligned with its left edge (x 60).
  EXPECT_EQ(popup.get<Transform2D>().position, glm::vec2(60, 119));
  bool found = false;
  popup.children([&](flecs::entity c) {
    found = found || (c.has<engine::TextVisual>() && c.get<engine::TextVisual>().text == "Saves the file");
  });
  EXPECT_TRUE(found);
  frame(0.8F, away);
  frame(0.9F, away);
  EXPECT_TRUE(popups().empty());
}

TEST_F(TooltipTest, FollowingThePointerItSitsBelowItAndMovesAlong) {
  button.ensure<Tooltip>().followPointer = true;
  frame(0.0F, over);
  frame(0.1F, over);
  frame(1.0F, over);
  ASSERT_EQ(popups().size(), 1U);
  const flecs::entity popup = popups().front();
  EXPECT_EQ(popup.get<Transform2D>().position, glm::vec2(100, 120));  // 20 px below the pointer
  frame(1.1F, over + glm::vec2{15, 5});
  frame(1.2F, over + glm::vec2{15, 5});
  EXPECT_EQ(popups().front(), popup);  // the same popup, moved
  EXPECT_EQ(popup.get<Transform2D>().position, glm::vec2(115, 125));
}

TEST_F(TooltipTest, APressHidesItUntilThePointerComesBack) {
  frame(0.0F, over);
  frame(0.1F, over);
  frame(1.0F, over);
  ASSERT_EQ(popups().size(), 1U);
  frame(1.1F, over, true);
  frame(1.2F, over, true);
  EXPECT_TRUE(popups().empty());
  frame(3.0F, over);
  EXPECT_TRUE(popups().empty());  // still on the button: stays hidden
  frame(3.1F, away);
  frame(3.2F, over);
  frame(3.3F, over);
  frame(4.0F, over);
  EXPECT_EQ(popups().size(), 1U);
}

TEST_F(TooltipTest, TheInnermostTooltipAroundTheHoveredEntityCounts) {
  button.remove<Tooltip>();
  const flecs::entity panel = world.entity().child_of(root).set<Transform2D>({}).set<Tooltip>({.text = "Panel"});
  const flecs::entity inner = world.entity().child_of(panel)
                                  .set<Transform2D>({.position = {300, 300}})
                                  .set<engine::BoxVisual>({.size = {40, 40}})
                                  .add<engine::Interactive>();
  frame(0.0F, {300, 300});
  frame(0.1F, {300, 300});
  frame(1.0F, {300, 300});
  ASSERT_EQ(popups().size(), 1U);
  EXPECT_EQ(popups().front().get<TooltipPopup>().owner, panel);
  inner.set<Tooltip>({.text = "Inner"});
  frame(1.1F, {300, 300});
  EXPECT_TRUE(popups().empty());  // a new owner starts its own delay
  frame(2.0F, {300, 300});
  ASSERT_EQ(popups().size(), 1U);
  EXPECT_EQ(popups().front().get<TooltipPopup>().owner, inner);
}

TEST_F(TooltipTest, GoesWithItsOwner) {
  frame(0.0F, over);
  frame(0.1F, over);
  frame(1.0F, over);
  ASSERT_EQ(popups().size(), 1U);
  button.destruct();
  frame(1.1F, over);
  frame(1.2F, over);
  EXPECT_TRUE(popups().empty());
}

TEST_F(TooltipTest, EscapeHidesItAndDoesNothingElse) {
  const flecs::entity field = world.entity().child_of(root)
                                  .set<Transform2D>({.position = {300, 300}})
                                  .set<engine::BoxVisual>({.size = {80, 30}})
                                  .add<engine::Interactive>()
                                  .add<engine::Focusable>();
  int keys = 0;
  field.observe<engine::KeyInput>([&keys](engine::KeyInput&) { ++keys; });
  ui.focus().focus(field);
  frame(0.0F, over);
  frame(0.1F, over);
  frame(1.0F, over);
  ASSERT_TRUE(engine::tooltipShown(world));
  const engine::KeyEvent escape{.key = engine::Key::Escape, .action = engine::KeyAction::Press};
  frame(1.1F, over, false, {escape});
  frame(1.2F, over);
  EXPECT_TRUE(popups().empty());
  EXPECT_EQ(ui.focus().focused(), field);  // Escape did not also leave the field
  EXPECT_EQ(keys, 0);
  frame(3.0F, over);
  EXPECT_TRUE(popups().empty());  // until the pointer leaves and comes back
  // Without a tooltip, Escape goes on as usual.
  frame(3.1F, over, false, {escape});
  EXPECT_EQ(keys, 1);
}

}  // namespace
