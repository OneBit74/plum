// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal: which focusable entity lies in a direction (FocusManager::moveFocus).

#include <cstddef>
#include <optional>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/ecs/focus.hpp"
#include "plum/platform/window.hpp"

namespace plum::detail {

/// Focusable entities under `entity` in scene order, the order submitDrawables() draws them
/// in; Hidden subtrees left out.
void collectFocusable(flecs::entity entity, std::vector<flecs::entity>& out);

/// Whether Tab stops at a focusable entity while the focus is on `focused` (maybe nothing): it is
/// not OutOfTabOrder, and in nothing that HoldsTabStops, except where the focus is in there.
[[nodiscard]] bool isTabStop(flecs::entity entity, flecs::entity focused);

/// The area an entity takes in its own coordinates (top-left x, y, width, height): its laid-out
/// rect, else its box or image; nullopt without any.
[[nodiscard]] std::optional<glm::vec4> focusArea(flecs::entity entity);

/// The first control under `top` that Tab stops at and that is not scrolled out of view, else
/// the first at all.
[[nodiscard]] flecs::entity firstVisibleFocusable(flecs::entity top);

/// Which row of a list has or holds the focus, and which of the row's focusable entities (itself
/// included, in scene order) has it.
struct FocusInRow {
  flecs::entity row;
  std::size_t place{0};
};
/// The focus in the children of `container`, or the one requestFocus() is about to put there;
/// nullopt when it is elsewhere, or about to be.
[[nodiscard]] std::optional<FocusInRow> focusInRows(flecs::entity container);
/// Asks for the focus for the entity at `place` in `row`, its last one when it has fewer.
/// Returns it; invalid: nothing in the row takes the focus.
flecs::entity requestFocusInRow(flecs::entity row, std::size_t place);

/// What the user could type after a click at `at` (window pixels): the kind of the text field that
/// takes the focus by it.
[[nodiscard]] TextInputKind textInputAt(flecs::entity root, glm::vec2 at);

struct FocusStep {
  flecs::entity target;  // what to focus; invalid: nothing in that direction
  bool scrolled{false};  // instead a scroll container around the focus went on that way
};

/// The control next to `from` in `direction`, looked for in `top` in ever larger parts: the
/// scroll containers around `from`, the windows around it, all of `top`. A container without
/// one scrolls instead while it can.
[[nodiscard]] FocusStep stepFocus(flecs::entity top, flecs::entity from, FocusDirection direction);

}  // namespace plum::detail
