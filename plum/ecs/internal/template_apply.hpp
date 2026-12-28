// SPDX-License-Identifier: MPL-2.0
// Internal: the steps of applyChange() (templates.hpp), for the Inspector, whose undo takes
// them back one by one.
#pragma once

#include <functional>
#include <optional>
#include <string>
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

/// The value of `component`, as JSON, that a widget gave `entity` of an instance ("": a tag, or
/// one the widget keeps writing); nullopt when no widget gave it.
[[nodiscard]] std::optional<std::string> valueGivenByWidget(flecs::entity entity, flecs::entity component);
/// Whether `entity` of an instance has `component` only as a widget gave it: not a change of
/// the instance's.
[[nodiscard]] bool isAsGivenByWidget(flecs::entity entity, flecs::entity component);

/// What the widget of the component `widget` gave `entity`, and nobody changed since.
[[nodiscard]] std::vector<flecs::entity> givenBy(flecs::entity entity, flecs::entity widget);

/// Copies the entity an instance added into the template, in its place, and makes it the
/// instance's entity of that copy; returns the copy. The caller has checked applyProblem()
/// and syncs.
flecs::entity applyAddition(const TemplateChange& change);

/// Puts the template's entity where the instance has moved its own to: the same parent, before the
/// next sibling that has not moved. The caller has checked applyProblem() and syncs.
void applyMove(const TemplateChange& change);

/// Calls `apply` for each change, in an order in which one does not wait for a later one,
/// and again for those it returned false for while others succeed. Returns what is left.
std::vector<TemplateChange> applyInOrder(std::vector<TemplateChange> changes,
                                         const std::function<bool(const TemplateChange&)>& apply);

}  // namespace plum::detail
