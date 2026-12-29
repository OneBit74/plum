// SPDX-License-Identifier: MIT-0
#pragma once

// Textures the sandbox makes itself with bgfx and shows as images: what a video player, a camera
// or a 3D view would do. The scene knows only this interface, since tests run it without a GPU.

#include <memory>

#include "plum/assets/image_cache.hpp"
#include "plum/render/renderer.hpp"

namespace sandbox {

class IOwnTextures {
 public:
  IOwnTextures() = default;
  IOwnTextures(const IOwnTextures&) = delete;
  IOwnTextures& operator=(const IOwnTextures&) = delete;
  virtual ~IOwnTextures() = default;

  /// Pixels made by the program and uploaded, as a video's.
  [[nodiscard]] virtual plum::ImageHandle film() const = 0;
  /// A frame buffer the program draws into with bgfx.
  [[nodiscard]] virtual plum::ImageHandle drawn() const = 0;
  /// Both as they are `seconds` into the film.
  virtual void showAt(double seconds) = 0;
};

/// own_textures.cpp. Before the first frame; the renderer outlives it.
std::unique_ptr<IOwnTextures> makeOwnTextures(plum::IRenderer& renderer);

}  // namespace sandbox
