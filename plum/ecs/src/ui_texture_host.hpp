// SPDX-License-Identifier: MPL-2.0
// Internal: the texture surfaces of UiTexture entities, with the input state of each. UiSystem
// owns one (NativeWindowHost does the same for windows).
#pragma once

#include <map>
#include <memory>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/assets/image_cache.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/ui_texture.hpp"
#include "plum/platform/window.hpp"
#include "plum/render/renderer.hpp"

namespace plum::detail {

class UiTextureHost {
 public:
  struct Input {
    PointerState pointer;
    std::vector<InputEvent> events;
  };
  struct Texture {
    TextureSurface target;
    UiTexture applied;  // what it was last made for
    ImageHandle image;  // empty: it could not be made
    std::unique_ptr<WindowInput> input;
    Input sent;     // for the next update
    Input current;  // of this one
  };

  /// Makes and frees textures as UiTexture entities come and go, and puts their images into
  /// the entities that show them.
  void sync(const flecs::world& world, IRenderer& renderer);

  /// Calls `visit(entity, texture)` for each texture whose entity is alive.
  template <typename F>
  void each(const flecs::world& world, const F& visit) {
    for (auto& [id, texture] : textures_) {
      if (const flecs::entity entity = world.entity(id); texture.image && entity.is_alive()) {
        visit(entity, texture);
      }
    }
  }
  [[nodiscard]] const Texture* find(flecs::entity entity) const;
  /// Input for the next update (nothing before the texture's first one).
  void send(flecs::entity entity, Input input);

  /// Each texture's scene into its surface; then the surface before is current again.
  void draw(const flecs::world& world, IRenderer& renderer);

 private:
  std::map<flecs::entity_t, Texture> textures_;  // by UiTexture entity
};

}  // namespace plum::detail
