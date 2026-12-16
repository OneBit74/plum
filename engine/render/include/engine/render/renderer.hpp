#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "engine/platform/window.hpp"
#include "engine/render/box.hpp"
#include "engine/render/image.hpp"
#include "engine/render/image_data.hpp"
#include "engine/render/text.hpp"
#include "engine/text/slug_font_data.hpp"

namespace engine {

/// A captured frame: RGBA8 in physical pixels, rows from top to bottom (what the window
/// showed: opaque, colors premultiplied over the clear color).
struct Screenshot {
  std::uint32_t width{0};
  std::uint32_t height{0};
  std::vector<std::uint8_t> rgba;
};

/// Counters from the last finished frame.
struct RenderStats {
  std::uint32_t drawCalls{};   // GPU draw submissions (one per batch)
  std::uint32_t quads{};       // boxes, glyphs and images drawn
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
};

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
  /// Frees an image's atlas slot or texture. Safe mid-frame: draws already queued this
  /// frame still complete. Returns false for unknown or already removed ids.
  virtual bool removeImage(ImageId image) = 0;

  /// `size` is the framebuffer in physical pixels; `contentScale` is physical pixels per
  /// logical pixel. Everything drawn (positions, sizes, text sizes, clips) is in logical
  /// pixels; the renderer maps them to the framebuffer. Values <= 0 mean 1.
  virtual void beginFrame(FramebufferSize size, float contentScale) = 0;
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
  virtual void drawText(const Text& text) = 0;
  virtual void drawImage(const Image& image) = 0;
  virtual void endFrame() = 0;

  [[nodiscard]] virtual RenderStats stats() const = 0;

  /// Captures the frame that ends with the next endFrame(); `done` runs with its pixels during
  /// a later endFrame(), when the GPU has delivered them (for documentation images, tests).
  /// A device loss drops the request.
  virtual void requestScreenshot(std::function<void(const Screenshot&)> done) = 0;

  /// Partial redraws (on by default; ENGINE_PARTIAL_REDRAW=0 turns them off at start):
  /// the frame is kept in an offscreen buffer, and only the area where this frame's draws
  /// differ from the last frame's is drawn again (DrawList footprints, damage.hpp); the
  /// buffer is then copied to the window. Changes hidden behind unchanged opaque boxes are
  /// not drawn. ENGINE_DEBUG_DAMAGE=1 outlines the redrawn area. A frame where nothing
  /// changed is not presented at all: the window keeps its content and the GPU stays idle
  /// (stats().presented), unless the window lost its content (IWindow::takeContentLost), a
  /// screenshot is pending or uploads wait for a GPU frame.
  virtual void setPartialRedraw(bool enabled) = 0;

  /// Debugging aid: draws a whole atlas page (see RenderStats::imagePages) as a square of
  /// `size` pixels with its top-left corner at `topLeft`. Does nothing for unknown pages.
  virtual void debugDrawAtlasPage(std::uint32_t page, glm::vec2 topLeft, float size,
                                  std::uint8_t layer) = 0;
};

}  // namespace engine
