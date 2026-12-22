// SPDX-License-Identifier: MPL-2.0
#include <flecs.h>
#include <gtest/gtest.h>

#include "plum/ecs/components.hpp"

// Checks that flecs and glm are wired up and the components work as ECS data.
TEST(EcsSmokeTest, EntityStoresTransform2D) {
  flecs::world world;

  const flecs::entity entity =
      world.entity().set<plum::Transform2D>({.position = glm::vec2{10.0F, 20.0F}});

  const auto& transform = entity.get<plum::Transform2D>();  // flecs v4: returns a reference
  EXPECT_FLOAT_EQ(transform.position.x, 10.0F);
  EXPECT_FLOAT_EQ(transform.position.y, 20.0F);
  EXPECT_FLOAT_EQ(transform.scale.x, 1.0F);
}
