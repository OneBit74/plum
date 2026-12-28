// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "plum/render/renderer.hpp"

namespace plum::testing {

/// A renderer for tests: draws nothing and needs neither a window nor a GPU, but keeps what it
/// was given in the last frame. Fonts are real, so text has its sizes.
class TestRenderer final : public IRenderer {
 public:
  explicit TestRenderer(glm::vec2 size = {800, 600}, float contentScale = 1.0F) : size_{size}, scale_{contentScale} {}

  // What was drawn since beginFrame(), into all surfaces together, in the order of the calls.
  std::vector<Box> boxes;
  std::vector<std::string> texts;
  std::vector<Image> images;
  std::vector<MaterialBox> materials;
  int paths{0};  // also images along paths
  /// How often imageChanged() was called for an external image, since it was added.
  std::unordered_map<ImageId, int> imageChanges;

  FontId addFont(std::shared_ptr<SlugFont> font) override;
  [[nodiscard]] std::shared_ptr<SlugFont> font(FontId font) const override;
  bool removeFont(FontId font) override;
  ImageId addImage(const ImageData& image) override;
  bool removeImage(ImageId image) override;
  ImageId addExternalImage(const ExternalTexture& texture) override;
  bool imageChanged(ImageId image) override;
  ViewRange reserveViews(std::uint16_t count) override { return {.first = 0, .count = count}; }
  MaterialHandle addMaterial(const MaterialShader& shader) override;
  bool removeMaterial(MaterialHandle material) override;
  void beginFrame(FramebufferSize size, float contentScale) override;
  SurfaceId addSurface(IWindow& window) override;
  TextureSurface addTextureSurface(FramebufferSize size) override;
  void removeSurface(SurfaceId surface) override;
  void beginSurface(SurfaceId surface, FramebufferSize size, float contentScale) override;
  [[nodiscard]] SurfaceId currentSurface() const override { return surface_; }
  [[nodiscard]] float contentScale() const override { return scale_; }
  [[nodiscard]] glm::vec2 viewportSize() const override { return size_; }
  void drawBox(const Box& box) override { boxes.push_back(box); }
  ClipId addClip(const Clip& clip) override;
  void drawMaterial(const MaterialBox& box) override { materials.push_back(box); }
  void drawText(const Text& text) override;
  void drawImage(const Image& image) override { images.push_back(image); }
  void drawPath(const PathDraw& /*path*/) override { ++paths; }
  void drawPathImage(const PathImage& /*image*/) override { ++paths; }
  void endFrame() override {}
  [[nodiscard]] RenderStats stats() const override { return {}; }
  /// Dropped: there are no pixels.
  void requestScreenshot(std::function<void(const Screenshot&)> done, SurfaceId surface) override;
  void setPartialRedraw(bool /*enabled*/) override {}
  void debugDrawAtlasPage(std::uint32_t /*page*/, glm::vec2 /*topLeft*/, float /*size*/, std::uint8_t /*layer*/) override {}

 private:
  glm::vec2 size_;
  float scale_;
  SurfaceId surface_{kMainSurface};
  std::uint32_t next_{1};  // ids are not used again
  std::unordered_map<FontId, std::shared_ptr<SlugFont>> fonts_;
  std::unordered_set<ImageId> images_;
  std::unordered_set<std::uint32_t> materials_;
  std::vector<Clip> clips_;
};

}  // namespace plum::testing
