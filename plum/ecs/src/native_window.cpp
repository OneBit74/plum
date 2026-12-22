// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/native_window.hpp"

#include "plum/ecs/components.hpp"
#include "plum/ecs/theme.hpp"

namespace plum {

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

glm::vec2 toScreen(flecs::entity entity, glm::vec2 point) {
  const WindowViewport* viewport = windowRootOf(entity).try_get<WindowViewport>();
  return viewport != nullptr ? viewport->screenOrigin + (point * viewport->screenScale) : point;
}

glm::vec2 fromScreen(flecs::entity windowRoot, glm::vec2 screen) {
  const WindowViewport* viewport = windowRoot.try_get<WindowViewport>();
  return viewport != nullptr ? (screen - viewport->screenOrigin) / viewport->screenScale : screen;
}

void registerNativeWindowComponents(flecs::world& world) {
  world.component<NativeWindow>();
  world.component<WindowViewport>();
  world.component<InCanvasWindow>();
}

}  // namespace plum
