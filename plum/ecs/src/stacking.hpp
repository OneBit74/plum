// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <unordered_map>

#include <flecs.h>

#include "plum/ecs/components.hpp"
#include "plum/ecs/scene.hpp"

namespace plum::detail {

// The stacking context a scene traversal is inside (the outermost one it entered).
struct StackScope {
  bool active{false};
  std::uint8_t layer{};
  std::uint16_t stack{};
  float zBoost{0.0F};  // added to z inside a dragged subtree (it draws above its siblings)
};

// Every stacking context's place in the renderer's `stack` order: the tree of contexts
// (a context's parent is the nearest context above it; a Modal has none) flattened in
// pre-order, siblings sorted by StackingContext::order (then entity id). So a nested
// context draws in front of its parent's own content and behind the parent's next
// sibling. Rebuilt on demand after a change (see markStackingChanged).
struct StackRank {
  std::uint16_t rank{};  // 1-based; 0 = outside any context
  bool root{true};       // no parent context: it takes its own layer
};
struct StackRanks {
  bool dirty{true};
  std::unordered_map<flecs::entity_t, StackRank> ranks;
};

// The nearest StackingContext strictly above `entity` (none for a Modal: modals are roots).
[[nodiscard]] flecs::entity parentContext(flecs::entity entity);
// The context's rank (rebuilding the ranks if something changed).
[[nodiscard]] StackRank stackRank(flecs::entity context);
// Contexts, their orders or the tree changed: ranks are rebuilt when next needed.
void markStackingChanged(const flecs::world& world);
// Puts `context` in front of its sibling contexts (same parent context) only.
void raiseAmongSiblings(flecs::entity context);

// Inside its window, a dragged subtree draws above everything else (scrollbars too).
inline constexpr float kDraggedZBoost = 2000.0F;

// The scope below `entity`: entering its stacking context if it has one (a nested one keeps
// the outer layer and takes its own stack rank).
[[nodiscard]] StackScope enterScope(flecs::entity entity, StackScope scope);
// The entity's effective order inside `scope`.
[[nodiscard]] EffectiveDrawOrder orderIn(flecs::entity entity, StackScope scope);

}  // namespace plum::detail
