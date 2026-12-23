// SPDX-License-Identifier: MPL-2.0
// cloneSubtree: values, children, references inside the copy, widgets set up again.
#include <gtest/gtest.h>
#include <gmock/gmock.h>

#include <string>
#include <vector>

#include "plum/ecs/clone.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "ui_fixture.hpp"

namespace {

using namespace plum;

struct Health {  // an application component nobody described
  float value{100.0F};
  std::string label;
};

class CloneTest : public plum::testing_support::UiFixture {
 protected:
  CloneTest() { root.set<LayoutContainer>({.direction = LayoutDirection::Column}); }
  void frame() { ui.update(root, {}, renderer); }
  static std::vector<flecs::entity> childrenOf(flecs::entity e) {
    std::vector<flecs::entity> found;
    e.children([&](flecs::entity c) {
      if (!c.has(flecs::Observer)) {
        found.push_back(c);
      }
    });
    return found;
  }
  static int partsOf(flecs::entity e) {
    int count = 0;
    e.children([&](flecs::entity c) { count += c.has<WidgetPart>() ? 1 : 0; });
    return count;
  }
};

TEST_F(CloneTest, ValuesAndChildrenAreCopiedButNotHandlersStateOrTheRootsName) {
  const flecs::entity card = spawn(root, Transform2D{.position = {10, 20}, .rotation = 0.3F},
                                   BoxVisual{.size = {80, 40}, .color = {1, 0, 0, 1}}, Health{.value = 42, .label = "hp"});
  card.set_name("card");
  card.add<Hovered>();
  const flecs::entity caption = spawn(card, Transform2D{}, TextVisual{.text = "Title"});
  caption.set_name("caption");
  spawn(card, Transform2D{}, BoxVisual{.size = {5, 5}});
  int clicks = 0;
  card.observe<Click>([&clicks](Click&) { ++clicks; });

  const flecs::entity copy = cloneSubtree(card, root);
  ASSERT_TRUE(copy.is_valid());
  EXPECT_EQ(copy.parent(), root);
  EXPECT_EQ(copy.get<Transform2D>().position, (glm::vec2{10, 20}));
  EXPECT_EQ(copy.get<Transform2D>().rotation, 0.3F);
  EXPECT_EQ(copy.get<BoxVisual>().size, (glm::vec2{80, 40}));
  EXPECT_EQ(copy.get<Health>().value, 42.0F);
  EXPECT_EQ(copy.get<Health>().label, "hp");
  EXPECT_FALSE(copy.has<Hovered>()) << "state tags are the engine's";
  EXPECT_EQ(copy.name().length(), 0U) << "names are unique among siblings";
  const std::vector<flecs::entity> children = childrenOf(copy);
  ASSERT_EQ(children.size(), 2U);
  EXPECT_EQ(children[0].get<TextVisual>().text, "Title");
  EXPECT_STREQ(children[0].name().c_str(), "caption");
  EXPECT_EQ(children[1].get<BoxVisual>().size, (glm::vec2{5, 5}));
  copy.emit<Click>({});
  EXPECT_EQ(clicks, 0) << "the handler stays with the original";
  // Changing the copy leaves the original.
  copy.ensure<Health>().label = "copy";
  EXPECT_EQ(card.get<Health>().label, "hp");
}

TEST_F(CloneTest, AComponentDescribedAfterTheFirstCopyFollowsItsNewRole) {
  const flecs::entity unit = spawn(root, Health{.value = 7, .label = {}});
  EXPECT_TRUE(cloneSubtree(unit, root).has<Health>());
  EXPECT_FALSE(componentRole(world.component<Health>()).has_value());
  reflect<Health>(world, ComponentRole::Internal);
  EXPECT_FALSE(cloneSubtree(unit, root).has<Health>());
}

TEST_F(CloneTest, ReferencesInsideTheSubtreePointAtTheCopies) {
  const flecs::entity button = makeButton(root, "OK");
  const flecs::entity outside = spawn(root, Transform2D{});
  const flecs::entity follower = spawn(button, Transform2D{}, StateFrom{button});
  spawn(button, Transform2D{}, StateFrom{outside});
  frame();
  const flecs::entity copy = cloneSubtree(button, root);
  frame();
  const std::vector<flecs::entity> children = childrenOf(copy);
  ASSERT_EQ(children.size(), 3U) << "the button's label (a building block's part) is copied";
  ASSERT_TRUE(copy.has<Button>());
  EXPECT_EQ(copy.get<Button>().label, children[0]);
  EXPECT_EQ(children[0].get<TextVisual>().text, "OK");
  EXPECT_EQ(children[1].get<StateFrom>().source, copy);
  EXPECT_EQ(children[2].get<StateFrom>().source, outside) << "outside the subtree: unchanged";
  EXPECT_EQ(follower.get<StateFrom>().source, button);
}

TEST_F(CloneTest, TextsThatReadLikeAnEntitysPathStay) {
  const flecs::entity save = root.world().entity("Save").set<Transform2D>({});
  const std::string path = "Save.icon";
  spawn(save, TextVisual{.text = "Save"});
  const flecs::entity icon = spawn(save, TextVisual{.text = path});
  icon.set_name("icon");
  ASSERT_STREQ(icon.path(".", "").c_str(), path.c_str());
  const std::vector<flecs::entity> children = childrenOf(cloneSubtree(save, root));
  ASSERT_EQ(children.size(), 2U);
  EXPECT_EQ(children[0].get<TextVisual>().text, "Save");
  EXPECT_EQ(children[1].get<TextVisual>().text, path);
}

TEST_F(CloneTest, WidgetsAndScrollContainersMakeTheirPartsAgainOnce) {
  const flecs::entity box = spawn(root, Checkbox{.label = "Sound"});
  const flecs::entity scroll = spawn(root, LayoutContainer{.direction = LayoutDirection::Column},
                                     LayoutItem{SizeRule::fixed(100), SizeRule::fixed(50)}, ScrollContainer{});
  for (int i = 0; i < 5; ++i) {
    spawn(scroll, LayoutItem{SizeRule::fixed(80), SizeRule::fixed(30)}, BoxVisual{});
  }
  frame();
  frame();
  const flecs::entity boxCopy = cloneSubtree(box, root);
  const flecs::entity scrollCopy = cloneSubtree(scroll, root);
  frame();
  frame();
  EXPECT_GT(partsOf(box), 0);
  EXPECT_EQ(partsOf(boxCopy), partsOf(box));
  EXPECT_EQ(boxCopy.get<Checkbox>().label, "Sound");
  EXPECT_EQ(partsOf(scrollCopy), partsOf(scroll));
  EXPECT_EQ(childrenOf(scrollCopy).size(), childrenOf(scroll).size());
}

TEST_F(CloneTest, NotIntoItsOwnSubtree) {
  const flecs::entity panel = spawn(root, Transform2D{});
  const flecs::entity inner = spawn(panel, Transform2D{});
  EXPECT_FALSE(cloneSubtree(panel, inner).is_valid());
  EXPECT_FALSE(cloneSubtree(panel, panel).is_valid());
  EXPECT_TRUE(cloneSubtree(inner, panel).is_valid());
}

}  // namespace
