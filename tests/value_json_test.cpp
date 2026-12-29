// SPDX-License-Identifier: MPL-2.0
// The internal helpers for values as JSON (what fields, copies and the Inspector go through).
#include "value_json.hpp"

#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "plum/ecs/components.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/reflection.hpp"

namespace plum::detail {
namespace {

struct Wire {
  flecs::entity to;
  std::string label;
};
struct Board {  // entities in every place a described value can have them
  flecs::entity owner;
  flecs::entity_t id{0};
  std::vector<Wire> wires;
  std::vector<flecs::entity> all;
  std::optional<Wire> spare;
};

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
  using Limits = std::numeric_limits<float>;
  for (const float value : {0.0F, 0.1F, -12.75F, 1.0F / 3.0F, 1234567.0F, 1e-7F, 1e9F, 1e15F, 1e20F, -2.5e25F, Limits::max(),
                            Limits::min(), Limits::denorm_min(), Limits::infinity(), -Limits::infinity()}) {
    EXPECT_EQ(parseJson<float>(world, numberJson(value)), value) << numberJson(value);
    // The same inside a component.
    const Transform2D transform{.position = {value, 1.0F}};
    const std::string json = valueToJson(world, world.component<Transform2D>(), &transform).value_or("");
    const std::optional<Transform2D> back = parseJson<Transform2D>(world, json);
    ASSERT_TRUE(back) << json;
    EXPECT_EQ(back->position, transform.position) << json;
  }
  const std::optional<float> nan = parseJson<float>(world, numberJson(Limits::quiet_NaN()));
  EXPECT_TRUE(nan && std::isnan(*nan));
  for (const double value : {0.1234567890123456, 123456789012345680000.0, 9007199254740993.0, 5e-324}) {
    double back = 0.0;
    const std::string json = valueToJson(world, flecs::F64, &value).value_or("");
    EXPECT_TRUE(valueFromJson(world, flecs::F64, &back, json)) << json;
    EXPECT_EQ(back, value) << json;
  }
}

TEST_F(ValueJsonTest, ListsAndOptionalsKeepTheirNumbers) {
  const std::vector<float> list{1e-20F, 1e20F, 3.0F};
  const std::optional<std::string> json = valueToJson(world, world.component<std::vector<float>>(), &list);
  EXPECT_EQ(json, "[1e-20, 1e+20, 3]");
  EXPECT_EQ(parseJson<std::vector<float>>(world, *json), list);
  const std::optional<float> none;
  EXPECT_EQ(valueToJson(world, world.component<std::optional<float>>(), &none), "[]");
}

TEST_F(ValueJsonTest, EveryCharacterComesBack) {
  for (int c = 1; c < 256; ++c) {
    const std::string text = std::string{"e"} + static_cast<char>(c) + "+1";
    const std::optional<std::string> json = valueToJson(world, world.component<std::string>(), &text);
    ASSERT_TRUE(json);
    EXPECT_EQ(parseJson<std::string>(world, *json), text) << c;
  }
}

TEST_F(ValueJsonTest, EscapesAreReadAsJsonDefinesThem) {
  const auto read = [this](std::string_view json) { return parseJson<std::string>(world, json); };
  EXPECT_EQ(read(R"("\u00e9\u20AC\ud83d\ude00")"), "\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80");
  EXPECT_EQ(read(R"("a\u0022b\u005cc\/d")"), "a\"b\\c/d");
  EXPECT_EQ(read(R"("\\u0041")"), R"(\u0041)");  // an escaped backslash, no escape after it
  // Half a surrogate pair is no character: U+FFFD, so that the text stays UTF-8.
  const std::string replaced = "\xEF\xBF\xBD";
  EXPECT_EQ(read(R"("a\ud800b")"), "a" + replaced + "b");
  EXPECT_EQ(read(R"("\udc00\ud83d\u0041")"), replaced + replaced + "A");
  EXPECT_FALSE(read(R"("\u00g1")"));
  EXPECT_FALSE(read(R"("open)"));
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

TEST_F(ValueJsonTest, EntitiesAreRedirectedWhereverTheyAre) {
  world.component<Wire>().member(&Wire::to, "to").member(&Wire::label, "label");
  reflectVector<Wire>(world);
  reflectOptional<Wire>(world);
  world.component<Board>()
      .member(&Board::owner, "owner")
      .member(&Board::id, "id")
      .member(&Board::wires, "wires")
      .member(&Board::all, "all")
      .member(&Board::spare, "spare");
  const flecs::entity from = world.entity("from");
  const flecs::entity to = world.entity("to");
  const flecs::entity other = world.entity("other");
  Board board{.owner = from, .id = from.id(), .wires = {{from, "from"}, {other, "x"}}, .all = {other, from}, .spare = Wire{from, "from"}};
  const auto redirect = [&](flecs::entity_t e) { return e == from.id() ? to.id() : e; };
  EXPECT_TRUE(redirectEntities(world, world.component<Board>(), &board, redirect));
  EXPECT_EQ(board.owner, to);
  EXPECT_EQ(board.id, from.id()) << "a bare id: flecs describes it as a number";
  EXPECT_EQ(board.wires[0].to, to);
  EXPECT_EQ(board.wires[0].label, "from") << "a text is no reference";
  EXPECT_EQ(board.wires[1].to, other);
  EXPECT_EQ(board.all, (std::vector<flecs::entity>{other, to}));
  EXPECT_EQ(board.spare->to, to);
  EXPECT_FALSE(redirectEntities(world, world.component<Board>(), &board, redirect)) << "nothing left to change";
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
