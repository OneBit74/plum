// SPDX-License-Identifier: MPL-2.0
#include "in_page_windows.hpp"

#include <algorithm>
#include <cstdint>
#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"
#include "widgets/widget_parts.hpp"

namespace plum::detail {
namespace {

void showInPage(flecs::entity root, flecs::entity window, int count, glm::vec2 viewport) {
  // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): what it refers to moves
  const NativeWindow config = window.get<NativeWindow>();
  glm::vec2 at = config.position ? fromScreen(root, *config.position)
                                 : glm::vec2{40.0F + (30.0F * static_cast<float>(count))};
  // At least kInCanvasVisible of it inside the page (a place saved in a larger window).
  constexpr float kInCanvasVisible = 48.0F;
  if (viewport.x > 0.0F && viewport.y > 0.0F) {
    at = glm::clamp(at, glm::vec2{0.0F}, glm::max(viewport - kInCanvasVisible, glm::vec2{0.0F}));
  }
  const flecs::world world = root.world();
  // In front of everything, as an OS window opens: on the highest layer in use (set before
  // the StackingContext, whose new order then puts it in front on that layer).
  std::uint8_t highest = 0;
  world.each([&](const DrawOrder& order) { highest = std::max(highest, order.layer); });
  window.child_of(root)
      .set<Transform2D>({.position = at})
      .set<DrawOrder>({.layer = highest})
      // `size` as an OS window's, with the title row inside it (at least the content's
      // minimum, as layout keeps every container).
      .set<LayoutItem>({SizeRule::fixed(config.size.x), SizeRule::fixed(config.size.y)})
      .set<Themed>({.box = ThemeColor::Window, .border = ThemeColor::Border, .radius = ThemeRadius::Window})
      .set<BorderVisual>({.width = 1.0F})
      .set<ShadowVisual>({})
      .set<Draggable>({})  // by its background and title (its controls keep their presses)
      .set<StackingContext>({});
  // A title row first: the title and a close button that asks like an OS window's.
  const flecs::entity row = world.entity().child_of(window).add<WidgetPart>().set<LayoutContainer>(
      {.direction = LayoutDirection::Row, .gap = 6, .align = LayoutAlign::Center});
  const flecs::entity title = makeLabel(row, config.title, themeOf(world).smallTextSize, ThemeColor::TextDim).add<WidgetPart>();
  const flecs::entity close = makeButton(row, "\u00d7", {.role = ThemeColor::Surface, .padding = {6.0F, 0.0F, 6.0F, 0.0F}}).add<WidgetPart>();
  close.ensure<LayoutItem>().pushToEnd = true;
  close.observe<Click>([window](Click& click) {
    click.handled = true;
    window.emit<CloseRequested>({.reason = CloseReason::WindowButton});
    requestClosingDetachedTabs(window);
  });
  flecs::entity first;
  window.children([&](flecs::entity c) {
    if (!first.is_valid() && c != row && c.has<Transform2D>()) {
      first = c;
    }
  });
  if (first.is_valid()) {
    placeBefore(row, first);
  }
  // In the corner, within the window's padding and in front of what is added later.
  flecs::entity grip;
  if (config.resizable) {
    grip = spawn(window, ResizeHandle{.vertical = true}, DrawOrder{.z = 1.0F}).add<WidgetPart>();
  }
  window.set<InCanvasWindow>({.title = title, .close = close, .grip = grip, .position = config.position, .size = config.size});
}

}  // namespace

void syncInPageWindows(flecs::entity root, glm::vec2 viewport) {
  const flecs::world world = root.world();
  // The title follows the component.
  std::vector<flecs::entity> fresh;
  std::vector<flecs::entity> shownWindows;
  world.each([&](flecs::entity entity, const NativeWindow&) {
    (entity.has<InCanvasWindow>() ? shownWindows : fresh).push_back(entity);
  });
  const int shown = static_cast<int>(shownWindows.size());
  for (const flecs::entity entity : shownWindows) {
    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): what it refers to moves
    const NativeWindow config = entity.get<NativeWindow>();
    InCanvasWindow& inCanvas = entity.ensure<InCanvasWindow>();
    if (inCanvas.title.is_alive() && inCanvas.title.get<TextVisual>().text != config.title) {
      setLabel(inCanvas.title, config.title);
    }
    // Resized by code: the window follows; by its grip: `size` follows.
    if (config.size != inCanvas.size) {
      inCanvas.size = config.size;
      LayoutItem& resized = entity.ensure<LayoutItem>();
      resized.width = SizeRule::fixed(config.size.x);
      resized.height = SizeRule::fixed(config.size.y);
      entity.modified<LayoutItem>();
    } else if (const LayoutItem* item = entity.try_get<LayoutItem>(); item != nullptr) {
      if (const glm::vec2 dragged{item->width.value, item->height.value}; dragged != inCanvas.size) {
        inCanvas.size = dragged;
        entity.ensure<NativeWindow>().size = dragged;
      }
    }
    // Moved by code: the window follows; dragged by the user: `position` follows.
    if (config.position && config.position != inCanvas.position) {
      inCanvas.position = config.position;
      entity.ensure<Transform2D>().position = fromScreen(root, *config.position);
    } else if (const Transform2D* transform = entity.try_get<Transform2D>(); transform != nullptr) {
      const glm::vec2 screen = toScreen(root, transform->position);
      if (screen != inCanvas.position) {
        inCanvas.position = screen;
        entity.ensure<NativeWindow>().position = screen;
      }
    }
  }
  int count = shown;
  for (const flecs::entity entity : fresh) {
    showInPage(root, entity, count++, viewport);
  }
}

}  // namespace plum::detail
