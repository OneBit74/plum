#include "engine/ecs/scene.hpp"

#include "engine/core/profiling.hpp"
#include "engine/ecs/components.hpp"
#include "engine/render/affine2d.hpp"

namespace engine {
namespace {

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

  if (const BoxVisual* box = entity.try_get<BoxVisual>()) {
    renderer.drawBox({.center = localCenter(*box), .size = box->size, .color = box->color,
                      .layer = order.layer, .z = order.z, .transform = world});
  }
  if (const ImageVisual* image = entity.try_get<ImageVisual>()) {
    renderer.drawImage({.image = image->image.id(), .center = localCenter(*image), .size = image->size,
                        .uv = image->uv, .tint = image->tint, .layer = order.layer,
                        .z = order.z, .transform = world});
  }
  if (const TextVisual* text = entity.try_get<TextVisual>()) {
    renderer.drawText({.font = text->font, .utf8 = text->text, .size = text->size,
                       .color = text->color, .layer = order.layer, .z = order.z,
                       .transform = world});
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
  world.component<TextVisual>();
  world.component<Hidden>();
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
