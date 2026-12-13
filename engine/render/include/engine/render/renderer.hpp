#pragma once

#include <memory>

#include "engine/platform/window.hpp"
#include "engine/render/box.hpp"
#include "engine/render/image.hpp"
#include "engine/render/image_data.hpp"
#include "engine/render/text.hpp"
#include "engine/text/slug_font_data.hpp"

namespace engine {

/// Counters from the last finished frame.
struct RenderStats {
  std::uint32_t drawCalls{};   // GPU draw submissions (one per batch)
  std::uint32_t quads{};       // boxes, glyphs and images drawn
  std::uint32_t imagePages{};  // atlas pages in use
};

class IRenderer {
 public:
  virtual ~IRenderer() = default;

  /// Uploads a font's curve and band textures. The renderer keeps the data for layout.
  /// Throws std::runtime_error if the GPU lacks the texture formats Slug needs.
  virtual FontId addFont(std::shared_ptr<const SlugFontData> font) = 0;
  /// Uploads an image (with its mipmaps); the pixels are not kept.
  virtual ImageId addImage(const ImageData& image) = 0;

  virtual void beginFrame(FramebufferSize size) = 0;
  /// Queue for this frame; everything draws at endFrame() in (layer, z, material) order.
  virtual void drawBox(const Box& box) = 0;
  virtual void drawText(const Text& text) = 0;
  virtual void drawImage(const Image& image) = 0;
  virtual void endFrame() = 0;

  [[nodiscard]] virtual RenderStats stats() const = 0;
};

}  // namespace engine
