// SPDX-License-Identifier: MPL-2.0
// Internal: how the entities of an instance and of its template belong together, and the
// steps of templates.cpp that template_apply.cpp uses too.
#pragma once

#include <functional>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <flecs.h>

#include "value_json.hpp"

namespace plum::detail {

/// The template root holding `entity`, or an invalid entity.
[[nodiscard]] flecs::entity templateRootOf(flecs::entity entity);

/// The entities of the template (or of any subtree) `root`.
[[nodiscard]] std::unordered_set<flecs::entity_t> nodesOf(flecs::entity root);

/// The entities of one instance by the template entity each was made from.
using InstanceMap = std::unordered_map<flecs::entity_t, flecs::entity>;
/// Of the instance `instance` of `root`, whose entities are `nodes`.
[[nodiscard]] InstanceMap mapInstance(flecs::entity instance, flecs::entity root,
                                      const std::unordered_set<flecs::entity_t>& nodes);

/// Takes the snapshot of `root` that later changes are compared with, unless there is one.
void ensureSnapshot(const flecs::world& world, flecs::entity root);

/// Forgets recorded overrides: of one field, or of the whole component.
void dropOverrides(flecs::entity entity, flecs::entity_t component, std::string_view field = {});

/// redirectEntities(), and takes what became no entity out of the lists of entities that
/// `value` is or has as members.
bool redirectReferences(const flecs::world& world, const ValueLocation& value,
                        const std::function<flecs::entity_t(flecs::entity_t)>& redirect);

/// Pairs of an entity and its copy, parents first.
using Copies = std::vector<std::pair<flecs::entity, flecs::entity>>;
/// copyIntoTemplate(), with what each copy was made from.
flecs::entity copyIntoTemplate(flecs::entity source, flecs::entity parent, Copies& copies);
/// Whether a copy of `source` in the template `into` would put the template into itself.
[[nodiscard]] bool wouldNest(flecs::entity source, flecs::entity into);

}  // namespace plum::detail
