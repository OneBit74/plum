#include "engine/ecs/scroll.hpp"

#include <algorithm>
#include <optional>
#include <vector>

#include "engine/core/profiling.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/render/affine2d.hpp"

namespace engine {
namespace {

constexpr float kBarThickness = 4.0F;
constexpr float kBarInset = 2.0F;
constexpr float kMinThumb = 16.0F;

bool insideRect(const ClipRect& r, glm::vec2 p) {
  return p.x >= r.min.x && p.x < r.max.x && p.y >= r.min.y && p.y < r.max.y;
}

// Scroll containers under `point`, outermost first, following the same clipping as
// drawing (a container scrolled out of its parent's view cannot be hit).
void containersAt(flecs::entity entity, glm::vec2 point, const std::optional<ClipRect>& clip,
                  std::vector<flecs::entity>& out) {
  if (entity.has<Hidden>()) {
    return;
  }
  std::optional<ClipRect> childClip = clip;
  const LayoutRect* rect = entity.try_get<LayoutRect>();
  const WorldTransform2D* world = entity.try_get<WorldTransform2D>();
  if (entity.has<ScrollContainer>() && rect != nullptr && world != nullptr) {
    const ClipRect own = transformedBounds(world->matrix, glm::vec2{0.0F}, rect->size);
    childClip = clip ? intersect(*clip, own) : own;
    if (!insideRect(*childClip, point)) {
      return;  // nothing inside can be under the point
    }
    out.push_back(entity);
  }
  entity.children([&](flecs::entity child) { containersAt(child, point, childClip, out); });
}

// Scrolls one container so `lo`..`hi` (its local space, current offset applied) is in view.
void reveal(ScrollContainer& scroll, glm::vec2 lo, glm::vec2 hi) {
  for (int axis = 0; axis < 2; ++axis) {
    const bool enabled = axis == 0 ? scroll.horizontal : scroll.vertical;
    if (!enabled) {
      continue;
    }
    if (lo[axis] < 0.0F) {
      scroll.offset[axis] += lo[axis];
    } else if (hi[axis] > scroll.viewport[axis]) {
      // Bring the far edge in, but never push the near edge out.
      scroll.offset[axis] += std::min(hi[axis] - scroll.viewport[axis], lo[axis]);
    }
  }
  scroll.offset = glm::clamp(scroll.offset, glm::vec2{0.0F}, scroll.maxOffset());
}

}  // namespace

void registerScrollComponents(flecs::world& world) { world.component<ScrollContainer>(); }

std::optional<ClipRect> visibleClip(flecs::entity entity) {
  std::optional<ClipRect> clip;
  for (flecs::entity e = entity.parent(); e.is_valid(); e = e.parent()) {
    const LayoutRect* rect = e.try_get<LayoutRect>();
    const WorldTransform2D* world = e.try_get<WorldTransform2D>();
    if (e.has<ScrollContainer>() && rect != nullptr && world != nullptr) {
      const ClipRect bounds = transformedBounds(world->matrix, glm::vec2{0.0F}, rect->size);
      clip = clip ? intersect(*clip, bounds) : bounds;
    }
  }
  return clip;
}

glm::vec4 scrollbarThumb(const ScrollContainer& scroll, int axis) {
  const bool enabled = axis == 0 ? scroll.horizontal : scroll.vertical;
  if (!enabled || scroll.content[axis] <= scroll.viewport[axis] || scroll.viewport[axis] <= 0.0F) {
    return glm::vec4{0.0F};
  }
  const float track = scroll.viewport[axis] - (2.0F * kBarInset);
  const float length = std::clamp(track * scroll.viewport[axis] / scroll.content[axis], kMinThumb, track);
  const float range = scroll.maxOffset()[axis];
  const float position = kBarInset + (range > 0.0F ? (scroll.offset[axis] / range) * (track - length) : 0.0F);
  const int across = 1 - axis;
  glm::vec4 thumb;
  glm::vec2 origin;
  glm::vec2 size;
  origin[axis] = position;
  origin[across] = scroll.viewport[across] - kBarInset - kBarThickness;
  size[axis] = length;
  size[across] = kBarThickness;
  thumb = {origin, size};
  return thumb;
}

void ScrollInteraction::update(flecs::entity root, const PointerState& pointer,
                               flecs::entity focused) {
  ENGINE_ZONE_SCOPED;
  // Wheel: innermost container under the pointer that can still move that way.
  if (pointer.inside && pointer.wheel != glm::vec2{0.0F}) {
    std::vector<flecs::entity> chain;
    containersAt(root, pointer.position, std::nullopt, chain);
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
      ScrollContainer& scroll = it->ensure<ScrollContainer>();
      glm::vec2 delta = -pointer.wheel * scroll.wheelStep;
      if (!scroll.vertical && scroll.horizontal && delta.x == 0.0F) {
        delta.x = delta.y;  // a plain wheel scrolls horizontal-only containers sideways
      }
      const glm::vec2 before = scroll.offset;
      glm::vec2 after = before;
      if (scroll.horizontal) {
        after.x = std::clamp(before.x + delta.x, 0.0F, scroll.maxOffset().x);
      }
      if (scroll.vertical) {
        after.y = std::clamp(before.y + delta.y, 0.0F, scroll.maxOffset().y);
      }
      if (after != before) {
        scroll.offset = after;
        break;
      }
    }
  }

  // Focus moved: reveal the focused entity in every scroll container around it.
  const bool alive = focused.id() != 0 && focused.is_alive();
  if (alive && focused != lastFocused_) {
    const LayoutRect* rect = focused.try_get<LayoutRect>();
    const WorldTransform2D* world = focused.try_get<WorldTransform2D>();
    if (rect != nullptr && world != nullptr) {
      for (flecs::entity e = focused.parent(); e.is_valid(); e = e.parent()) {
        const WorldTransform2D* containerWorld = e.try_get<WorldTransform2D>();
        if (!e.has<ScrollContainer>() || containerWorld == nullptr) {
          continue;
        }
        const ClipRect local = transformedBounds(glm::inverse(containerWorld->matrix) * world->matrix,
                                                 glm::vec2{0.0F}, rect->size);
        reveal(e.ensure<ScrollContainer>(), local.min, local.max);
      }
    }
  }
  lastFocused_ = alive ? focused : flecs::entity{};
}

}  // namespace engine
