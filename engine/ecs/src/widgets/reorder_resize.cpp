// ReorderableChildren and ResizeHandle.
#include "widget_parts.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "engine/core/profiling.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/text_field.hpp"
#include "engine/ecs/theme.hpp"
#include "engine/render/affine2d.hpp"
#include "engine/text/utf8.hpp"

namespace engine {

using namespace detail;  // the shared helpers and per-type steps (widget_parts.hpp)

namespace detail {

void setUpReorderItem(flecs::entity container, flecs::entity item, const std::string& kind) {
  item.set<Draggable>({.dropKind = kind}).set<DropTarget>({.accepts = kind}).add<ReorderItem>();
  item.observe<Drop>([item, container](Drop& drop) {
    const LayoutRect* rect = item.try_get<LayoutRect>();
    const LayoutContainer* layout = container.try_get<LayoutContainer>();
    if (rect == nullptr || !alive(drop.dragged) || drop.dragged.parent() != container) {
      return;
    }
    const int axis = layout != nullptr && layout->direction == LayoutDirection::Row ? 0 : 1;
    if (drop.local[axis] < rect->size[axis] * 0.5F) {
      placeBefore(drop.dragged, item);
    } else {
      placeAfter(drop.dragged, item);
    }
    container.emit<Reordered>({drop.dragged});
  });
}
}  // namespace detail

namespace {

flecs::entity handleTarget(flecs::entity handle, const ResizeHandle& resize) {
  return alive(resize.target) ? resize.target : handle.parent();
}
}  // namespace

namespace detail {

void setUpHandle(flecs::entity handle) {
  if (!handle.has<BoxVisual>()) {
    handle.set<BoxVisual>({}).set<Themed>({.box = ThemeColor::Border});
  }
  handle.set<Draggable>({.threshold = 0.0F}).add<Floating>().add<HandleReady>();
  handle.observe<DragMove>([handle](DragMove& move) {
    const ResizeHandle& resize = handle.get<ResizeHandle>();
    const flecs::entity target = handleTarget(handle, resize);
    if (!alive(target)) {
      return;
    }
    const LayoutRect* rect = target.try_get<LayoutRect>();
    const glm::vec2 floor = glm::max(resize.min, rect != nullptr ? rect->contentMin : glm::vec2{0.0F});
    const glm::vec2 wanted = glm::clamp(move.position + resize.size, floor, glm::max(resize.max, floor));
    LayoutItem& item = target.ensure<LayoutItem>();
    if (resize.horizontal) {
      item.width = SizeRule::fixed(wanted.x);
    }
    if (resize.vertical) {
      item.height = SizeRule::fixed(wanted.y);
    }
    target.modified<LayoutItem>();
  });
}

void placeHandle(flecs::entity handle, const ResizeHandle& resize) {
  const flecs::entity target = handleTarget(handle, resize);
  const LayoutRect* rect = alive(target) ? target.try_get<LayoutRect>() : nullptr;
  if (rect == nullptr || handle.has<Dragging>()) {
    return;  // while dragged it follows the pointer
  }
  handle.ensure<Transform2D>().position = rect->size - resize.size;
  // The grip sits in the target's bottom-right corner: round that corner like the target's,
  // so the grip does not poke out of a rounded window.
  const float corner = std::min(fitCornerRadii(rect->size, cornerRadiiOf(target)).z, resize.size);
  BoxVisual& box = handle.ensure<BoxVisual>();
  box.size = glm::vec2{resize.size};
  box.pivot = glm::vec2{0.0F};
  box.cornerRadii = {0.0F, 0.0F, corner, 0.0F};
}
}  // namespace detail

}  // namespace engine
