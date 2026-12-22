// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "plum/render/clip_rect.hpp"
#include "plum/render/image.hpp"
#include "plum/render/path.hpp"

namespace plum {

/// How placeAlongPath spaces things along a path.
struct AlongPath {
  float spacing{10.0F};  // distance along the path between consecutive items
  /// Distance of the item with index 0 from each subpath's start; animate it to move the
  /// items along (they wrap: an item leaving the end comes back at the start).
  float offset{0.0F};
  /// Closed subpaths: spacing adjusted so a whole number of items goes around evenly.
  bool fitClosed{true};
  /// Each item spans from its distance to the next one's (`spacing` along the path) and
  /// sits on the chord between those two points, turned along it: links that touch,
  /// like a chain. Otherwise items sit on the path, turned along its tangent (beads,
  /// arrows, ties of a track).
  bool chord{false};
};

/// One item placed along a path.
struct PathPlacement {
  glm::vec2 position{0.0F};
  glm::vec2 direction{1.0F, 0.0F};  // unit; along the tangent or the chord
  float rotation{0.0F};             // radians of `direction` (clockwise on screen, like Box::rotation)
  float distance{0.0F};             // along the subpath where the item starts
  std::uint32_t subpath{0};
  /// Counts from the item at `offset` (negative before it); stays with an item while
  /// `offset` animates, so alternating looks (every other chain link) move with it.
  std::int32_t index{0};
};

/// Places items along every subpath of `path` (path units). Items whose span would leave
/// an open subpath are left out.
[[nodiscard]] std::vector<PathPlacement> placeAlongPath(const Path& path, const AlongPath& along);

/// An image bent along a path (a rope, a road, a track): the image's x axis runs along
/// the path, its y axis across it (its top on the left of the direction of travel, so a
/// path going right shows it upright). Drawn with IRenderer::drawPathImage.
struct PathImage {
  const Path* path{nullptr};  // read during the call only
  ImageId image{};
  float width{8.0F};          // across the path, in path units
  /// Path length one copy of the image covers before it repeats; 0 keeps the image's
  /// aspect ratio at `width`; negative stretches one copy over each subpath.
  float repeat{0.0F};
  float offset{0.0F};         // shifts the image along the path (animate it to scroll)
  glm::vec4 tint{1.0F};       // straight RGBA multiplied with the image
  glm::mat3 transform{1.0F};  // path units to window pixels
  std::uint8_t layer{0};
  float z{0.0F};
  std::uint16_t stack{0};
  std::optional<ClipRect> clip{};
  ClipId clipId{kNoClipId};
};

/// One quad of a bent image: corners in path units (start-top, end-top, end-bottom,
/// start-bottom) and their image coordinates in [0, 1].
struct StripQuad {
  std::array<glm::vec2, 4> corners{};
  std::array<glm::vec2, 4> uv{};
};

/// The quads that bend an image `width` wide along `path`, one copy every `repeat` units
/// (negative: one per subpath) shifted by `offset`. Quads are at most `step` long and split
/// where a copy ends, so each holds one stretch of one copy; corners get mitered edges
/// (the strip stays closed). The inside of curves tighter than width / 2 folds over.
[[nodiscard]] std::vector<StripQuad> imageStripQuads(const Path& path, float width, float repeat, float offset,
                                                     float step = 8.0F);

}  // namespace plum
