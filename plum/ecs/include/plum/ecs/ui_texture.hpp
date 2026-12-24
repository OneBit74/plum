// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <optional>

#include <flecs.h>
#include <glm/glm.hpp>

// UI drawn into a texture instead of a window: a screen in a game's world, a turned or tinted
// panel, a preview. The texture is an image like any other (ShowsUiTexture, or the renderer's
// ImageId for a program's own drawing).

namespace plum {

/// This entity's subtree is a scene of its own, drawn into a texture. The entity has no parent,
/// like a NativeWindow; UiSystem lays its children out in `size`, gives them a pointer, a focus
/// and scrolling of their own and draws them, on a transparent ground, whenever they changed.
/// Unlike a window it gets no input by itself: hand it over with UiSystem::sendInput().
/// Changing `size` or `contentScale` makes the texture anew; deleting the entity frees it.
struct UiTexture {
  glm::vec2 size{256.0F, 256.0F};  // logical pixels
  /// Pixels per logical pixel: above 1 for a texture seen larger than its size or on a fine
  /// screen, below 1 for one far away. (The texture has no mipmaps.)
  float contentScale{1.0F};
};

/// Shows a UiTexture: UiSystem keeps the entity's ImageVisual::image (added if missing) that
/// texture's. The visual's other fields are the program's; without a size of its own it is as
/// large as the texture was when it was first shown. For one the user can operate add
/// Interactive (and TakesWheel, or the wheel scrolls what is around it as well) and pass the
/// pointer on: `ui.sendInput(texture, ui.pointerOn(shown, pointer))`.
struct ShowsUiTexture {
  flecs::entity texture{};
};

/// `point` (logical pixels of `shown`'s window) on the UiTexture that `shown` shows, in the
/// texture's logical pixels, however `shown` is turned and scaled and whatever part of the
/// texture it shows (ImageVisual::uv; its slices are not followed). Also outside the texture:
/// compare with its size. nullopt when it shows none or has no size.
[[nodiscard]] std::optional<glm::vec2> pointOnTexture(flecs::entity shown, glm::vec2 point);

/// Registers UiTexture and ShowsUiTexture.
void registerUiTextureComponents(const flecs::world& world);

}  // namespace plum
