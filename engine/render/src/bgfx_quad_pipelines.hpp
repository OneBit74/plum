#pragma once

#include <cstdint>
#include <span>

#include <bgfx/bgfx.h>

#include "engine/render/draw_list.hpp"
#include "engine/text/slug_font_data.hpp"

namespace engine {

// Premultiplied alpha: out = src + dst * (1 - src.a). No depth: order comes from sorting.
inline constexpr std::uint64_t kPremultipliedBlendState =
    BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A |
    BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_INV_SRC_ALPHA);

struct FontTextures {
  bgfx::TextureHandle curves{BGFX_INVALID_HANDLE};
  bgfx::TextureHandle bands{BGFX_INVALID_HANDLE};
};

/// Shader programs, vertex layouts and draw submission for box and glyph quads. Shared
/// by the renderer and the GPU tests. bgfx must be initialized for the object's lifetime.
class QuadPipelines {
 public:
  QuadPipelines();  // throws std::runtime_error if a program cannot be created
  ~QuadPipelines();
  QuadPipelines(const QuadPipelines&) = delete;
  QuadPipelines& operator=(const QuadPipelines&) = delete;

  /// Throws std::runtime_error if the GPU lacks RGBA16F or RG16UI 2D textures.
  [[nodiscard]] FontTextures createFontTextures(const SlugFontData& font) const;
  static void destroy(const FontTextures& textures);

  /// Submit one batch of quads into `view`. Return false if transient buffer space ran out.
  bool submitBoxes(bgfx::ViewId view, std::span<const BoxVertex> vertices) const;
  bool submitGlyphs(bgfx::ViewId view, std::span<const GlyphVertex> vertices,
                    const FontTextures& font) const;

 private:
  bgfx::VertexLayout boxLayout_;
  bgfx::VertexLayout glyphLayout_;
  bgfx::ProgramHandle boxProgram_{BGFX_INVALID_HANDLE};
  bgfx::ProgramHandle textProgram_{BGFX_INVALID_HANDLE};
  bgfx::UniformHandle curvesSampler_{BGFX_INVALID_HANDLE};
  bgfx::UniformHandle bandsSampler_{BGFX_INVALID_HANDLE};
};

}  // namespace engine
