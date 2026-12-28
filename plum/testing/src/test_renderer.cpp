// SPDX-License-Identifier: MPL-2.0
#include "plum/testing/test_renderer.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace plum::testing {
namespace {

float positive(float scale) { return scale > 0.0F ? scale : 1.0F; }

}  // namespace

FontId TestRenderer::addFont(std::shared_ptr<SlugFont> font) {
  const FontId id{static_cast<std::uint16_t>(next_++)};
  fonts_[id] = std::move(font);
  return id;
}

std::shared_ptr<SlugFont> TestRenderer::font(FontId font) const {
  const auto found = fonts_.find(font);
  return found != fonts_.end() ? found->second : nullptr;
}

bool TestRenderer::removeFont(FontId font) { return fonts_.erase(font) != 0; }

ImageId TestRenderer::addImage(const ImageData& /*image*/) { return *images_.insert(ImageId{next_++}).first; }

bool TestRenderer::removeImage(ImageId image) {
  imageChanges.erase(image);
  return images_.erase(image) != 0;
}

ImageId TestRenderer::addExternalImage(const ExternalTexture& texture) {
  if (texture.texture == kNoHandle || texture.size.width <= 0 || texture.size.height <= 0) {
    throw std::invalid_argument("addExternalImage: no texture, or an empty one");
  }
  const ImageId image = *images_.insert(ImageId{next_++}).first;
  imageChanges[image] = 0;
  return image;
}

bool TestRenderer::imageChanged(ImageId image) {
  const auto found = imageChanges.find(image);
  if (found == imageChanges.end()) {
    return false;
  }
  ++found->second;
  return true;
}

MaterialHandle TestRenderer::addMaterial(const MaterialShader& /*shader*/) { return {*materials_.insert(next_++).first}; }

bool TestRenderer::removeMaterial(MaterialHandle material) { return materials_.erase(material.id) != 0; }

void TestRenderer::beginFrame(FramebufferSize size, float contentScale) {
  boxes.clear();
  texts.clear();
  images.clear();
  materials.clear();
  paths = 0;
  clips_.clear();
  beginSurface(kMainSurface, size, contentScale);
}

SurfaceId TestRenderer::addSurface(IWindow& /*window*/) { return SurfaceId{next_++}; }

TextureSurface TestRenderer::addTextureSurface(FramebufferSize /*size*/) {
  return {.surface = SurfaceId{next_++}, .image = ImageId{next_++}};
}

void TestRenderer::removeSurface(SurfaceId /*surface*/) {}

void TestRenderer::beginSurface(SurfaceId surface, FramebufferSize size, float contentScale) {
  surface_ = surface;
  scale_ = positive(contentScale);
  size_ = glm::vec2{size.width, size.height} / scale_;
}

ClipId TestRenderer::addClip(const Clip& clip) {
  auto found = std::ranges::find(clips_, clip);
  if (found == clips_.end()) {
    found = clips_.insert(clips_.end(), clip);
  }
  return static_cast<ClipId>(found - clips_.begin() + 1);  // 0: kNoClipId
}

void TestRenderer::drawText(const Text& text) { texts.emplace_back(text.utf8); }

void TestRenderer::requestScreenshot(std::function<void(const Screenshot&)> /*done*/, SurfaceId /*surface*/) {}

}  // namespace plum::testing
