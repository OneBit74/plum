// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <optional>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "plum/render/clip_rect.hpp"
#include "plum/render/draw_list.hpp"

namespace plum {

/// What must be drawn again so the frame shows `current` where it showed `previous`.
struct Damage {
  bool full{false};             // everything (or so much that one full redraw is cheaper)
  std::vector<ClipRect> rects;  // else: these areas (logical pixels, disjoint); none = nothing changed
};

/// Compares two frames' quads (DrawList::footprints(), in drawing order). A quad that is in
/// one frame but not the other (moved, changed, added, removed) damages its bounds, unless
/// an unchanged opaque quad drawn after it covers them (a change behind a window that did
/// not move shows nowhere). Damaged rectangles, grown by `margin` (filtering and
/// antialiasing reach), are merged where they overlap or touch, or where one rectangle
/// around two adds little area, down to at most `maxRects` disjoint ones; `full` when
/// they cover more than `fullFraction` of the viewport.
[[nodiscard]] Damage computeDamage(std::span<const QuadFootprint> previous, std::span<const QuadFootprint> current,
                                   glm::vec2 viewport, float margin = 1.0F, float fullFraction = 0.6F,
                                   std::size_t maxRects = 8);

}  // namespace plum
