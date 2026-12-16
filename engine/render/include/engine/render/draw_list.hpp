#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "engine/render/box.hpp"
#include "engine/render/clip_rect.hpp"
#include "engine/render/image.hpp"
#include "engine/text/text_layout.hpp"

namespace engine {

/// Beyond this, a coordinate counts as unclipped (the clip rect of quads without a clip).
inline constexpr float kNoClip = 1.0e6F;

/// Clip data every vertex carries (TexCoord3, TexCoord4, TexCoord5 in all three layouts):
/// the shaders cut against the window-pixel rect and, if there is one, the clip shape.
struct VertexClip {
  /// The vertex in the clip shape's coordinates (xy, interpolated) and the shape's half
  /// size (zw); zw < 0: no shape.
  glm::vec4 local{0.0F, 0.0F, -1.0F, -1.0F};
  glm::vec4 rect{-kNoClip, -kNoClip, kNoClip, kNoClip};  // min x, min y, max x, max y
  glm::vec4 radii{0.0F};                                  // the shape's corner radii
};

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
  VertexClip clip{};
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
  VertexClip clip{};
};

/// Matches the bgfx image layout: Position, TexCoord0 and Color0 (premultiplied tint).
struct ImageVertex {
  float x{};
  float y{};
  float u{};
  float v{};
  std::uint32_t abgr{};
  VertexClip clip{};
};

enum class QuadKind : std::uint8_t { Box, Glyph, Image };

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
};

/// What a quad leaves on screen, for comparing frames (partial redraws, see damage.hpp).
struct QuadFootprint {
  std::uint64_t hash{};  // of everything that decides its pixels: vertices, material, image, clip, layer, stack
  ClipRect bounds{};     // window pixels (logical) it may touch, within its clip
  /// Where it is fully opaque (an unrotated opaque box without blur: its inside, away from
  /// rounded corners and the antialiased edge): what is drawn before it cannot show there.
  std::optional<ClipRect> opaque{};
};

/// Collects boxes and glyphs for a frame and orders them for drawing. Pure CPU code, no
/// bgfx, so the ordering and batching rules are unit-testable.
class DrawList {
 public:
  /// 4 vertices per quad must stay addressable by 16-bit indices.
  static constexpr std::uint32_t kMaxQuadsPerBatch = 65536 / 4;

  void addBox(const Box& box);
  /// `material` identifies the image's texture; images with the same one batch together.
  void addImage(const Image& image, MaterialId material);
  /// All glyphs share one layer, z and material (the font's), so they stay together.
  /// `transform` maps the laid-out quads to the window (see affine2d.hpp).
  void addGlyphs(std::span<const GlyphQuad> glyphs, const glm::vec4& color, std::uint8_t layer,
                 float z, MaterialId material, const glm::mat3& transform = glm::mat3{1.0F},
                 std::optional<ClipRect> clip = std::nullopt, std::uint16_t stack = 0,
                 std::optional<ClipShape> clipShape = std::nullopt);
  void clear();

  /// Stable sort by (layer, stack, z, material), so submission order decides ties and
  /// blending stays predictable. Batches break on kind, layer or material change.
  void build();

  [[nodiscard]] std::span<const BoxVertex> boxVertices() const { return boxVertices_; }
  [[nodiscard]] std::span<const GlyphVertex> glyphVertices() const { return glyphVertices_; }
  [[nodiscard]] std::span<const ImageVertex> imageVertices() const { return imageVertices_; }
  [[nodiscard]] std::span<const DrawBatch> batches() const { return batches_; }
  /// One per quad, in drawing order (after build()).
  [[nodiscard]] std::span<const QuadFootprint> footprints() const { return footprints_; }

 private:
  struct Item {
    std::uint8_t layer;
    std::uint16_t stack;
    float z;
    MaterialId material;
    QuadKind kind;
    std::uint32_t quad;  // index into the pending vertices of its kind
    std::optional<ClipRect> clip;
    std::uint64_t clipHash{};         // of clip and clip shape (see QuadFootprint::hash)
    std::uint32_t image{};            // ImageId of an image quad (its pixels can change under the same uv)
    std::optional<ClipRect> opaque{};  // see QuadFootprint
  };

  std::vector<QuadFootprint> footprints_;
  std::vector<Item> items_;
  std::vector<BoxVertex> pendingBoxes_;
  std::vector<GlyphVertex> pendingGlyphs_;
  std::vector<ImageVertex> pendingImages_;
  std::vector<BoxVertex> boxVertices_;
  std::vector<GlyphVertex> glyphVertices_;
  std::vector<ImageVertex> imageVertices_;
  std::vector<DrawBatch> batches_;
};

/// Converts straight RGBA in [0, 1] to premultiplied, packed for the vertex abgr fields.
[[nodiscard]] std::uint32_t packPremultiplied(const glm::vec4& color);

}  // namespace engine
