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

/// The parts of `instance` may have changed: the next updateBehaviors() checks the entities
/// with Behaviors in it and around it (their parts can be in it, "save.label").
void checkBehaviorsAround(flecs::entity instance);

/// Describes the components of templates and behaviors (templates_reflection.cpp).
void describeTemplates(const flecs::world& world);

}  // namespace plum::detail
