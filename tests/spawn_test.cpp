// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <string>

#include <flecs.h>

#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"

namespace {

using namespace plum;

struct Name {
  std::string text;
};
struct Marker {};

// Records the order components arrive in, through an OnSet observer.
struct Order {
  std::string seen;
};

struct Labelled : Bundle {
  Name name{"bundle"};
  Marker marker{};
};
struct Outer : Bundle {
  Labelled inner{};
  Transform2D transform{.position = {3, 4}};
};

TEST(SpawnTest, MakesAChildWithTheComponents) {
  flecs::world world;
  const flecs::entity parent = world.entity();
  const flecs::entity e = spawn(parent, Name{"a"}, Transform2D{.position = {1, 2}});
  EXPECT_TRUE(e.has(flecs::ChildOf, parent));
  EXPECT_EQ(e.get<Name>().text, "a");
  EXPECT_EQ(e.get<Transform2D>().position, glm::vec2(1, 2));
}

TEST(SpawnTest, EmptyTypesAreAddedAsTags) {
  flecs::world world;
  const flecs::entity e = spawn(world.entity(), Marker{}, Floating{});
  EXPECT_TRUE(e.has<Marker>());
  EXPECT_TRUE(e.has<Floating>());
}

TEST(SpawnTest, BundlesPutTheirMembersAndNest) {
  flecs::world world;
  const flecs::entity e = spawn(world.entity(), Outer{});
  EXPECT_EQ(e.get<Name>().text, "bundle");
  EXPECT_TRUE(e.has<Marker>());
  EXPECT_EQ(e.get<Transform2D>().position, glm::vec2(3, 4));
  // A bundle given as an lvalue is copied from, not moved from.
  const Labelled kept{.name = {"kept"}};
  compose(world.entity(), kept);
  EXPECT_EQ(kept.name.text, "kept");
}

TEST(SpawnTest, ComposeAddsToAnExistingEntityInArgumentOrder) {
  flecs::world world;
  world.set<Order>({});
  world.observer<Name>().event(flecs::OnSet).each([](flecs::iter& it, std::size_t, Name& name) {
    it.world().ensure<Order>().seen += name.text;
  });
  world.observer<Transform2D>().event(flecs::OnSet).each([](flecs::iter& it, std::size_t, Transform2D&) {
    it.world().ensure<Order>().seen += "T";
  });
  const flecs::entity e = world.entity();
  EXPECT_EQ(compose(e, Name{"x"}, Transform2D{}, Labelled{}), e);
  EXPECT_EQ(world.get<Order>().seen, "xTbundle");
  EXPECT_EQ(e.get<Name>().text, "bundle");  // a later value replaces an earlier one
}

TEST(SpawnTest, StandardBundles) {
  flecs::world world;
  const flecs::entity box = spawn(world.entity(), surface(ThemeColor::Field, ThemeRadius::Control));
  EXPECT_TRUE(box.has<BoxVisual>());
  EXPECT_EQ(box.get<Themed>().box, ThemeColor::Field);
  EXPECT_EQ(box.get<Themed>().radius, ThemeRadius::Control);
  const flecs::entity placed = spawn(world.entity(), floatingAt({5, 6}));
  EXPECT_TRUE(placed.has<Floating>());
  EXPECT_EQ(placed.get<Transform2D>().position, glm::vec2(5, 6));
  const LayoutContainer row = spawn(world.entity(), rowLayout(12)).get<LayoutContainer>();
  EXPECT_EQ(row.direction, LayoutDirection::Row);
  EXPECT_EQ(row.align, LayoutAlign::Center);
  EXPECT_EQ(row.gap, 12.0F);
}

}  // namespace
