// SPDX-License-Identifier: MPL-2.0
// Internal: from an entity of a template's instance back to what it was made from
// (templates.cpp, template_update.cpp, template_writer.cpp).
#pragma once

#include <flecs.h>

#include "plum/ecs/templates.hpp"

namespace plum::detail {

/// The entity of the template that `entity` was made from (InstanceOf); invalid without one.
[[nodiscard]] inline flecs::entity nodeOf(flecs::entity entity) {
  const InstanceOf* of = entity.try_get<InstanceOf>();
  if (of == nullptr || of->node == 0) {
    return {};
  }
  const flecs::entity node = entity.world().entity(of->node);
  return node.is_alive() ? node : flecs::entity{};
}

/// Whether `entity` is the root of an instance: made from a template's root, directly or
/// through the instance inside another template it was made from.
[[nodiscard]] inline bool isInstanceRoot(flecs::entity entity) {
  int guard = 0;
  for (flecs::entity node = nodeOf(entity); node.is_valid() && guard < 64; node = nodeOf(node), ++guard) {
    if (node.has<Template>()) {
      return true;
    }
  }
  return false;
}

}  // namespace plum::detail
