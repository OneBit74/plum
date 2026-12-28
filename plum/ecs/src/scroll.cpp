// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/scroll.hpp"

#include "clipping.hpp"
#include "entity_tree_walk.hpp"
#include "focus_search.hpp"
#include "layout_transition.hpp"
#include "scroll_parts.hpp"
#include "text_field_parts.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "plum/core/profiling.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/window_viewport.hpp"
#include "plum/render/affine2d.hpp"

namespace plum {
namespace {

// Where the pointer is for a container at scale 0: far outside.
constexpr glm::vec2 kNowhere{-1e9F};
constexpr float kBarThickness = 4.0F;
constexpr float kActiveBarThickness = 8.0F;  // hovered or dragged
constexpr float kBarInset = 2.0F;
constexpr float kMinThumb = 16.0F;
constexpr float kTrackWidth = 12.0F;         // hit strip along the edge
constexpr float kBarZ = 1000.0F;             // above the container's content
constexpr float kSmoothRate = 18.0F;         // 1/s: about 95% of the way in 0.17 s
// A held arrow key: from one step a repeat to kHeldFastest of them.
constexpr float kHeldSlow = 0.6F;            // s after the press: still one step
constexpr float kHeldFast = 2.6F;            // s after the press: full speed
constexpr float kHeldFastest = 4.0F;
constexpr float kAutoScrollEdge = 16.0F;     // starts this far inside the edge
constexpr float kAutoScrollSpeed = 12.0F;    // px/s per px past that line
constexpr float kAutoScrollMaxDistance = 100.0F;

bool alive(flecs::entity e) { return e.id() != 0 && e.is_alive(); }

bool axisEnabled(const ScrollContainer& scroll, int axis) {
  return axis == 0 ? scroll.horizontal : scroll.vertical;
}

// Scroll containers under `point`, outermost first, following the same clipping as
// drawing and picking: every clipping container on the way down must contain the point,
// tested in its own coordinates (turned containers and rounded corners exactly), so a
// container scrolled out of its parent's view, or a point beside a turned list, finds none.
// `moving`: what is on its way to another size. `covered`: the point is on what is pinned in the
// container around (PinnedArea).
void containersAt(flecs::entity entity, glm::vec2 point, std::vector<flecs::entity>& out, const detail::LayoutTransitions* moving,
                  bool covered = false) {
  if (entity.has<Hidden>() || (covered && detail::slidesUnder(entity))) {
    return;
  }
  const WorldTransform2D* world = entity.try_get<WorldTransform2D>();
  if (const std::optional<glm::vec2> size = world != nullptr ? detail::childClipSize(entity, moving) : std::nullopt) {
    if (!detail::containerClip(world->matrix, glm::vec2{0.0F}, *size, cornerRadiiOf(entity)).contains(point)) {
      return;  // nothing inside can be under the point
    }
    if (entity.has<ScrollContainer>()) {
      out.push_back(entity);
    }
    covered = entity.has<detail::PinnedArea>() &&
              !detail::containerClip(world->matrix, detail::childClipStart(entity, true), *size).contains(point);
  } else if (world != nullptr && detail::notYetShown(moving, entity, world->matrix, point)) {
    return;
  }
  entity.children([&](flecs::entity child) { containersAt(child, point, out, moving, covered); });
}

// Scroll containers around `entity` (itself included), innermost first.
std::vector<flecs::entity> containersAround(flecs::entity entity) {
  std::vector<flecs::entity> out;
  for (flecs::entity e = entity; e.is_valid(); e = e.parent()) {
    if (e.has<ScrollContainer>()) {
      out.push_back(e);
    }
  }
  return out;
}

bool isArrow(Key key) { return key == Key::Left || key == Key::Right || key == Key::Up || key == Key::Down; }

// Whether `entity` is in something tagged `Tag`: a widget that goes its own way by some of the
// scrolling keys.
template <typename Tag>
bool isInside(flecs::entity entity) {
  for (flecs::entity e = entity; alive(e); e = e.parent()) {
    if (e.has<Tag>()) {
      return true;
    }
  }
  return false;
}

// Whether a widget `entity` is in uses a scrolling key itself.
bool takenByWidget(flecs::entity entity, Key key) {
  for (flecs::entity e = entity; alive(e); e = e.parent()) {
    if (const Adjustable* own = e.try_get<Adjustable>()) {
      const std::optional<LocalArrow> arrow = localArrow(e, key);
      if (!arrow || (arrow->axis == 0 ? own->horizontal : own->vertical)) {
        return true;
      }
    }
    if (const auto* takes = e.try_get<detail::TakesScrollKeys>()) {
      const bool sideways = key == Key::Left || key == Key::Right;
      if (sideways ? takes->leftRight : isArrow(key) ? takes->upDown
                                                     : takes->others) {
        return true;
      }
    }
  }
  return false;
}

// Moves the offset (or, when smoothing, the animation target) to `destination`, clamped.
// Returns whether anything changed.
bool scrollTo(const ScrollContainer& scroll, ScrollState& state, glm::vec2 destination, bool smooth) {
  const glm::vec2 before = state.destination();
  glm::vec2 after = glm::clamp(destination, glm::vec2{0.0F}, state.maxOffset());
  for (int axis = 0; axis < 2; ++axis) {
    if (!axisEnabled(scroll, axis)) {
      after[axis] = before[axis];
    }
  }
  if (after == before) {
    return false;
  }
  if (smooth && scroll.smooth) {
    state.target = after;
    state.animating = true;
  } else {
    state.offset = after;
    state.animating = false;
  }
  return true;
}

// Scrolls the innermost container of `chain` (innermost first) that can move by `delta`.
void scrollChain(const std::vector<flecs::entity>& chain, glm::vec2 delta, bool smooth) {
  for (const flecs::entity e : chain) {
    const ScrollContainer& scroll = e.get<ScrollContainer>();
    ScrollState& state = e.ensure<ScrollState>();
    if (scrollTo(scroll, state, state.destination() + delta, smooth)) {
      e.modified<ScrollState>();
      return;
    }
  }
}

// How far `lo`..`hi` (container-local, current offset applied) is from being in view, which begins
// at `start` (after what is pinned).
glm::vec2 revealDelta(const ScrollContainer& scroll, const ScrollState& state, glm::vec2 lo, glm::vec2 hi, glm::vec2 start) {
  glm::vec2 delta{0.0F};
  for (int axis = 0; axis < 2; ++axis) {
    if (!axisEnabled(scroll, axis)) {
      continue;
    }
    if (lo[axis] < start[axis] && hi[axis] >= state.viewport[axis] - 0.5F) {
      continue;  // larger than the view and filling it: no other part is better (as in CSS)
    }
    if (lo[axis] < start[axis]) {
      delta[axis] = lo[axis] - start[axis];
    } else if (hi[axis] > state.viewport[axis]) {
      // Bring the far edge in, but never push the near edge out.
      delta[axis] = std::min(hi[axis] - state.viewport[axis], lo[axis] - start[axis]);
    }
  }
  return delta;
}

flecs::entity trackOf(flecs::entity container, int axis) {
  flecs::entity found;
  container.children([&](flecs::entity child) {
    if (const ScrollbarTrack* track = child.try_get<ScrollbarTrack>(); track != nullptr && track->axis == axis) {
      found = child;
    }
  });
  return found;
}

float pageSize(const ScrollContainer& scroll, const ScrollState& state, int axis) {
  return std::max(state.viewport[axis] * 0.875F, state.viewport[axis] - scroll.wheelStep);
}

// Thumb length and the distance it can travel, along `axis`.
struct ThumbTravel {
  float start;   // thumb start at offset 0
  float travel;  // track - length
};

ThumbTravel thumbTravel(const ScrollContainer& scroll, const ScrollState& state, int axis) {
  const glm::vec4 thumb = scrollbarThumb(scroll, state, axis);
  const float length = axis == 0 ? thumb.z : thumb.w;
  return {kBarInset, state.viewport[axis] - (2.0F * kBarInset) - length};
}

}  // namespace

void scrollIntoView(flecs::entity entity) {
  if (!entity.is_alive()) {
    return;
  }
  entity.add<ScrollIntoView>();
  requestFrame(entity.world());
}

void registerScrollComponents(const flecs::world& world) {
  world.component<ScrollContainer>()
      .add<MakesParts>()  // its scrollbar tracks
      .add(flecs::With, world.component<ScrollState>());
  world.component<ScrollIntoView>();
  world.component<detail::ScrollsAtEdges>();
  world.component<detail::FingerDrags>();
  world.component<detail::TakesScrollKeys>();
  world.component<detail::FollowsScroll>();
  world.component<detail::PinnedArea>();
  world.component<detail::SlidesUnder>();
  world.component<ScrollbarTrack>();
  // Every scroll container gets its two scrollbar tracks as children; layout places them.
  world.observer().with<ScrollContainer>().event(flecs::OnAdd).each([](flecs::entity container) {
    for (int axis = 0; axis < 2; ++axis) {
      container.world()
          .entity()
          .child_of(container)
          .add<WidgetPart>()
          .set<ScrollbarTrack>({axis})
          .add<Floating>()
          .set<Transform2D>({})
          .set<BoxVisual>({.color = glm::vec4{0.0F}, .pivot = glm::vec2{0.0F}})
          .add<Interactive>()
          .add<Hidden>();
    }
  });
  world.observer().with<ScrollContainer>().event(flecs::OnRemove).each([](flecs::entity container) {
    // When the container itself is deleted, flecs deletes its children anyway.
    container.children([](flecs::entity child) {
      if (child.has<ScrollbarTrack>()) {
        child.destruct();
      }
    });
  });
}

namespace detail {

std::vector<flecs::entity> scrollersAt(flecs::entity root, glm::vec2 point) {
  std::vector<flecs::entity> chain;
  containersAt(root, point, chain, detail::runningTransitions(root.world()));
  std::reverse(chain.begin(), chain.end());
  // Only containers in the window (stacking context) in front at the point: a panel
  // over a list keeps the wheel from scrolling the list behind it.
  // Behind a modal (pickTopmost finds nothing there) nothing scrolls.
  const flecs::entity topmost = pickTopmost(root, point);
  // Allowed: containers in the same window as what is in front, and containers the
  // front window sits in (a nested window inside an outer window's list chains to it).
  const flecs::entity front = nearestStackingContext(topmost);
  const flecs::entity modal = activeModal(root);
  const auto around = [&](flecs::entity e) {
    for (flecs::entity p = topmost; p.id() != 0 && p.is_alive(); p = p.parent()) {
      if (p == e) {
        return true;
      }
    }
    return false;
  };
  std::erase_if(chain, [&](flecs::entity e) {
    return (nearestStackingContext(e) != front && !around(e)) || (modal.is_valid() && !topmost.is_valid());
  });
  return chain;
}

flecs::entity takesWheelAt(flecs::entity root, glm::vec2 point) {
  for (flecs::entity e = pickTopmost(root, point); e.id() != 0 && e.is_alive(); e = e.parent()) {
    if (e.has<TakesWheel>()) {
      return e;
    }
    if (e.has<ScrollContainer>()) {
      return {};
    }
  }
  return {};
}

bool scrollsAlong(flecs::entity container, int axis) {
  return axisEnabled(container.get<ScrollContainer>(), axis) && container.get<ScrollState>().maxOffset()[axis] > 0.0F;
}

bool scrollNow(flecs::entity container, glm::vec2 delta) {
  ScrollState& state = container.ensure<ScrollState>();
  if (!scrollTo(container.get<ScrollContainer>(), state, state.offset + delta, false)) {
    return false;
  }
  container.modified<ScrollState>();
  return true;
}

bool scrollToOffset(flecs::entity container, glm::vec2 offset) {
  if (!scrollTo(container.get<ScrollContainer>(), container.ensure<ScrollState>(), offset, true)) {
    return false;
  }
  container.modified<ScrollState>();
  requestFrame(container.world());
  return true;
}

bool scrollBySteps(flecs::entity container, glm::vec2 steps) {
  const ScrollContainer& scroll = container.get<ScrollContainer>();
  const ScrollState& state = container.get<ScrollState>();
  return scrollToOffset(container, state.destination() + (steps * scroll.wheelStep));
}

bool scrollByPages(flecs::entity container, glm::vec2 pages) {
  const ScrollContainer& scroll = container.get<ScrollContainer>();
  const ScrollState& state = container.get<ScrollState>();
  return scrollToOffset(container, state.destination() + (pages * glm::vec2{pageSize(scroll, state, 0), pageSize(scroll, state, 1)}));
}

void placeScrollbarTracks(flecs::entity container, const ScrollContainer& scroll, const ScrollState& state) {
  const DrawOrder order = container.has<DrawOrder>() ? container.get<DrawOrder>() : DrawOrder{};
  container.children([&](flecs::entity child) {
    const ScrollbarTrack* track = child.try_get<ScrollbarTrack>();
    if (track == nullptr) {
      return;
    }
    const glm::vec4 thumb = scrollbarThumb(scroll, state, track->axis);
    const bool visible = scroll.showScrollbars && thumb.z > 0.0F && thumb.w > 0.0F;
    if (!visible) {
      if (!child.has<Hidden>()) {
        child.add<Hidden>();
      }
      return;
    }
    if (child.has<Hidden>()) {
      child.remove<Hidden>();
    }
    const bool vertical = track->axis == 1;
    const glm::vec2 position = vertical ? glm::vec2{state.viewport.x - kTrackWidth, 0.0F}
                                        : glm::vec2{0.0F, state.viewport.y - kTrackWidth};
    const glm::vec2 size = vertical ? glm::vec2{kTrackWidth, state.viewport.y}
                                    : glm::vec2{state.viewport.x, kTrackWidth};
    child.set<Transform2D>({.position = position});
    child.set<BoxVisual>({.size = size, .color = glm::vec4{0.0F}, .pivot = glm::vec2{0.0F}});
    child.set<DrawOrder>({.layer = order.layer, .z = order.z + kBarZ});
  });
}

}  // namespace detail

std::optional<ClipRect> visibleClip(flecs::entity entity) {
  std::optional<ClipRect> clip;
  const detail::LayoutTransitions* moving = detail::runningTransitions(entity.world());
  bool sliding = detail::slidesUnder(entity);
  for (flecs::entity e = entity.parent(); e.is_valid(); e = e.parent()) {
    const WorldTransform2D* world = e.try_get<WorldTransform2D>();
    const std::optional<glm::vec2> size = detail::childClipSize(e, moving);
    const detail::LayoutTransitions::Offset* resizing = world != nullptr && !size ? detail::resizing(moving, e) : nullptr;
    if (size && world != nullptr) {
      const ClipRect bounds = transformedBounds(world->matrix, detail::childClipStart(e, sliding), *size);
      clip = clip ? intersect(*clip, bounds) : bounds;
    } else if (const std::optional<detail::ContainerClip> coming =
                   resizing != nullptr ? detail::growingClip(*resizing, world->matrix, e.get<LayoutRect>().size) : std::nullopt) {
      clip = clip ? intersect(*clip, coming->bounds) : coming->bounds;
    }
    sliding = detail::slidesUnder(e) || (sliding && !size);
  }
  return clip;
}

glm::vec4 scrollbarThumb(const ScrollContainer& scroll, const ScrollState& state, int axis) {
  if (!axisEnabled(scroll, axis) || state.content[axis] <= state.viewport[axis] ||
      state.viewport[axis] <= 0.0F) {
    return glm::vec4{0.0F};
  }
  const float thickness = state.barActive[axis] ? kActiveBarThickness : kBarThickness;
  const float track = state.viewport[axis] - (2.0F * kBarInset);
  const float length = std::clamp(track * state.viewport[axis] / state.content[axis], kMinThumb, track);
  const float range = state.maxOffset()[axis];
  const float position = kBarInset + (range > 0.0F ? (state.offset[axis] / range) * (track - length) : 0.0F);
  const int across = 1 - axis;
  glm::vec2 origin{0.0F};
  glm::vec2 size{0.0F};
  origin[axis] = position;
  origin[across] = state.viewport[across] - kBarInset - thickness;
  size[axis] = length;
  size[across] = thickness;
  return {origin, size};
}

float ScrollInteraction::heldFactor(const KeyEvent& key, double seconds) {
  if (key.action != KeyAction::Repeat || key.key != heldKey_) {
    heldKey_ = key.key;
    heldSince_ = seconds;
  }
  const auto held = static_cast<float>(seconds - heldSince_);
  if (!std::isfinite(held)) {
    return 1.0F;  // no clock
  }
  const float t = std::clamp((held - kHeldSlow) / (kHeldFast - kHeldSlow), 0.0F, 1.0F);
  return 1.0F + ((kHeldFastest - 1.0F) * t);
}

void ScrollInteraction::update(flecs::entity root, const PointerState& pointer, flecs::entity focused,
                               std::span<const InputEvent> events, double seconds) {
  PLUM_ZONE_SCOPED_N("ScrollInteraction::update");
  const bool timed = !std::isnan(seconds);
  float dt = 1.0F / 60.0F;
  if (timed) {
    dt = std::isnan(lastSeconds_) ? 0.0F : std::clamp(static_cast<float>(seconds - lastSeconds_), 0.0F, 0.1F);
    lastSeconds_ = seconds;
  }
  // Button changes in order (a tap shorter than a frame still pages): a press on a
  // scrollbar track grabs the thumb or pages towards the pointer; a release ends a drag.
  for (const PointerButtonEvent& event : buttonTransitions(pointer, wasDown_)) {
    if (!event.down) {
      barContainer_ = flecs::entity{};
      continue;
    }
    pressTarget_ = pointer.inside ? pick(root, event.position) : flecs::entity{};
    const ScrollbarTrack* track = alive(pressTarget_) ? pressTarget_.try_get<ScrollbarTrack>() : nullptr;
    const flecs::entity container = track != nullptr ? pressTarget_.parent() : flecs::entity{};
    if (track != nullptr && container.has<ScrollContainer>()) {
      const ScrollContainer& scroll = container.get<ScrollContainer>();
      ScrollState& state = container.ensure<ScrollState>();
      const int axis = track->axis;
      const float along = detail::toLocal(container, event.position).value_or(kNowhere)[axis];
      const glm::vec4 thumb = scrollbarThumb(scroll, state, axis);
      const float start = axis == 0 ? thumb.x : thumb.y;
      const float length = axis == 0 ? thumb.z : thumb.w;
      if (along >= start && along <= start + length) {
        barContainer_ = container;
        barAxis_ = axis;
        barGrab_ = along - start;
        barAt_ = along;
        state.animating = false;
      } else {
        glm::vec2 delta{0.0F};
        delta[axis] = (along < start ? -1.0F : 1.0F) * pageSize(scroll, state, axis);
        scrollTo(scroll, state, state.destination() + delta, timed);
      }
      container.modified<ScrollState>();
    }
  }
  wasDown_ = pointer.primaryDown;

  // Thumb drag: the thumb follows the pointer; the offset follows the thumb at once. While the
  // pointer rests, so does the content, also when it gets longer or shorter meanwhile (rows that are
  // measured as they come into view).
  if (!pointer.primaryDown || !alive(barContainer_) || !barContainer_.has<ScrollContainer>()) {
    barContainer_ = flecs::entity{};
  } else {
    const ScrollContainer& scroll = barContainer_.get<ScrollContainer>();
    ScrollState& state = barContainer_.ensure<ScrollState>();
    const ThumbTravel travel = thumbTravel(scroll, state, barAxis_);
    const float along = detail::toLocal(barContainer_, pointer.position).value_or(kNowhere)[barAxis_];
    const float range = state.maxOffset()[barAxis_];
    if (travel.travel > 0.0F && along != std::exchange(barAt_, along)) {
      const float fraction = std::clamp((along - barGrab_ - travel.start) / travel.travel, 0.0F, 1.0F);
      state.offset[barAxis_] = fraction * range;
      state.animating = false;
      barContainer_.modified<ScrollState>();
    }
  }

  // Wheel: innermost container under the pointer that can still move that way.
  const bool turned = pointer.wheel != glm::vec2{0.0F};
  const flecs::entity underPointer =
      pointer.inside && (turned || pointer.pinch != 0.0F) ? pick(root, pointer.position) : flecs::entity{};
  const std::optional<detail::FieldView> fieldUnder =
      alive(underPointer) ? detail::viewField(underPointer) : std::nullopt;
  const bool fieldTakesWheel = fieldUnder && !pointer.secondFinger && detail::textFieldCanScroll(*fieldUnder, -pointer.wheel.y);
  const flecs::entity wheelTaker =
      alive(underPointer) && !fieldTakesWheel ? detail::takesWheelAt(root, pointer.position) : flecs::entity{};
  if (wheelTaker.is_valid()) {
    const glm::vec2 local = detail::toLocal(wheelTaker, pointer.position).value_or(pointer.position);
    if (turned) {
      wheelTaker.emit<WheelTurned>(
          {.steps = pointer.wheel, .position = pointer.position, .local = local, .modifiers = pointer.modifiers});
    }
    if (pointer.pinch != 0.0F && alive(wheelTaker)) {
      KeyModifiers zooming = pointer.modifiers;
      zooming.control = true;
      wheelTaker.emit<WheelTurned>(
          {.steps = {0.0F, pointer.pinch}, .position = pointer.position, .local = local, .modifiers = zooming});
    }
  } else if (pointer.inside && turned && !fieldTakesWheel) {
    for (const flecs::entity e : detail::scrollersAt(root, pointer.position)) {
      const ScrollContainer& scroll = e.get<ScrollContainer>();
      ScrollState& state = e.ensure<ScrollState>();
      glm::vec2 delta = -pointer.wheel * scroll.wheelStep;
      if (!scroll.vertical && scroll.horizontal && delta.x == 0.0F && !e.has<detail::FollowsScroll>()) {
        delta.x = delta.y;  // a plain wheel scrolls horizontal-only containers sideways
      }
      if (scrollTo(scroll, state, state.destination() + delta, timed)) {
        e.modified<ScrollState>();
        break;
      }
    }
  }

  // Keys: the containers around the focused entity, else those under the pointer.
  const bool focusAlive = alive(focused);
  if (!events.empty() && !(focusAlive && focused.has<AcceptsText>())) {
    std::vector<flecs::entity> chain;
    if (focusAlive) {
      chain = containersAround(focused);
    } else if (pointer.inside) {
      containersAt(root, pointer.position, chain, detail::runningTransitions(root.world()));
      std::reverse(chain.begin(), chain.end());
    }
    const flecs::entity modal = activeModal(root);
    std::erase_if(chain, [&](flecs::entity e) { return blockedByModal(e, modal); });
    const bool mac = shortcutStyleOf(root.world()) == ShortcutStyle::Mac;
    const FocusNavigation* navigation = root.world().try_get<FocusNavigation>();
    // The arrows move the focus instead, unless there is nothing that could take it.
    const bool arrowsMoveFocus =
        navigation != nullptr && navigation->arrowKeys &&
        (focusAlive || detail::firstVisibleFocusable(modal.is_valid() ? modal : root).is_valid());
    const bool sidewaysTaken = focusAlive && isInside<detail::FollowsScroll>(focused);
    for (const InputEvent& event : events) {
      const auto* key = std::get_if<KeyEvent>(&event);
      if (key == nullptr || key->action == KeyAction::Release || key->modifiers.control ||
          key->modifiers.alt || chain.empty()) {
        continue;
      }
      Key pressed = key->key;
      if (arrowsMoveFocus && key->modifiers == KeyModifiers{} && isArrow(pressed)) {
        continue;
      }
      if (key->modifiers.super) {  // Cmd+Up/Down on a Mac: Home/End; other Cmd/Super keys are shortcuts
        if (!mac || (pressed != Key::Up && pressed != Key::Down)) {
          continue;
        }
        pressed = pressed == Key::Up ? Key::Home : Key::End;
      }
      if (focusAlive && takenByWidget(focused, pressed)) {
        continue;
      }
      if (focusAlive && focused.has<TextField>() && (isArrow(pressed) || pressed == Key::Home || pressed == Key::End)) {
        continue;  // a read-only one: they move its caret
      }
      if (sidewaysTaken && (pressed == Key::Left || pressed == Key::Right || pressed == Key::Home || pressed == Key::End)) {
        continue;
      }
      const ScrollContainer& inner = chain.front().get<ScrollContainer>();
      const ScrollState& innerState = chain.front().get<ScrollState>();
      const float arrowStep = inner.wheelStep * heldFactor(*key, seconds);
      const int mainAxis = inner.vertical ? 1 : 0;
      glm::vec2 delta{0.0F};
      switch (pressed) {
        case Key::Up: delta.y = -arrowStep; break;
        case Key::Down: delta.y = arrowStep; break;
        case Key::Left: delta.x = -arrowStep; break;
        case Key::Right: delta.x = arrowStep; break;
        case Key::PageUp:
          delta[mainAxis] = -pageSize(inner, innerState, mainAxis);
          break;
        case Key::PageDown:
          delta[mainAxis] = pageSize(inner, innerState, mainAxis);
          break;
        case Key::Home: delta[mainAxis] = -1e9F; break;
        case Key::End: delta[mainAxis] = 1e9F; break;
        default: continue;
      }
      scrollChain(chain, delta, timed);
    }
  }

  // Auto-scroll while dragging or drag-selecting inside a container past its edge.
  if (pointer.primaryDown && !alive(barContainer_) && alive(pressTarget_)) {
    const TextFieldState* field = pressTarget_.try_get<TextFieldState>();
    if (pressTarget_.has<Dragging>() || pressTarget_.has<detail::ScrollsAtEdges>() || (field != nullptr && field->dragging)) {
      for (const flecs::entity e : containersAround(pressTarget_.parent())) {
        const ScrollContainer& scroll = e.get<ScrollContainer>();
        ScrollState& state = e.ensure<ScrollState>();
        const glm::vec2 local = detail::toLocal(e, pointer.position).value_or(kNowhere);
        glm::vec2 velocity{0.0F};
        for (int axis = 0; axis < 2; ++axis) {
          const float low = kAutoScrollEdge - local[axis];
          const float high = local[axis] - (state.viewport[axis] - kAutoScrollEdge);
          const float past = low > 0.0F ? -low : (high > 0.0F ? high : 0.0F);
          velocity[axis] = std::clamp(past, -kAutoScrollMaxDistance, kAutoScrollMaxDistance) * kAutoScrollSpeed;
        }
        if (velocity != glm::vec2{0.0F} && scrollTo(scroll, state, state.offset + (velocity * dt), false)) {
          e.modified<ScrollState>();
          requestFrame(e.world());  // keeps scrolling while the pointer rests past the edge
          break;
        }
      }
    }
  }

  // Reveals `entity` in every scroll container around it; false while it is not laid out.
  const auto reveal = [timed](flecs::entity entity) {
    const LayoutRect* rect = entity.try_get<LayoutRect>();
    const WorldTransform2D* world = entity.try_get<WorldTransform2D>();
    if (rect == nullptr || world == nullptr) {
      return false;
    }
    bool sliding = detail::slidesUnder(entity);
    for (flecs::entity e = entity.parent(); e.is_valid(); e = e.parent()) {
      const WorldTransform2D* containerWorld = e.try_get<WorldTransform2D>();
      if (!e.has<ScrollContainer>() || containerWorld == nullptr) {
        sliding = sliding || detail::slidesUnder(e);
        continue;
      }
      // On the way to another place (LayoutTransition): that one.
      const glm::mat3 inContainer = detail::runningTransitions(e.world()) != nullptr
                                        ? detail::settledTransform(entity, e)
                                        : glm::inverse(containerWorld->matrix) * world->matrix;
      const ClipRect local = transformedBounds(inContainer, glm::vec2{0.0F}, rect->size);
      const ScrollContainer& scroll = e.get<ScrollContainer>();
      ScrollState& state = e.ensure<ScrollState>();
      const glm::vec2 ahead = state.destination() - state.offset;
      glm::vec2 delta = revealDelta(scroll, state, local.min - ahead, local.max - ahead, detail::childClipStart(e, sliding));
      if (!sliding && e.has<detail::PinnedArea>()) {
        delta.x = 0.0F;  // what is pinned is in view, and rows are as wide as all of it
      }
      scrollTo(scroll, state, state.destination() + delta, timed);
      e.modified<ScrollState>();
      sliding = false;
    }
    return true;
  };
  // Asked for from code (scrollIntoView), in this window: once laid out.
  std::vector<flecs::entity> asked;
  const flecs::world world = root.world();
  world.each(world.id<ScrollIntoView>(), [&](flecs::entity e) {  // a tag: by id, no data
    if (windowRootOf(e) == root) {
      asked.push_back(e);
    }
  });
  bool focusRevealed = false;
  for (const flecs::entity e : asked) {
    if (reveal(e)) {
      focusRevealed = focusRevealed || e == focused;
      e.remove<ScrollIntoView>();
    }
  }
  // Focus moved: reveal the focused entity in every scroll container around it. (Not twice: where
  // it is comes from the last layout, and a container that is not smooth has scrolled since.)
  if (focusAlive && focused != lastFocused_ && !focusRevealed) {
    (void)reveal(focused);
  }
  lastFocused_ = focusAlive ? focused : flecs::entity{};

  // Smooth scrolling steps and scrollbar highlight, for every container.
  const float blend = timed ? 1.0F - std::exp(-kSmoothRate * dt) : 1.0F;
  root.world().each([&](flecs::entity e, const ScrollContainer&, ScrollState& state) {
    if (state.animating) {
      state.offset += (state.target - state.offset) * blend;
      if (glm::all(glm::lessThan(glm::abs(state.target - state.offset), glm::vec2{0.5F}))) {
        state.offset = state.target;
        state.animating = false;
      } else {
        requestFrame(e.world());  // still easing
      }
    }
    for (int axis = 0; axis < 2; ++axis) {
      const flecs::entity track = trackOf(e, axis);
      state.barActive[axis] = (alive(track) && (track.has<Hovered>() || track.has<Pressed>())) ||
                              (barContainer_ == e && barAxis_ == axis);
    }
  });
}

}  // namespace plum
