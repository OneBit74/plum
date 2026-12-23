// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <optional>
#include <span>

#include <bgfx/bgfx.h>

#include "plum/render/draw_list.hpp"
#include "plum/render/image_data.hpp"
#include "plum/text/slug_font_data.hpp"

namespace plum {

// Premultiplied alpha: out = src + dst * (1 - src.a). No depth: order comes from sorting.
inline constexpr std::uint64_t kPremultipliedBlendState =
    BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A |
    BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_INV_SRC_ALPHA);

// Written over what is there.
inline constexpr std::uint64_t kReplaceState = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A;

/// A font's curve and band textures. They have spare rows (capacity), so a font that grows
/// only uploads its new rows; `curveRows`/`bandRows` say how many rows hold data.
struct FontTextures {
  bgfx::TextureHandle curves = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle bands = BGFX_INVALID_HANDLE;
  std::uint32_t curveRows{};
  std::uint32_t bandRows{};
  std::uint32_t curveCapacity{};
  std::uint32_t bandCapacity{};
};

/// A clip table on the GPU (DrawList::clipTexels()): RGBA32F, kClipTexels x capacity.
struct ClipTable {
  bgfx::TextureHandle texture = BGFX_INVALID_HANDLE;
  std::uint32_t capacity{};
};

/// Shader programs, vertex layouts and draw submission for box, glyph, image, curve and material quads. Shared
/// by the renderer and the GPU tests. bgfx must be initialized for the object's lifetime.
class QuadPipelines {
 public:
  QuadPipelines();  // throws std::runtime_error if a program cannot be created
  ~QuadPipelines();
  QuadPipelines(const QuadPipelines&) = delete;
  QuadPipelines& operator=(const QuadPipelines&) = delete;

  /// Throws std::runtime_error if the GPU lacks RGBA16F or RG16UI 2D textures, or the font
  /// needs more rows than the GPU's largest texture. `uploadedBytes` (optional) receives
  /// the amount of texel data sent.
  [[nodiscard]] FontTextures createFontTextures(const SlugFontData& font,
                                                std::uint32_t* uploadedBytes = nullptr) const;
  /// Brings textures made for an earlier state of `font` up to date. A font only appends
  /// (texels never move), so this uploads the rows from the last partly filled one on.
  /// When the font outgrew the capacity, the textures are recreated (twice the rows) and
  /// the old ones are returned: destroy them after the frame (queued work may use them).
  [[nodiscard]] std::optional<FontTextures> updateFontTextures(FontTextures& textures,
                                                               const SlugFontData& font,
                                                               std::uint32_t* uploadedBytes = nullptr) const;
  static void destroy(const FontTextures& textures);

  /// RGBA8 texture with the image's mip chain, linear filtering, clamped edges; sampled as
  /// light if the image was made for linear blending.
  [[nodiscard]] static bgfx::TextureHandle createImageTexture(const ImageData& image);

  /// What the vertices of later submits are packed for (DrawList's blending). Linear needs a
  /// view whose target is in an sRGB format; its programs are created on first use.
  void useBlending(ColorBlending blending);

  /// Submit one batch of quads into `view`. Return false if transient buffer space ran out.
  /// Uploads the clip table (DrawList::clipTexels()) that every later submit reads; until
  /// the first call it holds only row 0 (no clip). The texture grows as needed.
  void updateClips(std::span<const glm::vec4> texels);
  /// Several draw lists in one frame (one per window) each need their own table: bgfx
  /// applies texture updates before the frame's draws, so one table would hold only the
  /// last list's clips. `updateClips(table, ...)` fills `table`; `useClips(&table)` makes
  /// later submits read it (null: the table of updateClips(texels)).
  void updateClips(ClipTable& table, std::span<const glm::vec4> texels) const;
  void useClips(const ClipTable* table) { active_ = table; }
  static void destroy(ClipTable& table);

  /// The program of a material: its fragment shader for the running backend. Throws
  /// std::runtime_error with the material's name when it has none or cannot be made.
  [[nodiscard]] static bgfx::ProgramHandle createMaterialProgram(const MaterialShader& shader);
  /// `texture`: the image's; an invalid one stands for no image and reads as white.
  bool submitMaterials(bgfx::ViewId view, std::span<const MaterialVertex> vertices, bgfx::ProgramHandle program,
                       bgfx::TextureHandle texture) const;

  /// `replace`: writes the boxes' colors over what is there instead of blending (clearing an
  /// area, to transparent as well).
  bool submitBoxes(bgfx::ViewId view, std::span<const BoxVertex> vertices, bool replace = false) const;
  bool submitCurves(bgfx::ViewId view, std::span<const CurveVertex> vertices) const;
  bool submitGlyphs(bgfx::ViewId view, std::span<const GlyphVertex> vertices,
                    const FontTextures& font) const;
  bool submitImages(bgfx::ViewId view, std::span<const ImageVertex> vertices,
                    bgfx::TextureHandle texture) const;
  /// Copies `texture` (a render target as large as the view) over the whole view; `blend`: lays
  /// it over what is there. `width` and `height`: the view's size in the units of its projection.
  bool submitBlit(bgfx::ViewId view, bgfx::TextureHandle texture, float width, float height, bool blend = false) const;
  /// Like submitBlit for a canvas whose encoding is not the target's: `texture` holds light
  /// (it is in an sRGB format) and the target takes sRGB values (`encode`), or the other way
  /// round.
  bool submitConverted(bgfx::ViewId view, bgfx::TextureHandle texture, float width, float height, bool encode, bool blend) const;
  /// Where a render target's picture is in its texture (left, top, right, bottom): upside down
  /// where the backend's textures start at the bottom row (OpenGL).
  [[nodiscard]] static glm::vec4 renderTargetUv();

 private:
  bgfx::VertexLayout boxLayout_;
  bgfx::VertexLayout glyphLayout_;
  bgfx::VertexLayout imageLayout_;
  bgfx::VertexLayout curveLayout_;
  bgfx::VertexLayout materialLayout_;
  bgfx::ProgramHandle boxProgram_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle textProgram_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle imageProgram_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle curveProgram_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle presentProgram_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle linearBoxProgram_ = BGFX_INVALID_HANDLE;  // for ColorBlending::Linear
  bgfx::ProgramHandle linearCurveProgram_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle whiteTexture_ = BGFX_INVALID_HANDLE;  // materials without an image
  bgfx::UniformHandle curvesSampler_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle bandsSampler_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle imageSampler_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle clipsSampler_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle linearUniform_ = BGFX_INVALID_HANDLE;
  ColorBlending blending_{ColorBlending::Srgb};
  ClipTable clips_;                    // the default table
  const ClipTable* active_{nullptr};   // the table submits read; null: clips_

  // The clip table and how the vertices' colors are packed: read by every program.
  void bindShared(ColorBlending blending) const;
  bool submitCanvas(bgfx::ViewId view, bgfx::TextureHandle texture, float width, float height, bgfx::ProgramHandle program,
                    std::uint64_t state, ColorBlending blending) const;
};

}  // namespace plum
