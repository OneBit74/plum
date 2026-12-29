// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <functional>
#include <memory>

#include <glm/glm.hpp>

#include "plum/render/renderer.hpp"

// Counts boxes; everything else does nothing.
class CountingRenderer final : public plum::IRenderer {
 public:
  int boxes{0};

  plum::FontId addFont(std::shared_ptr<plum::SlugFont> /*font*/) override { return {}; }
  [[nodiscard]] std::shared_ptr<plum::SlugFont> font(plum::FontId /*font*/) const override { return nullptr; }
  bool removeFont(plum::FontId /*font*/) override { return false; }
  plum::ImageId addImage(const plum::ImageData& /*image*/) override { return {}; }
  bool removeImage(plum::ImageId /*image*/) override { return false; }
  plum::ImageId addExternalImage(const plum::ExternalTexture& /*texture*/) override { return {}; }
  bool imageChanged(plum::ImageId /*image*/) override { return false; }
  plum::ViewRange reserveViews(std::uint16_t count) override { return {.first = 0, .count = count}; }
  plum::MaterialHandle addMaterial(const plum::MaterialShader& /*shader*/) override { return {}; }
  bool removeMaterial(plum::MaterialHandle /*material*/) override { return false; }
  void beginFrame(plum::FramebufferSize /*size*/, float /*contentScale*/) override {}
  plum::SurfaceId addSurface(plum::IWindow& /*window*/) override { return {}; }
  plum::TextureSurface addTextureSurface(plum::FramebufferSize /*size*/) override { return {}; }
  void removeSurface(plum::SurfaceId /*surface*/) override {}
  void beginSurface(plum::SurfaceId /*surface*/, plum::FramebufferSize /*size*/, float /*contentScale*/) override {}
  [[nodiscard]] plum::SurfaceId currentSurface() const override { return plum::kMainSurface; }
  [[nodiscard]] float contentScale() const override { return 1.0F; }
  [[nodiscard]] glm::vec2 viewportSize() const override { return {400.0F, 300.0F}; }
  void drawBox(const plum::Box& /*box*/) override { ++boxes; }
  plum::ClipId addClip(const plum::Clip& /*clip*/) override { return {}; }
  void drawMaterial(const plum::MaterialBox& /*box*/) override {}
  void drawText(const plum::Text& /*text*/) override {}
  void drawImage(const plum::Image& /*image*/) override {}
  void drawPath(const plum::PathDraw& /*path*/) override {}
  void drawPathImage(const plum::PathImage& /*image*/) override {}
  void endFrame() override {}
  [[nodiscard]] plum::RenderStats stats() const override { return {}; }
  void requestScreenshot(std::function<void(const plum::Screenshot&)> /*done*/, plum::SurfaceId /*surface*/) override {}
  void setPartialRedraw(bool /*enabled*/) override {}
  void debugDrawAtlasPage(std::uint32_t /*page*/, glm::vec2 /*topLeft*/, float /*size*/, std::uint8_t /*layer*/) override {}
};
