// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/assets/font_cache.hpp"
#include "plum/assets/image_cache.hpp"
#include "plum/render/box.hpp"
#include "plum/render/image.hpp"
#include "plum/render/path.hpp"
#include "plum/render/path_chain.hpp"
#include "plum/render/stroke.hpp"
#include "plum/render/text.hpp"
#include "plum/ecs/theme.hpp"

namespace plum {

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

/// Draw order across the whole scene; without it an entity draws at layer 0, z 0. Ties
/// go by kind of visual first (boxes and strokes, then text, path fills, images; the
/// renderer batches by material) and only then by scene order (parents before children,
/// siblings in creation order).
struct DrawOrder {
  std::uint8_t layer{0};
  float z{0.0F};
};

/// An outline `width` pixels wide, inside the entity's LayoutRect (or `size` from the
/// origin when not laid out). For borders of buttons, fields, panels, and the focus ring.
/// Its corners follow the entity's BoxVisual::cornerRadii unless `cornerRadii` is given.
struct BorderVisual {
  glm::vec2 size{0.0F};  // used when the entity has no LayoutRect; top-left at the origin
  float width{1.0F};
  glm::vec4 color{1.0F};  // straight alpha
  std::optional<CornerRadii> cornerRadii{};
};

/// A linear gradient from `from` to `to` (left to right, or top to bottom when
/// `vertical`), filling the entity's LayoutRect (or `size` from the origin when not laid
/// out). Drawn after the BoxVisual, before the border. Its corners follow the entity's
/// BoxVisual::cornerRadii unless `cornerRadii` is given.
struct GradientVisual {
  glm::vec4 from{1.0F};
  glm::vec4 to{0.0F, 0.0F, 0.0F, 1.0F};
  bool vertical{false};
  glm::vec2 size{0.0F};
  std::optional<CornerRadii> cornerRadii{};
};

/// Colors for an Interactive entity's BoxVisual by its state; the scene draws the first
/// that applies: dragging (BeingDragged), drop target (DropHovered), pressed, hovered,
/// otherwise `normal` (BoxVisual::color is ignored). fromBase() derives a set from one color.
struct InteractiveColors {
  glm::vec4 normal{1.0F};
  glm::vec4 hovered{1.0F};
  glm::vec4 pressed{1.0F};
  glm::vec4 dropTarget{1.0F};
  glm::vec4 dragging{1.0F};

  /// Hover lightens, press darkens, a drop target takes an accent tint, and a dragged item
  /// becomes a little see-through (so what it is dropped on shows).
  [[nodiscard]] static InteractiveColors fromBase(glm::vec4 base,
                                                  glm::vec4 accent = {0.36F, 0.42F, 0.95F, 1.0F}) {
    const glm::vec3 rgb{base};
    return {.normal = base,
            .hovered = {glm::mix(rgb, glm::vec3{1.0F}, 0.35F), base.a},
            .pressed = {rgb * 0.7F, base.a},
            .dropTarget = {glm::mix(rgb, glm::vec3{accent}, 0.6F), base.a},
            .dragging = {glm::mix(rgb, glm::vec3{1.0F}, 0.2F), base.a * 0.75F}};
  }
};

/// A filled rectangle. `pivot` is the point of the box (as a fraction of its size) that
/// sits on the entity's origin: (0, 0) top-left, (0.5, 0.5) center, (1, 1) bottom-right.
/// Rotation and scale of the entity happen around that point. `cornerRadii` rounds the
/// corners (top-left, top-right, bottom-right, bottom-left; glm::vec4{r} for all four;
/// too large radii shrink to fit; Themed::radius replaces it with a theme radius); picking
/// leaves the cut-off corners out.
struct BoxVisual {
  glm::vec2 size{0.0F};
  glm::vec4 color{1.0F};  // straight alpha
  glm::vec2 pivot{0.5F};
  CornerRadii cornerRadii{0.0F};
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
/// releases it. A zero `size` becomes the image's size in logical pixels: that of the file, half
/// that of an "@2x" one (see IImageCache::load()).
struct ImageVisual {
  std::string path{};
  ImageHandle image{};
  glm::vec2 size{0.0F};
  glm::vec4 tint{1.0F};                  // straight alpha, multiplied with the image
  glm::vec2 pivot{0.5F};
  glm::vec4 uv{0.0F, 0.0F, 1.0F, 1.0F};  // source region (left, top, right, bottom)
  /// Nine-slice: the borders (left, top, right, bottom) of the source region, in the image's
  /// logical pixels, that keep their size while the middle stretches (see Image::slices).
  glm::vec4 slices{0.0F};
  /// Edges and middle repeat instead of stretching, across and down (see Image::repeatX); without
  /// `slices` the whole image does.
  ImageRepeat repeatX{ImageRepeat::Stretch};
  ImageRepeat repeatY{ImageRepeat::Stretch};
  /// Rounds the image's own corners as BoxVisual::cornerRadii does a box's (radii of half its size or more
  /// make a square one a circle). It does not follow a BoxVisual or Themed::radius; an entity without a
  /// box has its image's corners for picking, border, shadow and children it clips.
  CornerRadii cornerRadii{0.0F};
};

/// Center of the image in the entity's local space.
[[nodiscard]] inline glm::vec2 localCenter(const ImageVisual& image) {
  return (glm::vec2{0.5F} - image.pivot) * image.size;
}

/// A shader of the program's draws the inside of the entity's box instead of one color
/// (guide, "Materials"). The box is the entity's BoxVisual, which comes along: its size, corners
/// and color (with InteractiveColors and Themed) are the shader's; laid out, the LayoutRect
/// counts as usual. Border, shadow and gradient are drawn as without a material, and so are
/// clips and draw order. Experimental (guide, "What stays compatible").
struct MaterialVisual {
  /// The name of a shader given to registerMaterials(): its file's, "wave". One that is not
  /// there shows a magenta and black checkerboard and is reported once; empty: a plain box.
  std::string material{};
  /// What the values mean is up to the shader, which reads them under the same names.
  glm::vec4 p0{0.0F};
  glm::vec4 p1{0.0F};
  glm::vec4 p2{0.0F};
  glm::vec4 p3{0.0F};
  /// An image for the shader (elementImage()), by path or handle as in ImageVisual.
  std::string imagePath{};
  ImageHandle image{};
};

/// Horizontal text alignment. Start and End follow the paragraph's direction (TextDirection,
/// the same for all lines it wraps to): Start is the left edge for left-to-right text and the
/// right edge for right-to-left text.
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

/// A part of a TextVisual that looks different: the bytes [begin, end) of its text. Where parts
/// overlap, the last one that sets something counts. What lies past the text is left out.
struct TextSpan {
  std::uint32_t begin{};
  std::uint32_t end{};
  std::optional<glm::vec4> color{};  // straight alpha; unset: the text's
  std::optional<ThemeColor> role{};  // the theme's color, instead of `color`
  bool underline{false};             // in the part's color
  std::string fontPath{};            // loaded like TextVisual::fontPath; empty: `font`
  FontHandle font{};                 // empty: the text's; characters it lacks come from the text's
  std::string url{};                 // not empty: the part is a link (links.hpp)
};

/// Text whose pen starts on the baseline at the entity's origin.
/// The font: `fontPath` (loaded through the IFontCache registered with
/// registerFontAssets() whenever the component is set), else `font` given directly, else
/// the world's default font. The component holds a share of the font.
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
  /// Of every paragraph. Auto: that of its first letter with one. Set it where the text cannot
  /// tell: a number, a Latin name in a right-to-left UI, a sentence that starts with a word of the
  /// other direction.
  TextDirection direction{TextDirection::Auto};
  /// Laid out only: break lines to fit the rect's width (at spaces; overlong words split).
  /// Layout then sizes the text by its wrapped height; its minimum width is its widest word.
  bool wrap{false};
  /// Parts in other colors or fonts, or underlined; the text wraps as one paragraph with them.
  /// Changing `text` leaves them where they are: set both.
  std::vector<TextSpan> spans{};
};

/// A Path (render/path.hpp: lines, Beziers, B-splines, circles) drawn in the entity's own
/// coordinates (from its origin: a laid-out entity's top-left corner), its inside filled
/// and/or its outline stroked (see PathDraw; the stroke draws over the fill). Drawn after
/// the entity's box and image, before its text. On an Interactive entity without a
/// LayoutRect, box or image it takes the pointer where it is drawn (see Interactive). Layout
/// gives it the room from the origin to the far end of its control points, plus half the
/// stroke. Replace the component (set) to change the path.
struct PathVisual {
  Path path{};
  std::optional<glm::vec4> fill{};   // straight RGBA
  std::optional<Stroke> stroke{};
};

/// An image bent along the entity's PathVisual path (a rope, a road; see
/// IRenderer::drawPathImage), drawn over the PathVisual. The image: `imagePath` (loaded
/// through the IImageCache of registerImageAssets() whenever the component is set) or
/// `image` given directly; the component holds a share of it.
struct PathImageVisual {
  std::string imagePath{};
  ImageHandle image{};
  float width{8.0F};    // across the path
  /// Path length one copy covers; 0 keeps the image's aspect ratio, negative stretches
  /// one copy over each subpath.
  float repeat{0.0F};
  float offset{0.0F};   // scrolls the image along the path
  glm::vec4 tint{1.0F};  // straight alpha, multiplied with the image
};

/// Images placed along the entity's PathVisual path (placeAlongPath): links of a chain
/// (`along.chord`), beads, arrows. `image` sits at every item, `alternate` (when given) at
/// every odd one (chain links seen edge-on), each `size` large and turned along the path.
/// Animate `along.offset` to move them. Paths and handles resolve like PathImageVisual's.
struct ChainVisual {
  std::string imagePath{};
  ImageHandle image{};
  std::string alternatePath{};
  ImageHandle alternate{};
  glm::vec2 size{8.0F};
  AlongPath along{};
  glm::vec4 tint{1.0F};  // straight alpha
};

/// Keeps the entity's PathVisual running through other entities (wire ends, handles,
/// sockets): every frame, after world transforms and snap attachments (see
/// updatePathsThrough()), the origins of `points` are taken into this entity's own
/// coordinates, and when one of them differs from the last frame, `build` makes the new
/// PathVisual from them. So the path follows its points however they move: dragged,
/// snapped, set by code, animated, or carried by a moved ancestor; an unchanged frame costs
/// a comparison. While a point is deleted (or has no transform), the entity has no
/// PathVisual; `build` always gets one position per point, in order. When `build` reads
/// something else that changed (a style, an animated offset), clear `last` to rebuild.
struct PathThrough {
  std::vector<flecs::entity> points{};
  std::function<PathVisual(std::span<const glm::vec2>)> build{};
  std::vector<glm::vec2> last{};  // the positions of the last build (written by the engine)
};

/// A soft shadow under the entity's box: a blurred copy of its LayoutRect (else BoxVisual)
/// with the same corners, moved by `offset`, grown by `spread` on every side, drawn before
/// the box. Not hit by the pointer. Unset `color`: the theme's Shadow color.
struct ShadowVisual {
  glm::vec2 offset{0.0F, 4.0F};
  float blur{16.0F};   // blur radius in pixels, as in CSS box-shadow
  float spread{0.0F};  // pixels added on every side (negative shrinks)
  std::optional<glm::vec4> color{};
};

/// Debugging aid: a whole image atlas page (see RenderStats::imagePages) drawn as a square
/// of `size` pixels with its top-left corner at the entity's origin, through
/// IRenderer::debugDrawAtlasPage. Only the translation of the entity's world transform
/// applies (no rotation or scale), it draws at z 1 of its layer, and it is not clipped.
struct AtlasPageVisual {
  std::uint32_t page{0};
  float size{512.0F};
};

/// A window-like group (a panel, a card, a dialog): the entity and everything inside it
/// draw as one unit relative to other stacking contexts on the same layer, all in front of
/// or all behind another context's content, ordered by `order` (higher in front). Inside,
/// z orders things as usual; the entities' own DrawOrder layers are replaced by the
/// outermost context's layer. Its hit area (as of an Interactive entity)
/// blocks the pointer: what lies behind cannot be hovered, pressed, dropped on or
/// wheel-scrolled through it. With `raiseOnPress`, pressing anything inside brings it to
/// the front of its siblings (see bringToFront()).
///
/// Contexts nest: a context inside a context (a sub-window in a workspace panel) draws in
/// front of its parent's own content, among its sibling contexts (same parent context) by
/// `order`, and moves, raises and clips with its parent; a press raises every context
/// around it. A Modal is never nested: it always orders among the outermost contexts.
/// Setting the component with order 0 puts it in front of its existing siblings (new
/// windows open on top); set an order to place it yourself (with set(), so the change is
/// seen; equal orders: the older entity is behind).
struct StackingContext {
  std::uint16_t order{0};
  bool raiseOnPress{true};
  /// Outermost windows are shifted back inside the viewport when they grow or were moved
  /// past its edge (in UiSystem::update; not while being dragged, and not when a
  /// LayoutContainer places them).
  bool keepInView{true};
};

/// Tag: the entity and its whole subtree are not drawn.
struct Hidden {};

/// Tag on the entities a widget or building block made for itself: a button's label, a
/// slider's knob, a dropdown's popup and its rows, a tree's rows, scrollbar tracks... Tools
/// (the Inspector's entity tree) hide them unless asked. The application's own entities,
/// also those it puts into a widget (tab pages, window contents), never have it.
struct WidgetPart {};
/// Trait on a component's entity: entities with that component get their WidgetPart
/// children from the engine, which makes them again when they are missing (widgets such as
/// Checkbox or TreeView, ScrollContainer's scrollbar tracks). Copies (cloneSubtree) leave
/// such parts out. Parts of building blocks (makeButton's label) are made once and copied.
struct MakesParts {};

/// On a button made by makeButton() (widgets.hpp): its text entity (invalid for a button
/// without text).
struct Button {
  flecs::entity label{};
};

/// Clips what is below the entity (its children and their subtrees, not its own visuals)
/// to its rectangle, like CSS `overflow: hidden`: its LayoutRect when it is laid out, else
/// `size` from its origin. Rounded by its corner radii (Themed::radius or
/// BoxVisual::cornerRadii) and exact when rotated, as scroll containers clip. Picking
/// follows the same clip.
struct ClipsChildren {
  glm::vec2 size{0.0F};
};

}  // namespace plum
