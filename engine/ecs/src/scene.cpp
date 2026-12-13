#include "engine/ecs/scene.hpp"

#include <cstdio>

#include "engine/core/profiling.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/render/affine2d.hpp"

namespace engine {
namespace {

// World singleton: where ImageVisual paths are loaded from.
struct ImageAssets {
  IImageCache* cache{};
};

// OnSet of ImageVisual: turns its path into a handle and fills in a default size.
void resolveImage(flecs::entity entity, ImageVisual& visual) {
  if (!visual.path.empty()) {
    const ImageAssets* assets = entity.world().try_get<ImageAssets>();
    if (assets == nullptr || assets->cache == nullptr) {
      std::fprintf(stderr, "ecs: no image cache registered, cannot load %s\n", visual.path.c_str());
      visual.image = {};
    } else {
      visual.image = assets->cache->load(visual.path);  // placeholder if missing
    }
  }
  if (visual.size == glm::vec2{0.0F} && visual.image) {
    visual.size = glm::vec2{visual.image.size()};
  }
}

void updateSubtree(flecs::entity entity, const glm::mat3& parent) {
  glm::mat3 world = parent;
  if (const Transform2D* local = entity.try_get<Transform2D>()) {
    world = parent * affine2D(local->position, local->rotation, local->scale);
    entity.set<WorldTransform2D>({world});
  }
  entity.children([&world](flecs::entity child) { updateSubtree(child, world); });
}

void submitSubtree(flecs::entity entity, const glm::mat3& parent, IRenderer& renderer) {
  if (entity.has<Hidden>()) {
    return;
  }
  const WorldTransform2D* own = entity.try_get<WorldTransform2D>();
  const glm::mat3& world = own != nullptr ? own->matrix : parent;
  const DrawOrder order = entity.has<DrawOrder>() ? entity.get<DrawOrder>() : DrawOrder{};

  // Layouted entities fill their LayoutRect from the origin (their top-left corner).
  const LayoutRect* rect = entity.try_get<LayoutRect>();
  if (const BoxVisual* box = entity.try_get<BoxVisual>()) {
    const glm::vec2 size = rect != nullptr ? rect->size : box->size;
    const glm::vec2 center = rect != nullptr ? size * 0.5F : localCenter(*box);
    renderer.drawBox({.center = center, .size = size, .color = box->color,
                      .layer = order.layer, .z = order.z, .transform = world});
  }
  if (const ImageVisual* image = entity.try_get<ImageVisual>()) {
    const glm::vec2 size = rect != nullptr ? rect->size : image->size;
    const glm::vec2 center = rect != nullptr ? size * 0.5F : localCenter(*image);
    renderer.drawImage({.image = image->image.id(), .center = center, .size = size,
                        .uv = image->uv, .tint = image->tint, .layer = order.layer,
                        .z = order.z, .transform = world});
  }
  if (const TextVisual* text = entity.try_get<TextVisual>()) {
    glm::vec2 pen{0.0F};
    if (rect != nullptr) {
      if (const auto font = renderer.fontData(text->font)) {
        pen.y = font->metrics.ascender * text->size;  // first baseline below the top
      }
    }
    renderer.drawText({.font = text->font, .utf8 = text->text, .position = pen,
                       .size = text->size, .color = text->color, .layer = order.layer,
                       .z = order.z, .transform = world});
  }
  entity.children([&](flecs::entity child) { submitSubtree(child, world, renderer); });
}

}  // namespace

void registerSceneComponents(flecs::world& world) {
  world.component<Transform2D>().add(flecs::With, flecs::OrderedChildren);
  world.component<WorldTransform2D>();
  world.component<DrawOrder>();
  world.component<BoxVisual>();
  world.component<ImageVisual>();
  world.component<ImageAssets>();
  world.observer<ImageVisual>("ResolveImageVisual").event(flecs::OnSet).each(resolveImage);
  world.component<TextVisual>();
  world.component<Hidden>();
}

void registerImageAssets(flecs::world& world, IImageCache& cache) {
  world.set<ImageAssets>({&cache});
}

void updateWorldTransforms(flecs::entity root) {
  ENGINE_ZONE_SCOPED;
  updateSubtree(root, glm::mat3{1.0F});
}

void submitDrawables(flecs::entity root, IRenderer& renderer) {
  ENGINE_ZONE_SCOPED;
  submitSubtree(root, glm::mat3{1.0F}, renderer);
}

void renderScene(flecs::entity root, IRenderer& renderer) {
  updateWorldTransforms(root);
  submitDrawables(root, renderer);
}

}  // namespace engine
