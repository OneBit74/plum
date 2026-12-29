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

#include "template_places.hpp"
#include "template_versions.hpp"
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

/// The components of `entity` (no pairs) that `predicate` holds for.
template <class F>
[[nodiscard]] std::vector<flecs::entity> componentsWhere(flecs::entity entity, const F& predicate) {
  std::vector<flecs::entity> components;
  entity.each([&](flecs::id id) {
    if (!id.is_pair() && predicate(id.entity())) {
      components.push_back(id.entity());
    }
  });
  return components;
}
/// Those whose values can refer to entities.
[[nodiscard]] std::vector<flecs::entity> editableComponents(flecs::entity entity);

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
/// copyIntoTemplate(), with what each copy was made from. `include`: which children are copied
/// (none: all).
flecs::entity copyIntoTemplate(flecs::entity source, flecs::entity parent, Copies& copies,
                               const std::function<bool(flecs::entity)>& include = {});
/// Whether a copy of `source` in the template `into` would put the template into itself.
[[nodiscard]] bool wouldNest(flecs::entity source, flecs::entity into);

// --- Versions of templates in groups (template_groups.cpp) ---

/// Where a template made now goes: templateScope(), or the group files are being read into.
[[nodiscard]] flecs::entity scopeForNew(const flecs::world& world);
/// Whether entities can be made and used at once: not inside an event handler, where a new
/// one has no components yet.
[[nodiscard]] bool canMake(const flecs::world& world);
/// The version of `templ` that instances in the scene are made from.
[[nodiscard]] flecs::entity shownVersion(flecs::entity templ);
/// The version of `templ` outside groups; `templ` when there is none.
[[nodiscard]] flecs::entity regularVersion(flecs::entity templ);
/// The versions in groups of a template that is in none.
[[nodiscard]] std::vector<flecs::entity> versionsInGroups(flecs::entity templ);
/// Applies the groups that are enabled now; whether anything changed. Nearly free when no
/// group, theme or template changed.
bool showGroupTemplates(const flecs::world& world);
/// Whether `instance`, of the version `from`, is to follow what is shown: not a version that
/// is a variant of the regular template of its own name, and not below ExactTemplate.
[[nodiscard]] bool followsShownVersion(flecs::entity instance, flecs::entity from);

struct ShownVersion {
  flecs::entity shown;
  std::vector<flecs::entity> others;  // the other versions
};
/// Makes the instances of the `others` instances of `shown` (templates.cpp); with `below`
/// only those there, with `templatesOnly` not those in the scene.
bool switchInstances(const flecs::world& world, const std::vector<ShownVersion>& versions, flecs::entity below = {},
                     bool templatesOnly = false);
/// Of the templates of which a group's version is shown.
[[nodiscard]] std::vector<ShownVersion> versionsShown(const flecs::world& world);
/// Until the same call with false, groups are not applied (showGroupTemplates()). False when
/// that holds already.
bool holdGroups(const flecs::world& world, bool hold);
/// Makes the instances in `templ`, which was read from a file, those of what is shown.
void showVersionsIn(flecs::entity templ);
/// What was set aside and remembered for the instance `from` now is for `to`, which takes its
/// place, as `target` does for the entities in it.
void moveParked(flecs::entity from, flecs::entity to, const std::function<flecs::entity(flecs::entity)>& target);
/// The entities of the version `to` that are ones of `from` (template_update.cpp).
[[nodiscard]] std::unordered_map<flecs::entity_t, flecs::entity> pairVersions(flecs::entity from, flecs::entity to);

}  // namespace plum::detail
