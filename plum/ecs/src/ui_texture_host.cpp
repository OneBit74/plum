// SPDX-License-Identifier: MPL-2.0
#include "ui_texture_host.hpp"

#include <exception>
#include <utility>

#include "plum/ecs/components.hpp"
#include "plum/core/message.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/scene.hpp"
#include "surface_scope.hpp"

namespace plum::detail {
namespace {

float scaleOf(const UiTexture& texture) { return texture.contentScale > 0.0F ? texture.contentScale : 1.0F; }

FramebufferSize pixelsOf(const UiTexture& texture) {
  const glm::vec2 pixels = glm::max(glm::round(texture.size * scaleOf(texture)), glm::vec2{1.0F});
  return {static_cast<int>(pixels.x), static_cast<int>(pixels.y)};
}

glm::uvec2 imageSizeOf(const UiTexture& texture) { return glm::uvec2{glm::max(glm::round(texture.size), glm::vec2{1.0F})}; }

}  // namespace

void UiTextureHost::sync(const flecs::world& world, IRenderer& renderer) {
  if (textures_.empty() && world.count<UiTexture>() == 0) {
    return;
  }
  for (auto it = textures_.begin(); it != textures_.end();) {
    const flecs::entity entity = world.entity(it->first);
    if (entity.is_alive() && entity.has<UiTexture>()) {
      ++it;
      continue;
    }
    if (it->second.image) {
      renderer.removeSurface(it->second.target.surface);
    }
    it = textures_.erase(it);
  }
  world.each([&](flecs::entity entity, const UiTexture& wanted) {
    Texture& texture = textures_[entity.id()];
    const bool isNew = texture.input == nullptr;
    if (isNew) {
      texture.input = std::make_unique<WindowInput>();
    } else if (texture.applied.size == wanted.size && texture.applied.contentScale == wanted.contentScale) {
      return;
    }
    texture.applied = wanted;
    if (!texture.image) {
      try {
        texture.target = renderer.addTextureSurface(pixelsOf(wanted));
      } catch (const std::exception& error) {
        detail::say(MessageLevel::Warning, "ecs", "no texture for a UiTexture: %s", error.what());
        return;  // tried again when its size changes
      }
    }
    texture.image = ImageHandle::borrowed(texture.target.image, imageSizeOf(wanted));
  });
  std::vector<std::pair<flecs::entity, ImageHandle>> changed;
  world.each([&](flecs::entity entity, const ShowsUiTexture& shows, const ImageVisual& visual) {
    const Texture* texture = shows.texture.id() != 0 ? find(shows.texture) : nullptr;
    const ImageHandle image = texture != nullptr ? texture->image : ImageHandle{};
    if (visual.image != image) {
      changed.emplace_back(entity, image);
    }
  });
  for (auto& [entity, image] : changed) {
    entity.ensure<ImageVisual>().image = std::move(image);
    entity.modified<ImageVisual>();  // its default size
  }
}

const UiTextureHost::Texture* UiTextureHost::find(flecs::entity entity) const {
  const auto it = textures_.find(entity.id());
  return it != textures_.end() ? &it->second : nullptr;
}

void UiTextureHost::send(flecs::entity entity, Input input) {
  if (const auto it = textures_.find(entity.id()); it != textures_.end()) {
    it->second.sent = std::move(input);
  }
}

void UiTextureHost::draw(const flecs::world& world, IRenderer& renderer) {
  if (textures_.empty()) {
    return;
  }
  const SurfaceScope before(renderer);
  each(world, [&renderer](flecs::entity entity, Texture& texture) {
    renderer.beginSurface(texture.target.surface, pixelsOf(texture.applied), scaleOf(texture.applied));
    submitDrawables(entity, renderer);
  });
}

}  // namespace plum::detail
