// SPDX-License-Identifier: MPL-2.0
#pragma once

// What templates.cpp, templates_reflection.cpp and behaviors.cpp share about behaviors.

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <flecs.h>

#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/bindings.hpp"

namespace plum::detail {

// A behavior that ran on an entity, and what it added there (see behaviors.hpp).
struct AttachedBehavior {
  std::shared_ptr<const BehaviorDefinition> definition;
  std::vector<flecs::entity> parts;  // as it was given them
  std::vector<flecs::entity> made;   // topmost new entities, event handlers included
  std::vector<std::pair<flecs::entity, std::shared_ptr<Binding>>> bindings;
};
struct AttachedBehaviors {
  std::vector<AttachedBehavior> list;
};

/// All entities with Behaviors are checked in the next updateBehaviors(): their parts may
/// have changed.
void checkAllBehaviors(flecs::world& world);

/// Describes the components of templates and behaviors (templates_reflection.cpp).
void describeTemplates(flecs::world& world);

}  // namespace plum::detail
