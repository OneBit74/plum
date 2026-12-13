#pragma once

#include <cstdint>
#include <string>

#include <glm/glm.hpp>

#include "engine/assets/font_cache.hpp"
#include "engine/assets/image_cache.hpp"
#include "engine/render/box.hpp"
#include "engine/render/image.hpp"
#include "engine/render/text.hpp"

namespace engine {

/// Placement relative to the parent entity (flecs ChildOf), in pixels, y down.
/// Applied as scale, then rotation (radians, clockwise on screen), then translation.
struct Transform2D {
  glm::vec2 position{0.0F};
  float rotation{0.0F};
  glm::vec2 scale{1.0F};
};

/// Parent world transform * local transform; written by updateWorldTransforms().
struct WorldTransform2D {
  glm::mat3 matrix{1.0F};
};

/// Draw order across the whole scene; without it an entity draws at layer 0, z 0 and
/// ties keep scene order (parents before children, siblings in creation order).
struct DrawOrder {
  std::uint8_t layer{0};
  float z{0.0F};
};

/// A filled rectangle. `pivot` is the point of the box (as a fraction of its size) that
/// sits on the entity's origin: (0, 0) top-left, (0.5, 0.5) center, (1, 1) bottom-right.
/// Rotation and scale of the entity happen around that point.
struct BoxVisual {
  glm::vec2 size{0.0F};
  glm::vec4 color{1.0F};  // straight alpha
  glm::vec2 pivot{0.5F};
};

/// Center of the box in the entity's local space.
[[nodiscard]] inline glm::vec2 localCenter(const BoxVisual& box) {
  return (glm::vec2{0.5F} - box.pivot) * box.size;
}

/// An image stretched over a rectangle; `pivot` works as in BoxVisual.
/// Give either `path` (an asset path, loaded through the IImageCache registered with
/// registerImageAssets() whenever the component is set; a missing file shows the cache's
/// magenta/black placeholder) or `image` directly. The component
/// holds a share of the image, so destroying the entity (or replacing the component)
/// releases it. A zero `size` becomes the image's pixel size.
struct ImageVisual {
  std::string path{};
  ImageHandle image{};
  glm::vec2 size{0.0F};
  glm::vec4 tint{1.0F};                  // straight alpha, multiplied with the image
  glm::vec2 pivot{0.5F};
  glm::vec4 uv{0.0F, 0.0F, 1.0F, 1.0F};  // source region (left, top, right, bottom)
};

/// Center of the image in the entity's local space.
[[nodiscard]] inline glm::vec2 localCenter(const ImageVisual& image) {
  return (glm::vec2{0.5F} - image.pivot) * image.size;
}

/// Text whose pen starts on the baseline at the entity's origin.
/// The font: `fontPath` (loaded through the IFontCache registered with
/// registerFontAssets() whenever the component is set), else `font` given directly, else
/// the world's default font. The component holds a share of the font.
/// Horizontal text alignment. Start and End follow the paragraph's direction: Start is the
/// left edge for left-to-right text and the right edge for right-to-left text.
enum class TextAlign : std::uint8_t { Start, Left, Center, Right, End };

/// Where a line of `lineWidth` starts inside `boxWidth` (pixels) for `align`.
[[nodiscard]] inline float alignedLineStart(TextAlign align, bool rtl, float boxWidth, float lineWidth) {
  switch (align) {
    case TextAlign::Start:
      return rtl ? boxWidth - lineWidth : 0.0F;
    case TextAlign::End:
      return rtl ? 0.0F : boxWidth - lineWidth;
    case TextAlign::Left:
      return 0.0F;
    case TextAlign::Center:
      return (boxWidth - lineWidth) * 0.5F;
    case TextAlign::Right:
      return boxWidth - lineWidth;
  }
  return 0.0F;
}

struct TextVisual {
  std::string fontPath{};
  FontHandle font{};
  std::string text{};    // UTF-8
  float size{16.0F};     // pixels per em
  glm::vec4 color{1.0F};  // straight alpha
  std::string features{};  // OpenType features, e.g. "tnum" (see Text::features)
  /// Laid out (LayoutRect): each line aligned inside the rect; otherwise around the pen
  /// (Center centers on it, Right/End-in-LTR end at it).
  TextAlign align{TextAlign::Start};
  /// Laid out only: break lines to fit the rect's width (at spaces; overlong words split).
  /// Layout then sizes the text by its wrapped height; its minimum width is its widest word.
  bool wrap{false};
};

/// Tag: the entity and its whole subtree are not drawn.
struct Hidden {};

}  // namespace engine
