// SPDX-License-Identifier: MPL-2.0
#pragma once

// Copying an entity with its subtree (the Inspector's Duplicate and Paste use it):
//
//   const flecs::entity copy = plum::cloneSubtree(card, panel);  // panel's last child
//
// What is copied: the components the application sets (described or not), with their
// values; engine-computed values (LayoutRect, a building block's Button) too, while the
// engine's bookkeeping (widgets' set-up state, bindings) and state tags (Hovered,
// Focused...) are left out, so widgets set themselves up again in the copy. Children are
// copied in order, except event handlers (observers are children of their entity; their
// functions cannot be copied) and the parts a widget or system makes for itself (it makes
// them again); parts of building blocks (a button's label) are copied. Entity references
// inside the subtree (StateFrom::source, Button::label...) point at the copies when the
// component is described (reflection.hpp); others keep pointing at the originals. The
// root of the copy gets no name (names are unique among siblings); its descendants keep
// theirs.

#include <flecs.h>

#include "plum/ecs/linked.hpp"

namespace plum {

/// Copies `source` and its subtree as the last child of `parent` (see above). Returns the
/// copy, or an invalid entity when `source` or `parent` is not alive or `parent` lies in
/// `source`'s subtree.
flecs::entity cloneSubtree(flecs::entity source, flecs::entity parent);

}  // namespace plum
