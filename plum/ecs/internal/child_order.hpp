// SPDX-License-Identifier: MPL-2.0
// Internal: the order of an entity's children, which flecs has no event for.
#pragma once

#include <cstdint>
#include <vector>

#include <flecs.h>

#include "plum/ecs/layout.hpp"

namespace plum::detail {

/// Puts the children of `parent` in `order`, which has all of them. Layout does not notice: for
/// what is laid out later anyway, or never (templates).
inline void orderChildren(flecs::entity parent, const std::vector<flecs::entity_t>& order) {
  if (!parent.has(flecs::OrderedChildren)) {
    parent.add(flecs::OrderedChildren);
  }
  const flecs::world world = parent.world().get_world();
  ecs_set_child_order(world.c_ptr(), parent.id(), order.data(), static_cast<std::int32_t>(order.size()));
}

/// The same, and has them laid out again.
inline void setChildOrder(flecs::entity parent, const std::vector<flecs::entity_t>& order) {
  orderChildren(parent, order);
  markLayoutDirty(parent);
}

}  // namespace plum::detail
