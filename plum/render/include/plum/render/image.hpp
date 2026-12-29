// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>

#include <optional>

#include <glm/glm.hpp>

#include "plum/render/clip_rect.hpp"

namespace plum {

/// An image uploaded with IRenderer::addImage. Ids of removed images stay invalid (they
/// carry a generation), even after their slot is reused.
enum class ImageId : std::uint32_t {};

/// The id of no image: drawn, it is nothing. An empty ImageHandle has it, and one whose image is
/// still loading. (ImageId{} is an image, a renderer's first.)
inline constexpr ImageId kNoImage{0xFFFFFFFF};

/// How the part of an image between its `slices` fills its place along one axis.
enum class ImageRepeat : std::uint8_t {
  Stretch,  // one copy, as long as the place
  Repeat,   // copies in their own size, from the middle outwards; the outer two are cut off
  Round,    // a whole number of copies, a little shorter or longer than their own size
};

/// More copies along an axis than this are not drawn, one stretched copy is: patterns of a few pixels
/// over a whole window belong into a larger image. The middle of nine slices stretches along both
/// axes when it takes more than kMaxRepeatedTiles.
inline constexpr int kMaxRepeatsPerAxis = 512;
inline constexpr int kMaxRepeatedTiles = 4096;

/// A textured rectangle in window pixels (origin top-left, y down). Placement works like
/// Box; the texture is stretched over the rectangle unless it repeats.
struct Image {
  ImageId image{};
  glm::vec2 center{0.0F};
  glm::vec2 size{0.0F};
  float rotation{0.0F};             // radians around the center, clockwise on screen
  glm::vec4 uv{0.0F, 0.0F, 1.0F, 1.0F};  // source region: (left, top, right, bottom) in [0, 1]
  /// Nine-slice: borders of the source region (left, top, right, bottom, in the units of
  /// `sourceSize`) that keep their size and stay at their sides while the middle stretches,
  /// so frames and buttons of any size keep their corners. Borders with no room for them
  /// shrink, all by the same factor. Zero: the whole image stretches.
  glm::vec4 slices{0.0F};
  /// The size of the whole image in the units of `slices`; zero: its pixels. An image with
  /// an "@2x" file has its logical size here (ImageHandle::size()).
  glm::vec2 sourceSize{0.0F};
  /// Whether edges and middle repeat instead of stretching, across and down. The corners never do. Without
  /// `slices` the whole source region repeats. A quad per copy.
  ImageRepeat repeatX{ImageRepeat::Stretch};
  ImageRepeat repeatY{ImageRepeat::Stretch};
  glm::vec4 tint{1.0F};             // straight RGBA multiplied with the image
  std::uint8_t layer{0};
  float z{0.0F};
  /// Groups draws between layer and z: within a layer, everything with a lower stack draws
  /// before anything with a higher one, whatever their z (stacking contexts, see the ECS).
  std::uint16_t stack{0};
  glm::mat3 transform{1.0F};        // applied after center/size/rotation (see affine2d.hpp)
  std::optional<ClipRect> clip{};  // window pixels drawn into; none draws everywhere
  /// A clip registered this frame (IRenderer::addClip): the draw is also cut to it and
  /// its parents (rounded, rotated, nested clips). kNoClipId: `clip` alone.
  ClipId clipId{kNoClipId};
};

}  // namespace plum
