// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#include "plum/render/box.hpp"
#include "plum/render/clip_rect.hpp"
#include "plum/render/color_blending.hpp"
#include "plum/render/image.hpp"
#include "plum/render/material.hpp"
#include "plum/render/path_chain.hpp"
#include "plum/render/stroke.hpp"
#include "plum/text/text_layout.hpp"

namespace plum {

/// The clip table the shaders read (one row of kClipTexels RGBA32F texels per clip, row 0
/// = no clip): rect (min, max; window pixels, already cut to the parents' rects); the
/// window-to-shape map's first row and the parent's row; its second row and 1 if there is
/// a shape; the shape's half size; its corner radii.
inline constexpr std::uint32_t kClipTexels = 5;
/// Levels of a chain the shaders follow; deeper chains are cut (see IRenderer::addClip).
inline constexpr int kMaxClipDepth = 8;

/// Matches the bgfx box layout: Position, TexCoord0 (2 floats), TexCoord1 and TexCoord2
/// (4 floats), Color0 and Color1 (4 normalized bytes). The quad is one pixel larger than
/// the box on every side, for antialiasing (plus 1.5 x blur for blurred boxes); the shader
/// draws the shape from `local`.
struct BoxVertex {
  float x{};
  float y{};
  glm::vec2 local{};      // position relative to the box center, in box units (TexCoord0)
  glm::vec4 radii{};      // fitted corner radii (TexCoord1)
  glm::vec4 shape{};      // half width, half height, border width, blur (TexCoord2)
  std::uint32_t abgr{};   // fill, premultiplied; bytes in memory are R, G, B, A
  std::uint32_t borderAbgr{};  // border, premultiplied
  /// Row in the clip table (TexCoord3), 0: none. With linear blending -1 - row for a gradient:
  /// its colors are packed as for Srgb, and the fragment shader converts what lies between them.
  float clip{};
};

/// Matches the bgfx glyph layout. The per-glyph values are the same at all four corners.
struct GlyphVertex {
  float x{};
  float y{};
  float emX{};          // em-space sample position (TexCoord0)
  float emY{};
  glm::vec4 banding{};  // band scale and offset (TexCoord1)
  glm::vec4 glyph{};    // band location x, y and band max x, y as floats (TexCoord2)
  std::uint32_t abgr{};
  float darkening{};  // see stemDarkening() (TexCoord3 x); 0 for path fills
  float clip{};       // row in the clip table (TexCoord3 y), 0: none
};

/// Matches the bgfx image layout: Position, TexCoord0 and Color0 (premultiplied tint).
struct ImageVertex {
  float x{};
  float y{};
  float u{};
  float v{};
  std::uint32_t abgr{};
  float clip{};  // row in the clip table (TexCoord3), 0: none
};

/// Matches the bgfx curve layout (stroke pieces, see stroke.hpp): Position, TexCoord0..2
/// and 4..7, Normal, Tangent, Color0, Color1, TexCoord3. All values but the position and
/// `local` are the same at the four corners. Lengths are in path units; cut lines and
/// limits are half planes "keep where dot(local, xy) <= z", with w the kind (0: none, 1: a
/// hard split between pieces at a joint, 2: antialiased).
struct CurveVertex {
  float x{};
  float y{};
  glm::vec2 local{};       // position relative to the piece's p0, in path units (TexCoord0)
  glm::vec4 curve{};       // p1 and p2 relative to p0 (TexCoord1)
  /// Half width at p0 and p2; z: end shapes (start + 2 x end; 0: round, 1: squared off,
  /// measured from the end's tangent line); w: dash cap (0 butt, 1 round, 2 square).
  glm::vec4 widths{};
  glm::vec4 startCut{};    // TexCoord4
  glm::vec4 endCut{};      // TexCoord5
  glm::vec4 startLimit{};  // TexCoord6: bevels and miter limits (w: 0 none, 2 antialiased)
  glm::vec4 endLimit{};    // TexCoord7
  /// Dash position at p0 (arc length + dash offset), speed at p0 and p2, piece length
  /// (Normal): arc length along the piece is the cubic Hermite through these.
  glm::vec4 arc{};
  glm::vec4 dashes{};      // dash, gap, dash, gap (Tangent); all 0: solid
  /// Premultiplied colors at p0 (Color0) and p2 (Color1). With linear blending two different
  /// ones are packed as for Srgb (a gradient, as in BoxVertex).
  std::uint32_t startAbgr{};
  std::uint32_t endAbgr{};
  float clip{};               // row in the clip table (TexCoord3), 0: none
};

/// Matches the bgfx layout of elements with a material: Position, TexCoord0 to TexCoord2,
/// TexCoord4 to TexCoord7 (the parameters), Normal, Color0, TexCoord3. All values but the
/// position and `local` are the same at the four corners, so elements with different ones share
/// a batch. The quad is one pixel larger than the element on every side.
struct MaterialVertex {
  float x{};
  float y{};
  glm::vec2 local{};    // position relative to the element's center (TexCoord0)
  glm::vec4 radii{};    // fitted corner radii (TexCoord1)
  glm::vec4 shape{};    // half width, half height, time (TexCoord2)
  std::array<glm::vec4, kMaterialParameters> parameters{};
  glm::vec4 image{};    // where the image is in its texture: left, top, right, bottom (Normal)
  std::uint32_t abgr{};  // straight alpha, sRGB values: the shader's `color`
  float clip{};         // row in the clip table (TexCoord3), 0: none
};

enum class QuadKind : std::uint8_t { Box,
                                     Glyph,
                                     Image,
                                     Curve,
                                     Material };

/// The texture (or solid color) quads are drawn with; quads with the same one batch together.
/// Not a program's own material (MaterialHandle).
using MaterialId = std::uint16_t;
inline constexpr MaterialId kSolidColorMaterial = 0;

/// A run of quads of one kind that shares one layer and one material. firstQuad indexes
/// the vertex array of that kind (4 vertices per quad). Clips are per vertex, so quads with
/// different clips share a batch.
struct DrawBatch {
  QuadKind kind{};
  std::uint8_t layer{};
  MaterialId material{};
  std::uint32_t firstQuad{};
  std::uint32_t quadCount{};
  ClipRect bounds{};  // window pixels its quads may touch (union of their footprints)
  MaterialHandle shader{};  // QuadKind::Material: what draws it (`material` is the image's texture)
};

/// How often the pixels behind an image id changed since the image was added (a UI drawn into
/// a texture; anything else that replaces an image's pixels counts up here too). Ids that are
/// not in it never changed.
using ContentVersions = std::unordered_map<ImageId, std::uint64_t>;

/// What a quad leaves on screen, for comparing frames (partial redraws, see damage.hpp).
struct QuadFootprint {
  /// Of everything that decides its pixels: vertices, material, image and its content version,
  /// clip, layer, stack.
  std::uint64_t hash{};
  ClipRect bounds{};     // window pixels (logical) it may touch, within its clip
  /// Where it is fully opaque (an unrotated opaque box without blur: its inside, away from
  /// rounded corners and the antialiased edge): what is drawn before it cannot show there.
  std::optional<ClipRect> opaque{};
};

/// A column or row of an image drawn in several quads: its place from the image's center, and which
/// part of the source region (0..1) it shows.
struct ImageSpan {
  float from{};
  float to{};
  float sourceFrom{};
  float sourceTo{};
};

/// The pixels of an image and of the screen, for edges that show no seam where copies of it meet.
struct ImagePixels {
  glm::vec2 size{0.0F};  // of the whole image; zero: Image::sourceSize
  float scale{1.0F};     // the screen's pixels per window pixel (logical)
};

/// Collects boxes and glyphs for a frame and orders them for drawing. Pure CPU code, no
/// bgfx, so the ordering and batching rules are unit-testable.
class DrawList {
 public:
  /// 4 vertices per quad must stay addressable by 16-bit indices.
  static constexpr std::uint32_t kMaxQuadsPerBatch = 65536 / 4;

  /// `blending`: what the vertices' colors are packed for.
  explicit DrawList(ColorBlending blending) : blending_(blending) {}
  DrawList() = default;

  void addBox(const Box& box);
  /// `material` identifies the image's texture; images with the same one batch together.
  /// The image's uv in [0, 1] map into `uvRect` (left, top, right, bottom) of that texture.
  /// Up to nine quads with `slices`, which need `sourceSize` here; one per copy where it repeats,
  /// which needs it too.
  void addImage(const Image& image, MaterialId material, glm::vec4 uvRect = {0.0F, 0.0F, 1.0F, 1.0F},
                const ImagePixels& pixels = {});
  /// All glyphs share one layer, z and material (the font's), so they stay together.
  /// `transform` maps the laid-out quads to the window (see affine2d.hpp).
  void addGlyphs(std::span<const GlyphQuad> glyphs, const glm::vec4& color, std::uint8_t layer,
                 float z, MaterialId material, const glm::mat3& transform = glm::mat3{1.0F},
                 std::optional<ClipRect> clip = std::nullopt, std::uint16_t stack = 0,
                 ClipId clipId = kNoClipId);
  /// Strokes `draw.path` with `draw.stroke` (nothing without either): one quad per
  /// quadratic piece of the flattened path (see stroke.hpp). Ignores `draw.fill` (fills are
  /// glyphs: PathFills, added with addGlyphs).
  void addStroke(const PathDraw& draw);
  /// An image bent along a path: `quads` (imageStripQuads) drawn with `draw`'s placement
  /// and tint; their uv in [0, 1] map into `uvRect` (left, top, right, bottom) of the
  /// texture `material` names.
  void addImageStrip(std::span<const StripQuad> quads, const PathImage& draw, glm::vec4 uvRect, MaterialId material);
  /// `texture` identifies the image's texture (kSolidColorMaterial: no image) and `uvRect` the
  /// image's place in it. Sorted as boxes are, so parents, children and siblings of both kinds
  /// keep the order they were added in.
  void addMaterial(const MaterialBox& box, MaterialId texture = kSolidColorMaterial,
                   glm::vec4 uvRect = {0.0F, 0.0F, 1.0F, 1.0F});
  /// Registers a clip until clear(); equal clips share an id (see IRenderer::addClip).
  ClipId addClip(const Clip& clip);
  void clear();

  /// Stable sort by (layer, stack, z, material), so submission order decides ties and
  /// blending stays predictable. Batches break on kind, layer or material change. `versions`
  /// go into the footprints of quads with an image, so that new pixels under the same quad are seen.
  void build(const ContentVersions& versions = {});

  [[nodiscard]] std::span<const BoxVertex> boxVertices() const { return boxVertices_; }
  [[nodiscard]] std::span<const GlyphVertex> glyphVertices() const { return glyphVertices_; }
  [[nodiscard]] std::span<const ImageVertex> imageVertices() const { return imageVertices_; }
  [[nodiscard]] std::span<const CurveVertex> curveVertices() const { return curveVertices_; }
  [[nodiscard]] std::span<const MaterialVertex> materialVertices() const { return materialVertices_; }
  [[nodiscard]] std::span<const DrawBatch> batches() const { return batches_; }
  /// One per quad, in drawing order (after build()).
  [[nodiscard]] std::span<const QuadFootprint> footprints() const { return footprints_; }
  /// The clip table for the shaders: kClipTexels texels per clip, row 0 = no clip.
  [[nodiscard]] std::span<const glm::vec4> clipTexels() const { return clipTexels_; }
  /// Window pixels a clip can leave visible (its rect cut to its parents'), if it clips.
  [[nodiscard]] std::optional<ClipRect> clipBounds(ClipId clip) const;

 private:
  struct Item {
    std::uint8_t layer;
    std::uint16_t stack;
    float z;
    MaterialId material;
    QuadKind kind;
    std::uint32_t quad;  // index into the pending vertices of its kind
    ClipId clip;
    ImageId image{};                  // of an image quad (its pixels can change under the same uv)
    std::optional<ClipRect> opaque{};  // see QuadFootprint
  };

  // What a quad with a material draws with, besides its vertices.
  struct MaterialUse {
    MaterialHandle shader;
    MaterialId texture;
    std::optional<ImageId> image;
  };

  // A registered clip: what the CPU needs besides its texels.
  struct ClipInfo {
    Clip clip;
    ClipRect bounds;          // rect cut to the parents' bounds
    std::uint64_t hash{};     // of its rect, shape and parents: what it does to pixels
    bool exact{true};         // no shape in the chain: bounds is exactly what it keeps
  };
  // The clip a draw ends up in: its own rect (if any) inside `parent`.
  ClipId clipFor(const std::optional<ClipRect>& rect, ClipId parent);
  // The copies of an image that repeats along at least one axis.
  template <typename AddQuad>
  void addTiles(const Image& image, const ImagePixels& pixels, const AddQuad& add);
  // Writes the vertex clip index of the quad just appended; false if it lies outside.
  template <typename Vertex>
  bool placeInClip(std::vector<Vertex>& vertices, ClipId clip);

  ColorBlending blending_{ColorBlending::Srgb};
  std::vector<ClipInfo> clips_{ClipInfo{}};  // row 0: no clip
  std::vector<glm::vec4> clipTexels_ = std::vector<glm::vec4>(kClipTexels, glm::vec4{0.0F});
  std::unordered_map<std::uint64_t, ClipId> clipIds_;  // by content, for equal clips
  ClipId lastClip_{kNoClipId};
  ClipRect lastClipRect_{};
  ClipId lastClipParent_{kNoClipId};
  std::vector<QuadFootprint> footprints_;
  std::vector<Item> items_;
  std::vector<BoxVertex> pendingBoxes_;
  std::vector<GlyphVertex> pendingGlyphs_;
  std::vector<ImageVertex> pendingImages_;
  std::vector<CurveVertex> pendingCurves_;
  std::vector<MaterialVertex> pendingMaterials_;
  std::vector<MaterialUse> materialUses_;   // by pending quad
  std::array<std::vector<ImageSpan>, 2> spanScratch_;    // one tiled image's columns and rows
  std::vector<glm::vec2> pointScratch_;                  // and the corners of a row of its tiles
  std::vector<CurveVertex> strokeScratch_;  // one stroke's quads before clipping
  std::vector<BoxVertex> boxVertices_;
  std::vector<GlyphVertex> glyphVertices_;
  std::vector<ImageVertex> imageVertices_;
  std::vector<CurveVertex> curveVertices_;
  std::vector<MaterialVertex> materialVertices_;
  std::vector<DrawBatch> batches_;
};

/// Converts straight RGBA in [0, 1] to premultiplied, packed for the vertex abgr fields. For
/// linear blending the light is multiplied by alpha and kept as sRGB values, so that dark
/// colors keep their steps in 8 bits (opaque colors: the same bytes either way).
[[nodiscard]] std::uint32_t packPremultiplied(const glm::vec4& color, ColorBlending blending = ColorBlending::Srgb);

}  // namespace plum
