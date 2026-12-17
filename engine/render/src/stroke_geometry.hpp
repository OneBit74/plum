#pragma once

#include <vector>

#include <glm/glm.hpp>

#include "engine/render/draw_list.hpp"
#include "engine/render/path.hpp"
#include "engine/render/stroke.hpp"

namespace engine {

/// Appends the quads (4 vertices each, clip 0) that stroke `path` with `stroke` under
/// `transform`: one per quadratic piece, with the cuts that split joints between pieces,
/// the caps, joins, dashes, widths and colors (see CurveVertex).
void appendStrokeQuads(const Path& path, const Stroke& stroke, const glm::mat3& transform,
                       std::vector<CurveVertex>& out);

}  // namespace engine
