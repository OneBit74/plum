// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <optional>

#include <glm/glm.hpp>

namespace plum {

/// An axis-aligned rectangle in window pixels (origin top-left, y down). Drawing with one
/// keeps pixels outside it untouched. The shaders cut against it per pixel (antialiased at
/// fractional edges), so clips do not break batches.
struct ClipRect {
  glm::vec2 min{0.0F};
  glm::vec2 max{0.0F};

  [[nodiscard]] bool empty() const { return max.x <= min.x || max.y <= min.y; }
  friend bool operator==(const ClipRect&, const ClipRect&) = default;
};

/// A rectangle in a container's own coordinates: possibly rotated or scaled with its
/// container and with rounded corners. `toLocal` maps window pixels to coordinates
/// centered on the rectangle; `radii` are fitted already (top-left, top-right,
/// bottom-right, bottom-left, see fitCornerRadii()).
struct ClipShape {
  glm::mat3 toLocal{1.0F};
  glm::vec2 halfSize{0.0F};
  glm::vec4 radii{0.0F};

  friend bool operator==(const ClipShape&, const ClipShape&) = default;
};

/// A clip registered for the current frame with IRenderer::addClip(); kNoClipId: none.
enum class ClipId : std::uint32_t {};
inline constexpr ClipId kNoClipId{0};

/// A clip region: what is drawn in it keeps only the pixels inside `rect` (window pixels),
/// inside `shape` if there is one (it should lie within `rect`), and inside the parent
/// clip, and so on up the chain. Nested containers make chains; every level is exact.
struct Clip {
  ClipRect rect;
  std::optional<ClipShape> shape{};
  ClipId parent{kNoClipId};

  friend bool operator==(const Clip&, const Clip&) = default;
};

/// A scissor in physical framebuffer pixels: x, y, width, height.
struct PhysicalScissor {
  std::uint16_t x{};
  std::uint16_t y{};
  std::uint16_t width{};
  std::uint16_t height{};

  friend bool operator==(const PhysicalScissor&, const PhysicalScissor&) = default;
};

/// The physical-pixel scissor covering a logical clip at `contentScale` (pixels it touches
/// partly are included), cut to the framebuffer; nullopt when nothing is left.
[[nodiscard]] inline std::optional<PhysicalScissor> physicalScissor(const ClipRect& clip,
                                                                   float contentScale,
                                                                   glm::vec2 framebuffer) {
  const glm::vec2 lo = glm::clamp(glm::floor(clip.min * contentScale), glm::vec2{0.0F}, framebuffer);
  const glm::vec2 hi = glm::clamp(glm::ceil(clip.max * contentScale), lo, framebuffer);
  if (hi.x <= lo.x || hi.y <= lo.y) {
    return std::nullopt;
  }
  return PhysicalScissor{static_cast<std::uint16_t>(lo.x), static_cast<std::uint16_t>(lo.y),
                         static_cast<std::uint16_t>(hi.x - lo.x), static_cast<std::uint16_t>(hi.y - lo.y)};
}

/// The part both rectangles cover (empty if they do not overlap).
[[nodiscard]] inline ClipRect intersect(const ClipRect& a, const ClipRect& b) {
  return {glm::max(a.min, b.min), glm::min(a.max, b.max)};
}

}  // namespace plum
