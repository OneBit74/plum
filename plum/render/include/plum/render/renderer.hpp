// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "plum/platform/window.hpp"
#include "plum/render/box.hpp"
#include "plum/render/color_blending.hpp"
#include "plum/render/external_image.hpp"
#include "plum/render/image.hpp"
#include "plum/render/image_data.hpp"
#include "plum/render/material.hpp"
#include "plum/render/path_chain.hpp"
#include "plum/render/stroke.hpp"
#include "plum/render/text.hpp"
#include "plum/text/slug_font_data.hpp"

namespace plum {

/// A captured frame: RGBA8 in physical pixels, rows from top to bottom (what the window
/// showed: opaque, colors premultiplied over the clear color).
struct Screenshot {
  std::uint32_t width{0};
  std::uint32_t height{0};
  std::vector<std::uint8_t> rgba;
};

/// Counters from the last finished frame (all its windows together; redrawnFraction: the
/// main window's).
struct RenderStats {
  std::uint32_t drawCalls{};   // GPU draw submissions (one per batch)
  std::uint32_t quads{};       // boxes, glyphs, images, stroke pieces and materials drawn
  std::uint32_t imagePages{};  // atlas pages in use
  std::uint32_t fontUploadBytes{};  // font texture data sent to the GPU (fonts that grew)
  /// GPU time of the last completed frame (bgfx's timer queries; 0 where the backend has
  /// none). It lags a frame or two behind the other figures.
  float gpuMilliseconds{};
  /// The share of the window drawn again in the last frame (1: all of it; partial redraws).
  float redrawnFraction{1.0F};
  /// Whether the last frame reached the window. False when, with partial redraws, nothing
  /// changed: the window keeps showing the previous frame, and neither the copy to the
  /// window nor a GPU frame ran (gpuMilliseconds is 0 then).
  bool presented{true};
  /// Frames skipped that way so far.
  std::uint64_t keptFrames{};
  /// How this renderer mixes colors (the same in every frame).
  ColorBlending blending{ColorBlending::Srgb};
};

/// What the renderer draws into: the main window (kMainSurface, the window the renderer was
/// made for; in a host program its frame buffer), a window added with
/// IRenderer::addSurface(), or a texture (addTextureSurface()).
enum class SurfaceId : std::uint32_t {};
inline constexpr SurfaceId kMainSurface{0};

/// A surface that is a texture, and the image that shows it.
struct TextureSurface {
  SurfaceId surface{};
  ImageId image{};
};

/// Draws into windows and textures, and keeps fonts, images and materials on the GPU. For the UI
/// thread only, loading included: a worker prepares an ImageData and posts it (UiPoster).
class IRenderer {
 public:
  virtual ~IRenderer() = default;

  /// Registers a font and uploads its curve and band textures. drawText() adds glyphs the
  /// font has not built yet, and changed fonts are re-uploaded at the end of the frame.
  /// Throws std::runtime_error if the GPU lacks the texture formats Slug needs.
  virtual FontId addFont(std::shared_ptr<SlugFont> font) = 0;
  /// The font behind an id (for measuring text; call ensureGlyphs() first), or null for
  /// unknown or removed ids.
  [[nodiscard]] virtual std::shared_ptr<SlugFont> font(FontId font) const = 0;
  /// Releases a font's textures after the current frame. Ids are not reused. Returns false
  /// for unknown or already removed ids.
  virtual bool removeFont(FontId font) = 0;
  /// Uploads an image (with its mipmaps); the pixels are not kept.
  virtual ImageId addImage(const ImageData& image) = 0;
  /// How it blends, for who prepares an image on another thread: one that is
  /// forLinearBlending() already is uploaded as it is by a renderer that blends in linear light.
  [[nodiscard]] virtual ColorBlending colorBlending() const { return ColorBlending::Srgb; }
  /// Frees an image's atlas slot or texture. Safe mid-frame: draws already queued this
  /// frame still complete. Returns false for unknown or already removed ids, and for a
  /// texture surface's image (removeSurface()). An external image's texture stays the
  /// program's, which may destroy it after the endFrame() that follows.
  virtual bool removeImage(ImageId image) = 0;
  /// Experimental. An image that is a texture of the program's own (video, a 3D view), drawn
  /// like any other. The renderer only reads it: it neither fills nor destroys it, makes no
  /// mipmaps, and learns of new pixels from imageChanged(). The texture must live until the
  /// image is removed (removeImage()); one of another size is another image. Throws
  /// std::invalid_argument without a texture, and for a size of zero or above the GPU's limit.
  virtual ImageId addExternalImage(const ExternalTexture& texture) = 0;
  /// Experimental. The pixels of an external image changed, or will by the bgfx calls made
  /// before the next endFrame(): what shows it is drawn again in that frame, in every window.
  /// It draws no frame by itself (on-demand frames: requestFrame()). Returns false for unknown
  /// or removed ids and for images that are not external.
  virtual bool imageChanged(ImageId image) = 0;
  /// Experimental. Gives the program bgfx's views 0 to count - 1, for drawing into frame buffers
  /// of its own that external images show: they run before all of the renderer's. Draw into them
  /// between beginFrame() and endFrame(), and set a view's frame buffer each time: when the
  /// main window has a new size, beginFrame() resets bgfx, which takes the frame buffers from all
  /// views. This call itself belongs outside of a frame; another one changes the number. Throws std::invalid_argument
  /// for more than half of bgfx's views, and std::runtime_error for an embedded renderer, whose
  /// host has divided the views itself.
  virtual ViewRange reserveViews(std::uint16_t count) = 0;

  /// Makes a material from a compiled shader; its bytes are not kept. Throws std::runtime_error,
  /// naming it, when it was not compiled for the graphics API in use or the GPU's driver
  /// refuses it.
  virtual MaterialHandle addMaterial(const MaterialShader& shader) = 0;
  /// Frees a material's shader after the current frame. Returns false for unknown or already
  /// removed handles.
  virtual bool removeMaterial(MaterialHandle material) = 0;

  /// `size` is the framebuffer in physical pixels; `contentScale` is physical pixels per
  /// logical pixel. Everything drawn (positions, sizes, text sizes, clips) is in logical
  /// pixels; the renderer maps them to the framebuffer. Values <= 0 mean 1.
  /// Starts a frame and its drawing into the main window (beginSurface(kMainSurface, ...)).
  virtual void beginFrame(FramebufferSize size, float contentScale) = 0;

  /// Another window to draw into (several windows: IWindowSystem). Fonts, images and
  /// shaders are shared by all windows. Each surface keeps its own partial redraws: a
  /// window whose draws did not change is not drawn into at all.
  virtual SurfaceId addSurface(IWindow& window) = 0;
  /// A surface without a window: what is drawn into it is an image, drawn like any other
  /// (drawImage(), tinted, turned, bent along a path) on every surface but itself. It starts
  /// transparent and keeps its own size, content scale, clips and partial redraws: while its
  /// draws stay the same, or in frames that do not begin it, it costs nothing, and surfaces
  /// showing it are redrawn when it changed (in the same frame, whatever the order they were
  /// begun in). The image has the surface's size in pixels, follows beginSurface() with
  /// another one, and has no mipmaps. Two textures showing each other never come to rest.
  /// Throws for a size of zero or above the GPU's texture limit.
  virtual TextureSurface addTextureSurface(FramebufferSize size) = 0;
  /// Removes a surface (before its window is destroyed); a texture's image goes with it, after
  /// the frame as with removeImage(). The main surface stays.
  virtual void removeSurface(SurfaceId surface) = 0;
  /// Within a frame (after beginFrame()): draws, addClip(), contentScale() and
  /// viewportSize() now refer to `surface`, whose framebuffer is `size` physical pixels at
  /// `contentScale`. A surface not begun in a frame keeps what it showed. endFrame() draws
  /// every surface begun and presents them in one GPU frame.
  virtual void beginSurface(SurfaceId surface, FramebufferSize size, float contentScale) = 0;
  /// The surface draws go to (kMainSurface after beginFrame()).
  [[nodiscard]] virtual SurfaceId currentSurface() const = 0;
  /// The content scale of the current frame (see beginFrame); 1 before the first frame.
  [[nodiscard]] virtual float contentScale() const = 0;
  /// The current frame's drawable area in logical pixels (framebuffer / content scale);
  /// (0, 0) before the first frame.
  [[nodiscard]] virtual glm::vec2 viewportSize() const = 0;
  /// Queue for this frame; everything draws at endFrame() in (layer, z, material) order.
  virtual void drawBox(const Box& box) = 0;
  /// Registers a clip for this frame (until the next beginFrame()); draws refer to it by
  /// `clipId`. Equal clips get the same id. Chains deeper than 8 keep their innermost 8
  /// levels exact; the outer ones still clip to their rectangles.
  virtual ClipId addClip(const Clip& clip) = 0;
  /// A box drawn by a program's shader (addMaterial()). Those with the same material and image
  /// texture share a draw call unless something else is drawn between them.
  virtual void drawMaterial(const MaterialBox& box) = 0;
  virtual void drawText(const Text& text) = 0;
  virtual void drawImage(const Image& image) = 0;
  /// Draws a Path (see stroke.hpp); the path is read during the call only.
  virtual void drawPath(const PathDraw& path) = 0;
  /// Draws an image bent along a path (see path_chain.hpp); the path is read during the
  /// call only. Unknown image ids are skipped.
  virtual void drawPathImage(const PathImage& image) = 0;
  virtual void endFrame() = 0;

  [[nodiscard]] virtual RenderStats stats() const = 0;

  /// Captures `surface`'s window in the frame that ends with the next endFrame() (which then
  /// draws that window even if nothing changed in it); `done` runs with its pixels during a
  /// later endFrame(), when the GPU has delivered them (for documentation images, tests).
  /// A device loss, a texture surface, or a surface not begun in that frame, drops the request.
  /// So does a renderer inside a host program (embedded_renderer.hpp): the host takes them.
  virtual void requestScreenshot(std::function<void(const Screenshot&)> done, SurfaceId surface = kMainSurface) = 0;

  /// Partial redraws (on by default; PLUM_PARTIAL_REDRAW=0 turns them off at start):
  /// the frame is kept in an offscreen buffer, and only the area where this frame's draws
  /// differ from the last frame's is drawn again (DrawList footprints, damage.hpp); the
  /// buffer is then copied to the window. Changes hidden behind unchanged opaque boxes are
  /// not drawn. PLUM_DEBUG_DAMAGE=1 outlines the redrawn area. A frame where nothing
  /// changed is not presented at all: the window keeps its content and the GPU stays idle
  /// (stats().presented), unless the window lost its content (IWindow::takeContentLost), a
  /// screenshot is pending or uploads wait for a GPU frame.
  virtual void setPartialRedraw(bool enabled) = 0;

  /// Debugging aid: draws a whole atlas page (see RenderStats::imagePages) as a square of
  /// `size` pixels with its top-left corner at `topLeft`. Does nothing for unknown pages.
  virtual void debugDrawAtlasPage(std::uint32_t page, glm::vec2 topLeft, float size,
                                  std::uint8_t layer) = 0;
};

}  // namespace plum
