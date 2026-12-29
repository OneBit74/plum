// SPDX-License-Identifier: MPL-2.0
#pragma once

// Images whose texture is the program's own: video, a camera, a 3D view, a plot. The program
// makes the texture with bgfx (the same library as the engine's), fills or draws into it, and
// tells the renderer when it changed. See IRenderer::addExternalImage().
//
// Experimental: it may change in any version (guide, "What stays compatible").

#include <cstdint>

#include "plum/platform/window.hpp"

namespace plum {

/// bgfx's view ids from `first` on. bgfx draws views in the order of their ids.
struct ViewRange {
  std::uint16_t first{0};
  std::uint16_t count{0};
};

/// A bgfx::FrameBufferHandle's or bgfx::TextureHandle's `idx` that names none. As a frame
/// buffer: the back buffer.
inline constexpr std::uint16_t kNoHandle = 0xFFFF;

/// A two-dimensional texture of the program's. Its alpha is premultiplied. With
/// ColorBlending::Linear (RenderStats::blending) it has to be made with BGFX_TEXTURE_SRGB, or
/// its colors come out too light.
struct ExternalTexture {
  /// bgfx::TextureHandle::idx; for a frame buffer that of bgfx::getTexture(frameBuffer).
  std::uint16_t texture{kNoHandle};
  FramebufferSize size{};  // pixels
  /// The GPU draws into it (it belongs to a frame buffer): its bottom row then comes first where
  /// bgfx::getCaps()->originBottomLeft (OpenGL), and it is shown the right way up all the same.
  bool renderTarget{false};
};

}  // namespace plum
