// SPDX-License-Identifier: MPL-2.0
// What fingers mean: a tap, a drag, scrolling, or a pinch (TouchInteraction).
#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

#include "plum/core/profiling.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"
#include "entity_tree_walk.hpp"
#include "scroll_parts.hpp"
#include "text_field_parts.hpp"

namespace plum {
namespace {

constexpr float kSlop = 8.0F;             // logical pixels a finger moves before it is no tap
constexpr double kHold = 0.35;            // s a finger rests before it opens a menu or drags like a mouse
constexpr double kSpeedWindow = 0.1;      // s before the release that its speed is taken from
constexpr float kGlideDrag = 3.0F;        // 1/s: how fast a glide loses its speed
constexpr float kGlideStop = 20.0F;       // px/s: slower than that it ends
constexpr float kGlideFastest = 8000.0F;  // px/s
constexpr float kPixelsPerStep = 48.0F;   // that two fingers move, per wheel step
constexpr float kPinchStep = 1.25F;       // how much further apart they are after one

bool alive(flecs::entity e) { return e.id() != 0 && e.is_alive(); }

int mainAxis(glm::vec2 v) { return std::abs(v.x) > std::abs(v.y) ? 0 : 1; }

// A movement in the window's pixels as one in the entity's own coordinates.
glm::vec2 localMove(flecs::entity entity, glm::vec2 from, glm::vec2 to) {
  const std::optional<glm::vec2> a = detail::toLocal(entity, from);
  const std::optional<glm::vec2> b = detail::toLocal(entity, to);
  return a && b ? *b - *a : glm::vec2{0.0F};
}

// Scroll containers, and text fields with more lines than they show.
bool pannable(flecs::entity e, int axis) {
  if (const auto* field = e.try_get<TextFieldState>()) {
    return axis == 1 && field->scrollRange > 0.0F;
  }
  return e.has<ScrollContainer>() && detail::scrollsAlong(e, axis);
}

bool canPan(flecs::entity e, int axis, float by) {
  if (!pannable(e, axis)) {
    return false;
  }
  if (const auto* field = e.try_get<TextFieldState>()) {
    return by > 0.0F ? field->scroll.y < field->scrollRange : field->scroll.y > 0.0F;
  }
  const ScrollState& state = e.get<ScrollState>();
  return by > 0.0F ? state.offset[axis] < state.maxOffset()[axis] : state.offset[axis] > 0.0F;
}

bool pan(flecs::entity e, glm::vec2 by) {
  if (e.has<TextFieldState>()) {
    auto& field = e.ensure<TextFieldState>();
    const float to = std::clamp(field.scroll.y + by.y, 0.0F, std::max(field.scrollRange, 0.0F));
    const bool moved = to != field.scroll.y;
    field.scroll.y = to;
    return moved;
  }
  return e.has<ScrollContainer>() && detail::scrollNow(e, by);
}

// Which ways a finger on `pressed` drags it at once, whatever could scroll around it.
detail::FingerDrags ownDrags(flecs::entity pressed, glm::vec2 at) {
  if (!alive(pressed)) {
    return {false, false};
  }
  if (const auto* drags = pressed.try_get<detail::FingerDrags>()) {
    return *drags;
  }
  if (const auto* track = pressed.try_get<ScrollbarTrack>()) {
    // The thumb is dragged; beside it a swipe is one over the content.
    const flecs::entity container = pressed.parent();
    const std::optional<glm::vec2> local = detail::toLocal(container, at);
    const glm::vec4 thumb = scrollbarThumb(container.get<ScrollContainer>(), container.get<ScrollState>(), track->axis);
    const float along = local ? (*local)[track->axis] - thumb[track->axis] : -1.0F;
    const bool onThumb = along >= 0.0F && along <= thumb[track->axis + 2];
    return {onThumb, onThumb};
  }
  const bool tracks = pressed.has<TracksPointer>();
  return {tracks, tracks};
}

}  // namespace

PointerState TouchInteraction::filter(flecs::entity root, const PointerState& pointer, double seconds) {
  PLUM_ZONE_SCOPED_N("TouchInteraction::filter");
  const std::vector<PointerButtonEvent> events = buttonTransitions(pointer, rawDown_);
  rawDown_ = pointer.primaryDown;
  if (pointer.wheel != glm::vec2{0.0F}) {
    glider_ = {};
  }
  if (!pointer.touch && finger_ == Finger::Up) {
    glide(root, seconds);
    return pointer;
  }

  PointerState out = pointer;
  out.buttonEvents.clear();
  out.pressPosition.reset();
  if (std::exchange(cancel_, false)) {
    out.buttonEvents.push_back({.down = false, .position = start_, .modifiers = pointer.modifiers, .cancelled = true});
  }
  bool delivered = finger_ == Finger::Drags;  // whether the rest of the UI hears of the finger
  bool pressedNow = false;
  const auto deliverPress = [&] {
    pressedNow = true;
    out.buttonEvents.push_back({.down = true, .position = start_, .modifiers = pointer.modifiers});
    out.pressPosition = start_;
    delivered = true;
  };
  const auto moveTo = [&](glm::vec2 at) {
    if (finger_ == Finger::Undecided && glm::length(at - start_) > kSlop) {
      decide(at);
      if (finger_ == Finger::Drags) {
        deliverPress();
      }
    }
    if (finger_ == Finger::Scrolls) {
      follow(at, seconds);
    }
  };
  for (const PointerButtonEvent& event : events) {
    if (event.down) {
      begin(root, event.position, seconds);
      if (finger_ == Finger::Drags) {
        deliverPress();
      }
      continue;
    }
    if (finger_ == Finger::Up) {
      continue;
    }
    moveTo(event.position);
    if (finger_ == Finger::Undecided && !caught_ && !event.cancelled) {
      deliverPress();  // a tap: both at once, where the finger came down
      out.buttonEvents.push_back({.down = false, .position = start_, .modifiers = event.modifiers});
      out.position = start_;
    } else if (finger_ == Finger::Drags) {
      out.buttonEvents.push_back(event);
    } else if (finger_ == Finger::Scrolls && !event.cancelled) {
      letGo(seconds);
    }
    finger_ = Finger::Up;
  }
  if (finger_ != Finger::Up && pointer.secondFinger) {
    if (finger_ == Finger::Drags && pressedNow) {
      out.buttonEvents.pop_back();  // nobody heard of it yet
      out.pressPosition.reset();
    } else if (finger_ == Finger::Drags) {
      out.buttonEvents.push_back({.down = false, .position = last_, .modifiers = pointer.modifiers, .cancelled = true});
    }
    pinch(out, pointer.position, *pointer.secondFinger);
    return out;
  }
  if (finger_ == Finger::Pinches) {
    finger_ = Finger::Spent;
  }
  if (finger_ != Finger::Up) {
    moveTo(pointer.position);
    if (glm::distance(pointer.position, start_) > kSlop) {
      menu_ = Menu::Never;
    }
    const bool held = seconds - startSeconds_ >= kHold;
    const bool undecided = finger_ == Finger::Undecided && !caught_;
    const bool asks = menu_ == Menu::Ask && (undecided || finger_ == Finger::Drags);
    if (asks && held) {
      out.secondaryPresses.push_back(start_);
      out.inside = true;
      menu_ = Menu::Asked;
      requestFrame(root.world());  // for what follows from the answer
    } else if (undecided && held) {
      finger_ = Finger::Drags;  // no menu
      deliverPress();
    } else if ((undecided || asks) && !std::isnan(seconds)) {
      requestFrame(root.world(), static_cast<float>(kHold - (seconds - startSeconds_)));
    } else if (finger_ == Finger::Scrolls) {
      requestFrame(root.world());  // a finger that rests loses its speed
    }
  } else {
    glide(root, seconds);
  }
  out.primaryDown = finger_ == Finger::Drags;
  if (finger_ == Finger::Drags) {
    last_ = pointer.position;
  }
  // Nothing hovers where no finger is, nor under one that scrolls.
  if (finger_ == Finger::Undecided) {
    out.position = start_;
  } else if (!delivered) {
    out.inside = false;
  }
  return out;
}

void TouchInteraction::contextAnswered(bool opened) {
  if (menu_ != Menu::Asked) {
    return;
  }
  menu_ = Menu::Never;
  if (opened) {
    cancel_ = finger_ == Finger::Drags;
    finger_ = Finger::Spent;
  }
}

void TouchInteraction::begin(flecs::entity root, glm::vec2 at, double seconds) {
  start_ = last_ = at;
  startSeconds_ = seconds;
  target_ = {};
  samples_.clear();
  pressed_ = pick(root, at);
  scrollers_ = detail::scrollersAt(root, at);
  if (alive(pressed_) && pressed_.has<TextFieldState>()) {
    scrollers_.insert(scrollers_.begin(), pressed_);
  }
  std::erase_if(scrollers_, [](flecs::entity e) { return !pannable(e, 0) && !pannable(e, 1); });
  // A finger that stops what glides does only that, unless it goes on to scroll.
  caught_ = std::ranges::find(scrollers_, glider_) != scrollers_.end();
  glider_ = {};
  const bool canvas = detail::takesWheelAt(root, at).is_valid();
  const detail::FingerDrags own = canvas ? detail::FingerDrags{} : ownDrags(pressed_, at);
  dragsX_ = own.horizontal;
  dragsY_ = own.vertical;
  // Not where holding still is part of a drag (a slider's knob); a canvas has menus.
  menu_ = !canvas && dragsX_ && dragsY_ ? Menu::Never : Menu::Ask;
  finger_ = scrollers_.empty() || (dragsX_ && dragsY_) ? Finger::Drags : Finger::Undecided;
}

// The finger left the place it came down on.
void TouchInteraction::decide(glm::vec2 at) {
  if (alive(pressed_) && (mainAxis(localMove(pressed_, start_, at)) == 0 ? dragsX_ : dragsY_)) {
    finger_ = Finger::Drags;
    return;
  }
  flecs::entity atItsEnd;
  for (const flecs::entity e : scrollers_) {
    if (!alive(e)) {
      continue;
    }
    const glm::vec2 move = localMove(e, start_, at);
    const int axis = mainAxis(move);
    if (canPan(e, axis, -move[axis])) {
      target_ = e;
      break;
    }
    if (!alive(atItsEnd) && pannable(e, axis)) {
      atItsEnd = e;
    }
  }
  if (!alive(target_)) {
    target_ = atItsEnd;
  }
  if (!alive(target_)) {
    finger_ = Finger::Drags;  // nothing scrolls that way
    return;
  }
  finger_ = Finger::Scrolls;
  // From where it stopped being a tap, so that the content does not jump.
  last_ = start_ + (glm::normalize(at - start_) * kSlop);
}

void TouchInteraction::follow(glm::vec2 at, double seconds) {
  if (!alive(target_)) {
    return;
  }
  pan(target_, -localMove(target_, last_, at));
  last_ = at;
  samples_.push_back({at, seconds});
  while (samples_.size() > 2 && samples_.front().seconds < seconds - kSpeedWindow) {
    samples_.erase(samples_.begin());
  }
}

void TouchInteraction::letGo(double seconds) {
  if (!alive(target_) || samples_.size() < 2) {
    return;
  }
  const auto time = static_cast<float>(samples_.back().seconds - samples_.front().seconds);
  if (!(time > 0.0F)) {
    return;  // no clock either
  }
  velocity_ = -localMove(target_, samples_.front().position, samples_.back().position) / time;
  if (const float speed = glm::length(velocity_); speed > kGlideFastest) {
    velocity_ *= kGlideFastest / speed;
  }
  glider_ = target_;
  glideSeconds_ = seconds;
}

// Two fingers at `a` and `b`: what they did since the last frame, once they moved further than
// ones that rest do. Zooming and panning begin apart, so that one alone stays exact.
void TouchInteraction::pinch(PointerState& out, glm::vec2 a, glm::vec2 b) {
  const float apart = std::max(glm::distance(a, b), 1.0F);
  const glm::vec2 middle = (a + b) * 0.5F;
  if (finger_ != Finger::Pinches) {
    finger_ = Finger::Pinches;
    apart_ = apart;
    middle_ = middle;
    zooms_ = pans_ = false;
  }
  if (!zooms_ && std::abs(apart - apart_) > kSlop) {
    zooms_ = true;
    apart_ += std::copysign(kSlop, apart - apart_);  // no jump
  }
  if (!pans_ && glm::distance(middle, middle_) > kSlop) {
    pans_ = true;
    middle_ += glm::normalize(middle - middle_) * kSlop;
  }
  if (zooms_) {
    out.pinch = std::log(apart / apart_) / std::log(kPinchStep);
    apart_ = apart;
  }
  if (pans_) {
    out.wheel = (middle - middle_) / kPixelsPerStep;
    middle_ = middle;
  }
  out.position = middle;
  out.inside = true;
  out.primaryDown = false;
}

// Goes on scrolling after the finger left, slower and slower.
void TouchInteraction::glide(flecs::entity root, double seconds) {
  if (glider_.id() == 0) {
    return;
  }
  const ScrollState* state = alive(glider_) ? glider_.try_get<ScrollState>() : nullptr;
  const bool elsewhere = state != nullptr && state->animating;  // keys or the program scroll it
  if (!alive(glider_) || elsewhere || std::isnan(seconds) || glm::length(velocity_) < kGlideStop) {
    glider_ = {};
    return;
  }
  const float dt = std::clamp(static_cast<float>(seconds - glideSeconds_), 0.0F, 0.1F);
  glideSeconds_ = seconds;
  const float left = std::exp(-kGlideDrag * dt);
  if (dt > 0.0F && !pan(glider_, velocity_ * ((1.0F - left) / kGlideDrag))) {
    glider_ = {};  // at its end
    return;
  }
  velocity_ *= left;
  requestFrame(root.world());
}

}  // namespace plum
