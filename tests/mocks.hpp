// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <gmock/gmock.h>

#include "plum/platform/window.hpp"
#include "plum/render/renderer.hpp"

namespace plum::testing_support {

class MockWindow : public IWindow {
 public:
  MockWindow() {
    ON_CALL(*this, isVisible()).WillByDefault(::testing::Return(true));
    ON_CALL(*this, isFocused()).WillByDefault(::testing::Return(true));
  }
  MOCK_METHOD(void, pollEvents, (), (override));
  MOCK_METHOD(bool, isVisible, (), (const, override));
  MOCK_METHOD(bool, isFocused, (), (const, override));
  MOCK_METHOD(void, waitEvents, (double), (override));
  MOCK_METHOD(void, wake, (), (override));
  MOCK_METHOD(bool, hadInput, (), (const, override));
  MOCK_METHOD(bool, takeContentLost, (), (override));
  MOCK_METHOD(std::span<const InputEvent>, inputEvents, (), (const, override));
  MOCK_METHOD(bool, shouldClose, (), (const, override));
  MOCK_METHOD(FramebufferSize, framebufferSize, (), (const, override));
  MOCK_METHOD(float, contentScale, (), (const, override));
  MOCK_METHOD(PointerState, pointer, (), (const, override));
  MOCK_METHOD(NativeWindowHandle, nativeHandle, (), (const, override));
  MOCK_METHOD(void, focus, (), (override));
  MOCK_METHOD(void, setTextInput, (const std::optional<TextInputArea>&), (override));
  MOCK_METHOD(void, cancelComposition, (), (override));
};

class MockRenderer : public IRenderer {
 public:
  MOCK_METHOD(FontId, addFont, (std::shared_ptr<SlugFont>), (override));
  MOCK_METHOD(std::shared_ptr<SlugFont>, font, (FontId), (const, override));
  MOCK_METHOD(bool, removeFont, (FontId), (override));
  MOCK_METHOD(ColorBlending, colorBlending, (), (const, override));
  MOCK_METHOD(ImageId, addImage, (const ImageData&), (override));
  MOCK_METHOD(bool, removeImage, (ImageId), (override));
  MOCK_METHOD(ImageId, addExternalImage, (const ExternalTexture&), (override));
  MOCK_METHOD(bool, imageChanged, (ImageId), (override));
  MOCK_METHOD(ViewRange, reserveViews, (std::uint16_t), (override));
  MOCK_METHOD(MaterialHandle, addMaterial, (const MaterialShader&), (override));
  MOCK_METHOD(bool, removeMaterial, (MaterialHandle), (override));
  MOCK_METHOD(void, beginFrame, (FramebufferSize, float), (override));
  MOCK_METHOD(SurfaceId, addSurface, (IWindow&), (override));
  MOCK_METHOD(TextureSurface, addTextureSurface, (FramebufferSize), (override));
  MOCK_METHOD(void, removeSurface, (SurfaceId), (override));
  MOCK_METHOD(void, beginSurface, (SurfaceId, FramebufferSize, float), (override));
  MOCK_METHOD(SurfaceId, currentSurface, (), (const, override));
  MOCK_METHOD(float, contentScale, (), (const, override));
  MOCK_METHOD(glm::vec2, viewportSize, (), (const, override));
  MOCK_METHOD(void, drawBox, (const Box&), (override));
  MOCK_METHOD(ClipId, addClip, (const Clip&), (override));
  MOCK_METHOD(void, drawMaterial, (const MaterialBox&), (override));
  MOCK_METHOD(void, drawText, (const Text&), (override));
  MOCK_METHOD(void, drawImage, (const Image&), (override));
  MOCK_METHOD(void, drawPath, (const PathDraw&), (override));
  MOCK_METHOD(void, drawPathImage, (const PathImage&), (override));
  MOCK_METHOD(void, endFrame, (), (override));
  MOCK_METHOD(RenderStats, stats, (), (const, override));
  MOCK_METHOD(void, debugDrawAtlasPage, (std::uint32_t, glm::vec2, float, std::uint8_t), (override));
  MOCK_METHOD(void, requestScreenshot, (std::function<void(const Screenshot&)>, SurfaceId), (override));
  MOCK_METHOD(void, setPartialRedraw, (bool), (override));
};

}  // namespace plum::testing_support
