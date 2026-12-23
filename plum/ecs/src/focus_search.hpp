// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal: which focusable entity lies in a direction (FocusManager::moveFocus).

#include <optional>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/ecs/focus.hpp"

namespace plum::detail {

/// Focusable entities under `entity` in scene order, the order submitDrawables() draws them
/// in; Hidden subtrees left out.
void collectFocusable(flecs::entity entity, std::vector<flecs::entity>& out);

/// The area an entity takes in its own coordinates (top-left x, y, width, height): its laid-out
/// rect, else its box or image; nullopt without any.
[[nodiscard]] std::optional<glm::vec4> focusArea(flecs::entity entity);

/// The first control under `top` that Tab stops at and that is not scrolled out of view, else
/// the first at all.
[[nodiscard]] flecs::entity firstVisibleFocusable(flecs::entity top);

struct FocusStep {
  flecs::entity target;  // what to focus; invalid: nothing in that direction
  bool scrolled{false};  // instead a scroll container around the focus went on that way
};

/// The control next to `from` in `direction`, looked for in `top` in ever larger parts: the
/// scroll containers around `from`, the windows around it, all of `top`. A container without
/// one scrolls instead while it can.
[[nodiscard]] FocusStep stepFocus(flecs::entity top, flecs::entity from, FocusDirection direction);

}  // namespace plum::detail
