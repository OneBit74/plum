// SPDX-License-Identifier: MPL-2.0
#pragma once

// The copier behind cloneSubtree (clone.hpp), shared with templates (templates.cpp), which
// copy a template's entities into instances with the same rules.

#include <functional>

#include <flecs.h>

namespace plum::detail {

struct SubtreeCopy {
  /// The copy is a flecs prefab (its children then are too): a template's root.
  bool prefab{false};
  /// Whether the copy's root takes the source's name (cloneSubtree: no, names are unique
  /// among siblings).
  bool nameRoot{false};
  /// A component the caller sets on every copy itself, not worth copying; 0: none.
  flecs::entity_t leaveOut{0};
  /// Which children of a copied entity are copied (besides the built-in rules: no event
  /// handlers, no parts their widget makes again); empty: all.
  std::function<bool(flecs::entity child)> includeChild;
  /// Called for each copy after its components, before its children are copied.
  std::function<void(flecs::entity source, flecs::entity made)> copied;
};

/// Copies `source` and its subtree as the last child of `parent` (see clone.hpp for what is
/// copied) and points references inside the subtree at the copies. No checks: the caller
/// makes sure both are alive and `parent` is not in `source`'s subtree.
flecs::entity copySubtree(flecs::entity source, flecs::entity parent, const SubtreeCopy& options);

/// Whether tools and copies treat ids of `component` as data: not flecs' own, not the
/// engine's bookkeeping or events, not a state tag (Hovered...; WidgetPart is data).
bool isCopiedComponent(flecs::entity component);

}  // namespace plum::detail
