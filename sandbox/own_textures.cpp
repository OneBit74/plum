// SPDX-License-Identifier: MIT-0
// The only file of the sandbox that uses bgfx: a texture filled by the program and a frame
// buffer drawn into by the program, both given to PLUM as images (IRenderer::addExternalImage).
#include "own_textures.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <bgfx/bgfx.h>

namespace sandbox {
namespace {

using namespace plum;

constexpr std::uint16_t kFilmWidth = 320;
constexpr std::uint16_t kFilmHeight = 180;
constexpr std::uint16_t kDrawnSize = 128;

// A picture of the film: rings of color that wander, and a ball that bounces along the bottom.
std::vector<std::uint8_t> filmPicture(float t) {
  std::vector<std::uint8_t> pixels(std::size_t{kFilmWidth} * kFilmHeight * 4);
  const float ballX = 160.0F + (120.0F * std::sin(t * 0.9F));
  const float ballY = 150.0F - (90.0F * std::abs(std::sin(t * 2.4F)));
  std::size_t at = 0;
  for (int y = 0; y < kFilmHeight; ++y) {
    for (int x = 0; x < kFilmWidth; ++x) {
      const auto px = static_cast<float>(x);
      const auto py = static_cast<float>(y);
      const float wave = std::sin((px * 0.03F) + t) + std::sin((py * 0.05F) - (t * 1.3F)) + std::sin((px + py) * 0.02F);
      const bool ball = std::hypot(px - ballX, py - ballY) < 18.0F;
      const auto channel = [&](float phase) {
        return static_cast<std::uint8_t>(ball ? 245.0F : 110.0F + (70.0F * std::sin(wave + phase)));
      };
      pixels[at++] = channel(0.0F);
      pixels[at++] = channel(2.0F);
      pixels[at++] = channel(4.0F);
      pixels[at++] = 255;
    }
  }
  return pixels;
}

class OwnTextures final : public IOwnTextures {
 public:
  explicit OwnTextures(IRenderer& renderer) : renderer_(&renderer), views_(renderer.reserveViews(2)) {
    // With linear blending PLUM expects textures that turn into light when they are read.
    const std::uint64_t format = renderer.stats().blending == ColorBlending::Linear ? BGFX_TEXTURE_SRGB : BGFX_TEXTURE_NONE;
    // Without pixels: a texture made with some cannot be updated.
    film_ = bgfx::createTexture2D(kFilmWidth, kFilmHeight, false, 1, bgfx::TextureFormat::RGBA8, format | BGFX_SAMPLER_UVW_CLAMP);
    drawn_ = bgfx::createFrameBuffer(kDrawnSize, kDrawnSize, bgfx::TextureFormat::RGBA8, format | BGFX_TEXTURE_RT | BGFX_SAMPLER_UVW_CLAMP);
    filmImage_ = renderer.addExternalImage({.texture = film_.idx, .size = {kFilmWidth, kFilmHeight}});
    drawnImage_ = renderer.addExternalImage({.texture = bgfx::getTexture(drawn_).idx, .size = {kDrawnSize, kDrawnSize}, .renderTarget = true});
  }
  OwnTextures(const OwnTextures&) = delete;
  OwnTextures& operator=(const OwnTextures&) = delete;
  ~OwnTextures() override {
    // After the last frame, so nothing is queued that still draws them.
    renderer_->removeImage(filmImage_);
    renderer_->removeImage(drawnImage_);
    bgfx::destroy(film_);
    bgfx::destroy(drawn_);  // its texture goes with it
  }

  [[nodiscard]] ImageHandle film() const override { return ImageHandle::borrowed(filmImage_, {kFilmWidth, kFilmHeight}); }
  [[nodiscard]] ImageHandle drawn() const override { return ImageHandle::borrowed(drawnImage_, {kDrawnSize, kDrawnSize}); }

  void showAt(double seconds) override {
    const auto t = static_cast<float>(seconds);
    const std::vector<std::uint8_t> pixels = filmPicture(t);
    bgfx::updateTexture2D(film_, 0, 0, 0, 0, kFilmWidth, kFilmHeight, bgfx::copy(pixels.data(), static_cast<std::uint32_t>(pixels.size())));
    renderer_->imageChanged(filmImage_);

    // A bar that goes up and down before a ground; clearing views is all the drawing it takes.
    const auto y = static_cast<std::uint16_t>(52.0F + (44.0F * std::sin(t * 2.0F)));
    clear(views_.first, 0, 0, kDrawnSize, kDrawnSize, 0x26324aff);
    clear(static_cast<bgfx::ViewId>(views_.first + 1), 16, y, kDrawnSize - 32, 24, 0xf2a65aff);
    renderer_->imageChanged(drawnImage_);
  }

 private:
  void clear(bgfx::ViewId view, std::uint16_t x, std::uint16_t y, std::uint16_t width, std::uint16_t height, std::uint32_t rgba) const {
    bgfx::setViewFrameBuffer(view, drawn_);
    bgfx::setViewRect(view, x, y, width, height);
    bgfx::setViewClear(view, BGFX_CLEAR_COLOR, rgba);
    bgfx::touch(view);  // also without a draw
  }

  IRenderer* renderer_;
  ViewRange views_;
  bgfx::TextureHandle film_ = BGFX_INVALID_HANDLE;
  bgfx::FrameBufferHandle drawn_ = BGFX_INVALID_HANDLE;
  ImageId filmImage_{};
  ImageId drawnImage_{};
};

}  // namespace

std::unique_ptr<IOwnTextures> makeOwnTextures(IRenderer& renderer) { return std::make_unique<OwnTextures>(renderer); }

}  // namespace sandbox
