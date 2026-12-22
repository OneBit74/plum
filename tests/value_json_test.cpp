// The internal helpers for values as JSON (what fields, copies and the Inspector go through).
#include "value_json.hpp"

#include <gtest/gtest.h>

#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scene.hpp"

namespace plum::detail {
namespace {

class ValueJsonTest : public ::testing::Test {
 protected:
  ValueJsonTest() {
    registerSceneComponents(world);
    registerReflection(world);
  }

  flecs::world world;
};

TEST_F(ValueJsonTest, AValueComesBackFromItsJson) {
  const glm::vec2 value{1.5F, -2.0F};
  const std::optional<std::string> json = valueToJson(world, world.component<glm::vec2>(), &value);
  ASSERT_TRUE(json);
  EXPECT_EQ(parseJson<glm::vec2>(world, *json), value);
}

TEST_F(ValueJsonTest, OnlyAWholeTextFits) {
  EXPECT_FALSE(parseJson<glm::vec2>(world, R"({"x":1, "y":2} and more)"));
  EXPECT_FALSE(parseJson<glm::vec2>(world, "no value"));
}

TEST_F(ValueJsonTest, NumbersReadBackAsTheSameFloat) {
  for (const float value : {0.0F, 0.1F, -12.75F, 1.0F / 3.0F, 1234567.0F, 1e-7F}) {
    EXPECT_EQ(parseJson<float>(world, numberJson(value)), value) << numberJson(value);
  }
}

TEST_F(ValueJsonTest, MembersAreFoundByTheirPath) {
  Transform2D transform{.position = {3, 4}};
  const flecs::entity_t type = world.component<Transform2D>();
  const std::optional<ValueLocation> y = locateMember(world, type, &transform, "position.y");
  ASSERT_TRUE(y);
  EXPECT_EQ(y->pointer, &transform.position.y);
  EXPECT_EQ(y->type, world.component<float>().id());
  EXPECT_EQ(locateMember(world, type, &transform, "")->pointer, &transform);
  EXPECT_FALSE(locateMember(world, type, &transform, "position.w"));
  EXPECT_FALSE(locateMember(world, y->type, y->pointer, "x"));  // a float has no members
}

TEST_F(ValueJsonTest, AScratchValueLeavesItsSourceAlone) {
  LayoutItem item{.width = SizeRule::fixed(20)};
  const ValueLocation source{.pointer = &item, .type = world.component<LayoutItem>().id()};
  ScratchValue scratch{world, source};
  ASSERT_TRUE(scratch.parse(R"({"shrink":0})"));
  EXPECT_EQ(static_cast<const LayoutItem*>(scratch.get())->width, SizeRule::fixed(20));
  EXPECT_NE(item.shrink, 0.0F);
  scratch.copyTo(&item);
  EXPECT_EQ(item.shrink, 0.0F);
}

}  // namespace
}  // namespace plum::detail
