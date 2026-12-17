#include "engine/ecs/native_window.hpp"

#include "engine/ecs/components.hpp"
#include "engine/ecs/theme.hpp"

namespace engine {

flecs::entity makeNativeWindow(flecs::world world, const NativeWindow& window, const NativeWindowStyle& style) {
  return world.entity()
      .set<NativeWindow>(window)
      .set<Transform2D>({})
      // No LayoutItem: a layout root without one fills its window.
      .set<LayoutContainer>({.direction = LayoutDirection::Column, .padding = style.padding, .gap = style.gap,
                             .align = style.align})
      .set<BoxVisual>({})
      .set<Themed>({.box = ThemeColor::Window});
}

flecs::entity windowRootOf(flecs::entity entity) {
  flecs::entity e = entity;
  while (e.parent().id() != 0) {
    e = e.parent();
  }
  return e;
}

glm::vec2 viewportOf(flecs::entity entity) {
  const flecs::entity root = windowRootOf(entity);
  const WindowViewport* viewport = root.try_get<WindowViewport>();
  return viewport != nullptr ? viewport->size : glm::vec2{0.0F};
}

void registerNativeWindowComponents(flecs::world& world) {
  world.component<NativeWindow>();
  world.component<WindowViewport>();
}

}  // namespace engine
