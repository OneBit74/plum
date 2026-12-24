// SPDX-License-Identifier: MPL-2.0
#pragma once

// The renderer inside a program that already runs bgfx (a game): it draws into views and a
// frame buffer the program names and leaves everything else to it.
//
// Experimental: it may change in any version (guide, "What stays compatible").

#include <cstdint>

#include <fruit/fruit.h>

#include "plum/render/color_blending.hpp"
#include "plum/render/image.hpp"
#include "plum/render/renderer.hpp"

namespace plum {

/// bgfx's view ids from `first` on. bgfx draws views in the order of their ids.
struct ViewRange {
  std::uint16_t first{0};
  std::uint16_t count{0};
};

/// A bgfx::FrameBufferHandle's or bgfx::TextureHandle's `idx` that names none. As a frame
/// buffer: the back buffer.
inline constexpr std::uint16_t kNoHandle = 0xFFFF;

/// What the host gives the renderer. The views are the renderer's alone: it sets their
/// rectangle, frame buffer, transform, mode and clear flags, and resets them when it goes.
struct EmbeddedRendererConfig {
  /// The main surface's draws: one view per layer used and two more (they are drawn into a
  /// buffer of the renderer's, which is then laid over the frame buffer). Draws beyond the
  /// range are left out, with a warning.
  ViewRange views{};
  /// What is drawn into texture surfaces (addTextureSurface): two or more views for each that
  /// changed (one per layer used and one more). A host that shows them in its scene gives them
  /// views before the scene's. Empty: from `views`.
  ViewRange textureViews{};
  /// bgfx::FrameBufferHandle::idx the main surface is drawn over; kNoHandle: the back buffer.
  std::uint16_t frameBuffer{kNoHandle};
  /// The frame buffer is in an sRGB format (BGFX_TEXTURE_SRGB, BGFX_RESET_SRGB_BACKBUFFER), so
  /// what is written to it counts as light. Also for the ones given to setFrameBuffer().
  bool srgbFrameBuffer{false};
  /// How the UI's colors mix with each other (see ColorBlending). With what the frame buffer
  /// holds they mix as it blends: in light if `srgbFrameBuffer`.
  ColorBlending blending{kDefaultColorBlending};
  /// Of the screen, until the first beginFrame() (images are loaded for it).
  float contentScale{1.0F};
};

/// What an embedded renderer has besides IRenderer; the same object.
class IEmbeddedRenderer {
 public:
  virtual ~IEmbeddedRenderer() = default;

  /// Other views, or another frame buffer. Call them after bgfx::frame() and before endFrame():
  /// setViews resets the views it had, for the host's use.
  virtual void setViews(ViewRange views, ViewRange textureViews) = 0;
  virtual void setFrameBuffer(std::uint16_t frameBuffer) = 0;

  /// The bgfx::TextureHandle::idx behind a texture surface's image, for the host's own draws;
  /// kNoHandle if the image is none. Ask each frame: it changes with the surface's size. Its
  /// colors are premultiplied. As in every bgfx render target the bottom row comes first
  /// where bgfx::getCaps()->originBottomLeft (OpenGL): v is then 1 - v. With linear blending
  /// the texture is in an sRGB format: sampling it gives light.
  [[nodiscard]] virtual std::uint16_t textureHandle(ImageId image) const = 0;
};

/// Binds IRenderer to one that uses the bgfx the program has initialized: made after
/// bgfx::init (std::runtime_error otherwise), destroyed before bgfx::shutdown. It never calls
/// bgfx::init, shutdown, reset or frame. The program calls, from bgfx's API thread and once
/// per bgfx::frame(), beginFrame(size, contentScale) with the frame buffer's size, draws, and
/// endFrame(), which submits; then it calls bgfx::frame() itself.
///
/// The main surface is laid over what the frame buffer holds, each frame, also when nothing
/// changed (only what changed is drawn again). Not here: windows of its own (addSurface
/// throws), screenshots (requestScreenshot is ignored) and RenderStats::gpuMilliseconds (0).
/// The program and the engine have to use the same bgfx library.
fruit::Component<fruit::Required<EmbeddedRendererConfig>, IRenderer, IEmbeddedRenderer> getEmbeddedRendererComponent();

}  // namespace plum
