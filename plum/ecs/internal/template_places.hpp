// SPDX-License-Identifier: MPL-2.0
// Internal: what an instance (or a variant) put elsewhere than its template has it (templates.cpp).
// Also used by plum/dev.
#pragma once

#include <vector>

#include <flecs.h>

namespace plum::detail {

/// Whether it is recorded that `entity`, one of an instance, keeps its parent and its place among
/// its siblings against the template: in TemplateOverrides, as the field "place" of ChildOf.
[[nodiscard]] bool ownsPlace(flecs::entity entity);
void recordPlace(flecs::entity entity);
void forgetPlace(flecs::entity entity);
/// After somebody moved `entity`: records that, unless it is where the template has it.
void notePlace(flecs::entity entity);
/// The entities of `instance`, made from the template `root`, that stand elsewhere than there or
/// are recorded so, in the order of its tree. Of siblings in another order these are the fewest
/// that, put back, bring all into the template's. `copies` gets those made from an entity of
/// the template that the instance has already (cloned, or from another instance).
[[nodiscard]] std::vector<flecs::entity> placedParts(flecs::entity instance, flecs::entity root,
                                                     std::vector<flecs::entity>* copies = nullptr);
/// The instance that `entity`, which comes from its template, cannot leave; invalid for entities
/// that come from none, and for the root of an instance.
[[nodiscard]] flecs::entity instanceHolding(flecs::entity entity);
/// Whether a part of the instance `holding` can be in `parent`: that is inside of it, and not in
/// another instance of the same template in there, whose parts it could not be told from.
[[nodiscard]] bool canHoldPartsOf(flecs::entity parent, flecs::entity holding);
/// Puts `entity` into `parent`, before its child `next` (none: at the end). Its name goes when
/// another child has it. Not into its own subtree: the caller checks.
void putInto(flecs::entity entity, flecs::entity parent, flecs::entity next = {});

}  // namespace plum::detail
