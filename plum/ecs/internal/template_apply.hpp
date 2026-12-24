// SPDX-License-Identifier: MPL-2.0
// Internal: the steps of applyChange() (templates.hpp), for the Inspector, whose undo takes
// them back one by one.
#pragma once

#include <functional>
#include <vector>

#include <flecs.h>

#include "plum/ecs/templates.hpp"

namespace plum::detail {

/// The instance (or variant) that differs from its template by `change`; invalid when the
/// entity is in none (any more).
[[nodiscard]] flecs::entity changedInstance(const TemplateChange& change);

/// syncTemplates() without the instance `apart`: a change that comes from it is there
/// already, and when it is taken back the instance keeps it.
bool syncTemplatesExcept(const flecs::world& world, flecs::entity apart);

/// Copies the entity an instance added into the template, in its place, and makes it the
/// instance's entity of that copy; returns the copy. The caller has checked applyProblem()
/// and syncs.
flecs::entity applyAddition(const TemplateChange& change);

/// Calls `apply` for each change, in an order in which one does not wait for a later one,
/// and again for those it returned false for while others succeed. Returns what is left.
std::vector<TemplateChange> applyInOrder(std::vector<TemplateChange> changes,
                                         const std::function<bool(const TemplateChange&)>& apply);

}  // namespace plum::detail
