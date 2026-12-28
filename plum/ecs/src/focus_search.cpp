// SPDX-License-Identifier: MPL-2.0
#include "focus_search.hpp"

#include <algorithm>
#include <limits>

#include "clipping.hpp"
#include "entity_tree_walk.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"

namespace plum::detail {
namespace {

bool alive(flecs::entity entity) { return entity.id() != 0 && entity.is_alive(); }

struct Axis {
  int along;   // 0: x, 1: y
  float sign;  // 1: right or down
};

Axis axisOf(FocusDirection direction) {
  const bool sideways = direction == FocusDirection::Left || direction == FocusDirection::Right;
  const bool on = direction == FocusDirection::Right || direction == FocusDirection::Down;
  return {.along = sideways ? 0 : 1, .sign = on ? 1.0F : -1.0F};
}

// What the entity covers in the window (turned ones: the upright rectangle around it).
std::optional<ClipRect> boundsOf(flecs::entity entity) {
  const std::optional<glm::vec4> area = focusArea(entity);
  const WorldTransform2D* world = entity.try_get<WorldTransform2D>();
  if (!area || world == nullptr) {
    return std::nullopt;
  }
  const glm::vec2 corner{*area};
  return transformedBounds(world->matrix, corner, corner + glm::vec2{area->z, area->w});
}

// How far `to` is from `from` that way; nullopt when it does not lie there.
std::optional<float> distanceTo(const ClipRect& from, const ClipRect& to, FocusDirection direction) {
  constexpr float kNoise = 0.5F;      // px: rounding is no direction
  constexpr float kDiagonal = 1.01F;  // a neighbour at 45 degrees is in both directions
  constexpr float kSteepest = 2.0F;   // further aside than this times the way ahead: elsewhere
  constexpr float kAside = 2.0F;      // a gap to the side counts more than one ahead
  constexpr float kOffCentre = 0.3F;
  const auto [axis, sign] = axisOf(direction);
  const int other = 1 - axis;
  const glm::vec2 step = ((to.min + to.max) - (from.min + from.max)) * 0.5F;
  const float along = step[axis] * sign;
  const float across = std::abs(step[other]);
  if (along <= kNoise) {
    return std::nullopt;
  }
  const float gap = sign > 0.0F ? to.min[axis] - from.max[axis] : from.min[axis] - to.max[axis];
  const float beside = std::max({0.0F, to.min[other] - from.max[other], from.min[other] - to.max[other]});
  if ((gap < -kNoise && across > along * kDiagonal) || beside > along * kSteepest) {
    return std::nullopt;
  }
  return std::max(gap, 0.0F) + (kAside * beside) + (kOffCentre * across);
}

// Whether something of `bounds` shows, as far as what clips `entity` below `scope` and not
// `from` says: controls scrolled away in another list are not next to anything.
bool shows(flecs::entity entity, ClipRect bounds, flecs::entity scope, flecs::entity from) {
  bool sliding = slidesUnder(entity);
  for (flecs::entity e = entity.parent(); alive(e) && e != scope; e = e.parent()) {
    const std::optional<glm::vec2> size = childClipSize(e, nullptr);  // as large as it will be: more of it comes into view
    const WorldTransform2D* world = e.try_get<WorldTransform2D>();
    if (size && world != nullptr && !isWithin(from, e)) {
      bounds = intersect(bounds, transformedBounds(world->matrix, childClipStart(e, sliding), *size));
    }
    sliding = slidesUnder(e) || (sliding && !size);
  }
  return !bounds.empty();
}

flecs::entity nearestIn(flecs::entity scope, flecs::entity from, const ClipRect& start, FocusDirection direction) {
  std::vector<flecs::entity> found;
  collectFocusable(scope, found);
  flecs::entity best;
  float shortest = std::numeric_limits<float>::infinity();
  for (const flecs::entity entity : found) {
    if (!isTabStop(entity, from) || isWithin(from, entity)) {  // itself or something around it
      continue;
    }
    const std::optional<ClipRect> bounds = boundsOf(entity);
    const std::optional<float> distance = bounds ? distanceTo(start, *bounds, direction) : std::nullopt;
    if (distance && *distance < shortest && shows(entity, *bounds, scope, from)) {
      best = entity;
      shortest = *distance;
    }
  }
  return best;
}

}  // namespace

void collectFocusable(flecs::entity entity, std::vector<flecs::entity>& out) {
  if (entity.has<Hidden>()) {
    return;
  }
  if (entity.has<Focusable>()) {
    out.push_back(entity);
  }
  entity.children([&](flecs::entity child) { collectFocusable(child, out); });
}

bool isTabStop(flecs::entity entity, flecs::entity focused) {
  if (entity.has<OutOfTabOrder>()) {
    return false;
  }
  if (entity.world().count<HoldsTabStops>() == 0) {
    return true;
  }
  for (flecs::entity e = entity.parent(); alive(e); e = e.parent()) {
    if (e.has<HoldsTabStops>() && (focused == e || !alive(focused) || !isWithin(focused, e))) {
      return false;
    }
  }
  return true;
}

std::optional<FocusInRow> focusInRows(flecs::entity container) {
  const flecs::world world = container.world().get_world();
  std::optional<FocusInRow> found;
  const auto look = [&](flecs::entity focused) {
    for (flecs::entity e = focused; !found && alive(e); e = e.parent()) {
      if (e.parent() == container) {
        std::vector<flecs::entity> controls;
        collectFocusable(e, controls);
        const auto at = std::ranges::find(controls, focused);
        found = FocusInRow{.row = e, .place = at != controls.end() ? static_cast<std::size_t>(at - controls.begin()) : 0};
      }
    }
  };
  if (const FocusRequest* request = world.try_get<FocusRequest>(); request != nullptr && request->pending) {
    look(request->target);
  } else {
    world.query_builder().with<Focused>().build().each(look);  // each window has one
  }
  return found;
}

flecs::entity requestFocusInRow(flecs::entity row, std::size_t place) {
  std::vector<flecs::entity> controls;
  collectFocusable(row, controls);
  if (controls.empty()) {
    return {};
  }
  const flecs::entity target = controls[std::min(place, controls.size() - 1)];
  requestFocus(row.world(), target);
  requestFrame(row.world());  // the FocusManager's next update moves it
  return target;
}

std::optional<glm::vec4> focusArea(flecs::entity entity) {
  if (const std::optional<glm::vec2> size = seenSize(entity)) {
    return glm::vec4{0.0F, 0.0F, *size};
  }
  if (const BoxVisual* box = entity.try_get<BoxVisual>()) {
    return glm::vec4{localCenter(*box) - (box->size * 0.5F), box->size};
  }
  if (const ImageVisual* image = entity.try_get<ImageVisual>()) {
    return glm::vec4{localCenter(*image) - (image->size * 0.5F), image->size};
  }
  return std::nullopt;
}

flecs::entity firstVisibleFocusable(flecs::entity top) {
  std::vector<flecs::entity> found;
  collectFocusable(top, found);
  std::erase_if(found, [](flecs::entity e) { return !isTabStop(e, {}); });
  const auto shown = std::ranges::find_if(found, [top](flecs::entity e) {
    const std::optional<ClipRect> bounds = boundsOf(e);
    return bounds && shows(e, *bounds, top, {});
  });
  return shown != found.end() ? *shown : (found.empty() ? flecs::entity{} : found.front());
}

FocusStep stepFocus(flecs::entity top, flecs::entity from, FocusDirection direction) {
  const std::optional<ClipRect> start = boundsOf(from);
  if (!start) {
    return {};
  }
  const auto [axis, sign] = axisOf(direction);
  glm::vec2 steps{0.0F};
  steps[axis] = sign;
  for (flecs::entity scope = from.parent(); alive(scope); scope = scope.parent()) {
    const bool scrolls = scope.has<ScrollContainer>();
    if (!scrolls && !scope.has<StackingContext>() && scope != top) {
      continue;
    }
    if (const flecs::entity target = nearestIn(scope, from, *start, direction); target.is_valid()) {
      return {.target = target};
    }
    if (scrolls && scrollBySteps(scope, steps)) {
      return {.target = {}, .scrolled = true};
    }
    if (scope == top) {
      break;
    }
  }
  return {};
}

}  // namespace plum::detail
