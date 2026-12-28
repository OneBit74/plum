// SPDX-License-Identifier: MPL-2.0
// ReorderableChildren and ResizeHandle.
#include "widget_parts.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>

#include "plum/core/profiling.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/text/utf8.hpp"

namespace plum {

using namespace detail;  // the shared helpers and per-type steps (widget_parts.hpp)

namespace detail {

void setUpReorderItem(flecs::entity container, flecs::entity item, const std::string& kind) {
  item.set<Draggable>({.dropKind = kind}).set<DropTarget>({.accepts = kind}).add<ReorderItem>();
  item.observe<Drop>([item, container](Drop& drop) {
    const std::optional<glm::vec2> size = seenSize(item);
    const LayoutContainer* layout = container.try_get<LayoutContainer>();
    if (!size || !alive(drop.dragged) || drop.dragged.parent() != container) {
      return;
    }
    const int axis = layout != nullptr && layout->direction == LayoutDirection::Row ? 0 : 1;
    if (drop.local[axis] < (*size)[axis] * 0.5F) {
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
  if (const ResizeHandle& resize = handle.get<ResizeHandle>(); !handle.has<PointerCursor>()) {
    handle.set<PointerCursor>({!resize.vertical     ? PointerShape::ResizeHorizontal
                               : !resize.horizontal ? PointerShape::ResizeVertical
                                                    : PointerShape::ResizeDownRight});
  }
  handle.set<Draggable>({.threshold = 0.0F}).add<Floating>().add<HandleReady>();
  handle.observe<DragMove>([handle](DragMove& move) {
    if (!handle.has<ResizeHandle>()) {
      return;
    }
    const ResizeHandle& resize = handle.get<ResizeHandle>();
    const flecs::entity target = handleTarget(handle, resize);
    if (!alive(target)) {
      return;
    }
    const LayoutRect* rect = target.try_get<LayoutRect>();
    const glm::vec2 floor = glm::max(resize.min, rect != nullptr ? rect->contentMin : glm::vec2{0.0F});
    const glm::vec2 wanted = glm::clamp(move.position + resize.size, floor, glm::max(resize.max, floor));
    skipLayoutTransitions(target.world());  // it stays under the pointer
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

}  // namespace plum
