// SPDX-License-Identifier: MPL-2.0
#pragma once

// Snapping dragged items onto SnapPoints: the search PointerInteraction runs every drag
// update (see SnapPoint in interaction.hpp).
#include <optional>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/ecs/interaction.hpp"

namespace plum {
// Logs when a SnapAnchor is set naming an entity outside its item's subtree.
void warnAboutForeignSnapAnchors(const flecs::world& world);
}  // namespace plum

namespace plum::detail {

struct SnapChoice {
  flecs::entity point;
  glm::vec2 position{0.0F};  // the item's new Transform2D::position (its parent's space)
};

// The SnapPoint under `root` that `item`, dragged by `draggable` to `freePosition` (in its
// parent's space, whose world transform is `parentWorld`), snaps to, and where the item
// goes then; nullopt when none is in reach. Positions that break the Draggable's axis locks
// (relative to `startPosition`) or limits are left out.
[[nodiscard]] std::optional<SnapChoice> findSnap(flecs::entity root, flecs::entity item, const Draggable& draggable,
                                                 glm::vec2 freePosition, const glm::mat3& parentWorld,
                                                 glm::vec2 startPosition);

}  // namespace plum::detail
