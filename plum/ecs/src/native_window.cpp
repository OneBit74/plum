// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/native_window.hpp"

#include "plum/ecs/components.hpp"
#include "plum/ecs/theme.hpp"

namespace plum {

flecs::entity makeNativeWindow(const flecs::world& world, const NativeWindow& window, const NativeWindowStyle& style) {
  return world.entity()
      .set<NativeWindow>(window)
      .set<Transform2D>({})
      // No LayoutItem: a layout root without one fills its window.
      .set<LayoutContainer>({.direction = LayoutDirection::Column, .padding = style.padding, .gap = style.gap,
                             .align = style.align})
      .set<BoxVisual>({})
      .set<Themed>({.box = ThemeColor::Window});
}

void registerNativeWindowComponents(flecs::world& world) {
  world.component<NativeWindow>();
  world.component<WindowViewport>();
  world.component<InCanvasWindow>();
}

}  // namespace plum
