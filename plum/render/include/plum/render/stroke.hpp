// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "plum/render/clip_rect.hpp"
#include "plum/render/path.hpp"

namespace plum {

/// How open ends of a stroke (and the ends of dashes) look: cut off at the end point,
/// a half circle, or a half square reaching half the width past the end.
enum class LineCap : std::uint8_t { Butt, Round, Square };
/// How corners of a stroke look (where segments of a Path meet at an angle).
enum class LineJoin : std::uint8_t { Miter, Round, Bevel };

/// A color at `offset` along a subpath (0: its start, 1: its end). Between stops colors
/// mix linearly (straight alpha); before the first and after the last they stay.
struct ColorStop {
  float offset{};
  glm::vec4 color{1.0F};
};

/// A stroke width at `offset` along a subpath, like ColorStop.
struct WidthStop {
  float offset{};
  float width{1.0F};
};

/// How a Path's outline is drawn: a band of `width` centered on the curves, antialiased.
/// Each pixel is covered once, so half transparent strokes stay even where pieces meet;
/// where a path crosses itself, the parts do blend over each other.
struct Stroke {
  float width{1.0F};       // in path units (before the transform)
  glm::vec4 color{1.0F};   // straight RGBA; ignored when `colors` has stops
  LineCap cap{LineCap::Butt};
  LineJoin join{LineJoin::Miter};
  /// Miter joins longer than miterLimit x width / 2 from the corner are beveled (as in SVG).
  float miterLimit{4.0F};
  /// Dash pattern: lengths along the path of dash, gap, dash, gap (at most four values; an
  /// odd count repeats once, as in SVG). Empty: solid. Dash ends take `cap`, so a zero
  /// dash length with round caps draws dots.
  std::vector<float> dashes{};
  /// Shifts the pattern along the path (animate it for marching ants).
  float dashOffset{0.0F};
  /// Colors along each subpath (gradients); empty: `color` throughout.
  std::vector<ColorStop> colors{};
  /// Widths along each subpath (tapering); empty: `width` throughout.
  std::vector<WidthStop> widths{};
};

/// The color of `stops` at `offset` (straight RGBA); `fallback` when there are no stops.
[[nodiscard]] glm::vec4 colorAt(const std::vector<ColorStop>& stops, float offset, glm::vec4 fallback);
/// The width of `stops` at `offset`; `fallback` when there are no stops.
[[nodiscard]] float widthAt(const std::vector<WidthStop>& stops, float offset, float fallback);

/// The largest width the stroke has anywhere: its stops', or `width` without stops.
[[nodiscard]] float widestWidth(const Stroke& stroke);

/// Whether `point` (path units) is on what drawPath draws of `path`: inside it when `fill`
/// (nonzero winding; open subpaths are closed with a line), or on `stroke` (when not null) with
/// its widths, joins and caps. The gaps between dashes count as the stroke. A stroke is hit at
/// least within `grabWidth` window pixels across, so that a pointer can take thin ones;
/// `transform` (path units to window pixels) is what those pixels are measured with.
/// Paths whose bounds the point is not near cost nothing to speak of; nothing is allocated
/// unless the point is near one of the segments.
[[nodiscard]] bool hitsPath(const Path& path, bool fill, const Stroke* stroke, glm::vec2 point,
                            float grabWidth = 0.0F, const glm::mat3& transform = glm::mat3{1.0F});

/// A Path drawn with IRenderer::drawPath: its inside filled (nonzero winding; open
/// subpaths are closed with a line) and/or its outline stroked. The stroke draws over the
/// fill. `path` is read during the call only.
struct PathDraw {
  const Path* path{nullptr};
  std::optional<glm::vec4> fill{};   // straight RGBA
  std::optional<Stroke> stroke{};
  glm::mat3 transform{1.0F};         // path units to window pixels (see affine2d.hpp)
  std::uint8_t layer{0};
  float z{0.0F};
  std::uint16_t stack{0};            // see Box::stack
  std::optional<ClipRect> clip{};
  ClipId clipId{kNoClipId};
};

}  // namespace plum
