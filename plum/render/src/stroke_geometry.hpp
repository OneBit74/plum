// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <vector>

#include <glm/glm.hpp>

#include "draw_list.hpp"
#include "plum/render/path.hpp"
#include "plum/render/stroke.hpp"

namespace plum {

/// Corners that turn less are not beveled: 10 degrees, where a bevel cannot be seen.
inline constexpr float kBevelMinAngle = 0.1745F;

/// Appends the quads (4 vertices each, clip 0) that stroke `path` with `stroke` under
/// `transform`: one per quadratic piece, with the cuts that split joints between pieces,
/// the caps, joins, dashes, widths and colors (see CurveVertex), packed for `blending`.
void appendStrokeQuads(const Path& path, const Stroke& stroke, const glm::mat3& transform,
                       std::vector<CurveVertex>& out, ColorBlending blending = ColorBlending::Srgb);

}  // namespace plum
