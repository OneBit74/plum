// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/ui_texture.hpp"

#include "describe.hpp"
#include "entity_tree_walk.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"

namespace plum {

std::optional<glm::vec2> pointOnTexture(flecs::entity shown, glm::vec2 point) {
  const ShowsUiTexture* shows = shown.try_get<ShowsUiTexture>();
  const ImageVisual* image = shown.try_get<ImageVisual>();
  if (shows == nullptr || image == nullptr || shows->texture.id() == 0 || !shows->texture.is_alive()) {
    return std::nullopt;
  }
  const UiTexture* texture = shows->texture.try_get<UiTexture>();
  const std::optional<glm::vec2> laidOut = seenSize(shown);  // the image fills it
  const glm::vec2 size = laidOut.value_or(image->size);
  const glm::vec2 topLeft = laidOut ? glm::vec2{0.0F} : localCenter(*image) - (size * 0.5F);
  const std::optional<glm::vec2> local = detail::toLocal(shown, point);
  if (texture == nullptr || !local || size.x <= 0.0F || size.y <= 0.0F) {
    return std::nullopt;
  }
  const glm::vec2 from{image->uv.x, image->uv.y};
  const glm::vec2 to{image->uv.z, image->uv.w};
  return glm::mix(from, to, (*local - topLeft) / size) * texture->size;
}

void registerUiTextureComponents(const flecs::world& world) {
  world.component<UiTexture>();
  world.component<ShowsUiTexture>().add(flecs::With, world.component<ImageVisual>());
}

void detail::describeUiTextures(const flecs::world& world) {
  as<UiTexture>(world, kEditable)
      .member(&UiTexture::size, "size")
      .member(&UiTexture::contentScale, "contentScale");
  as<ShowsUiTexture>(world, kEditable).member(&ShowsUiTexture::texture, "texture");
  inGroup<UiTexture>(world, ComponentGroup::PopupsAndWindows);
  inGroup<ShowsUiTexture>(world, ComponentGroup::Visuals);
}

}  // namespace plum
