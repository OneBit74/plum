// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/native_window.hpp"

#include "describe.hpp"
#include "plum/ecs/advanced.hpp"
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

void registerNativeWindowComponents(const flecs::world& world) {
  world.component<NativeWindow>();
  world.component<WindowViewport>();
  world.component<InCanvasWindow>();
}

void detail::describeNativeWindows(const flecs::world& world) {
  as<NativeWindow>(world, kEditable)
      .member(&NativeWindow::title, "title")
      .member(&NativeWindow::size, "size")
      .member(&NativeWindow::position, "position")
      .member(&NativeWindow::resizable, "resizable")
      .member(&NativeWindow::decorated, "decorated")
      .member(&NativeWindow::floating, "floating")
      .member(&NativeWindow::ownedByMain, "ownedByMain")
      .member(&NativeWindow::maximized, "maximized")
      .member(&NativeWindow::fullscreen, "fullscreen");
  as<InCanvasWindow>(world, kComputed)
      .member(&InCanvasWindow::title, "title")
      .member(&InCanvasWindow::close, "close")
      .member(&InCanvasWindow::grip, "grip")
      .member(&InCanvasWindow::position, "position")
      .member(&InCanvasWindow::size, "size");
  inGroup<NativeWindow>(world, ComponentGroup::PopupsAndWindows);
}

}  // namespace plum
