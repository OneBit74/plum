// SPDX-License-Identifier: MIT-0
#pragma once

// The whole sandbox without its services: main.cpp runs it with a window and a GPU,
// tests/sandbox_test.cpp with fakes.

#include <optional>

#include <flecs.h>

#include "plum/accessibility/accessibility.hpp"
#include "plum/assets/font_cache.hpp"
#include "plum/assets/image_cache.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/platform/page_address.hpp"
#include "plum/platform/window.hpp"
#include "plum/render/renderer.hpp"
#include "plum/settings/settings_store.hpp"
#include "inspector_reporter.hpp"

namespace sandbox {

class IOwnTextures;  // own_textures.hpp

/// What the scene uses; all of it outlives the scene.
struct SceneServices {
  plum::IImageCache* images;
  plum::IFontCache* fonts;
  plum::SettingsStore* settings;
  plum::IAccessibility* access;
  plum::IClipboard* clipboard;
  plum::IRenderer* renderer;
  plum::IPageAddress* address;
  IOwnTextures* ownTextures{nullptr};  // null: no GPU to make them with (tests)
};

class Scene {
 public:
  /// Builds every window into `world`, the world of `ui`, whose window system, settings and screen
  /// readers are set already.
  Scene(const flecs::world& world, plum::UiSystem& ui, const SceneServices& services);
  Scene(const Scene&) = delete;
  Scene& operator=(const Scene&) = delete;

  /// One frame with the input of `window`, up to drawing.
  void update(plum::IWindow& window, double seconds, plum::IRenderer& target);
  [[nodiscard]] flecs::entity root() const { return root_; }

 private:
  plum::UiSystem* ui_;
  plum::IAccessibility* access_;
  plum::IPageAddress* address_;
  plum::FontHandle font_;
  plum::ImageHandle icon_;
  flecs::entity root_;
  std::optional<InspectorReporter> inspectorReporter_;
  int frame_{0};
};

}  // namespace sandbox
