// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <functional>
#include <memory>

#include <glm/glm.hpp>

#include "plum/render/renderer.hpp"

namespace plum {

/// A renderer that draws nothing, for tests and other programs without a window or a GPU (see
/// UiTest). It has no fonts, so texts take up no room.
class NullRenderer final : public IRenderer {
 public:
  explicit NullRenderer(glm::vec2 viewport = {800.0F, 600.0F}) : viewport_(viewport) {}
  void setViewportSize(glm::vec2 viewport) { viewport_ = viewport; }

  FontId addFont(std::shared_ptr<SlugFont> /*font*/) override { return {}; }
  [[nodiscard]] std::shared_ptr<SlugFont> font(FontId /*font*/) const override { return nullptr; }
  bool removeFont(FontId /*font*/) override { return false; }
  ImageId addImage(const ImageData& /*image*/) override { return {}; }
  bool removeImage(ImageId /*image*/) override { return false; }
  MaterialHandle addMaterial(const MaterialShader& /*shader*/) override { return {}; }
  bool removeMaterial(MaterialHandle /*material*/) override { return false; }
  void beginFrame(FramebufferSize /*size*/, float /*contentScale*/) override {}
  SurfaceId addSurface(IWindow& /*window*/) override { return {}; }
  TextureSurface addTextureSurface(FramebufferSize /*size*/) override { return {}; }
  void removeSurface(SurfaceId /*surface*/) override {}
  void beginSurface(SurfaceId /*surface*/, FramebufferSize /*size*/, float /*contentScale*/) override {}
  [[nodiscard]] SurfaceId currentSurface() const override { return kMainSurface; }
  [[nodiscard]] float contentScale() const override { return 1.0F; }
  [[nodiscard]] glm::vec2 viewportSize() const override { return viewport_; }
  void drawBox(const Box& /*box*/) override {}
  ClipId addClip(const Clip& /*clip*/) override { return {}; }
  void drawMaterial(const MaterialBox& /*box*/) override {}
  void drawText(const Text& /*text*/) override {}
  void drawImage(const Image& /*image*/) override {}
  void drawPath(const PathDraw& /*path*/) override {}
  void drawPathImage(const PathImage& /*image*/) override {}
  void endFrame() override {}
  [[nodiscard]] RenderStats stats() const override { return {}; }
  void requestScreenshot(std::function<void(const Screenshot&)> /*done*/, SurfaceId /*surface*/) override {}
  void setPartialRedraw(bool /*enabled*/) override {}
  void debugDrawAtlasPage(std::uint32_t /*page*/, glm::vec2 /*topLeft*/, float /*size*/, std::uint8_t /*layer*/) override {}

 private:
  glm::vec2 viewport_;
};

}  // namespace plum
