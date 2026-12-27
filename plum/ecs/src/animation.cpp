// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/animation.hpp"

#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/frames.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <iterator>
#include <map>
#include <numbers>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "plum/core/profiling.hpp"
#include "entity_tree_walk.hpp"

namespace plum {

namespace detail {

std::uint64_t fieldId(std::size_t type, std::size_t offset) {
  // splitmix64 of the pair: different members of one type, and one offset of different
  // types, get different ids.
  std::uint64_t x = (static_cast<std::uint64_t>(type) * 0x9E3779B97F4A7C15ULL) ^ static_cast<std::uint64_t>(offset);
  x = (x ^ (x >> 30U)) * 0xBF58476D1CE4E5B9ULL;
  x = (x ^ (x >> 27U)) * 0x94D049BB133111EBULL;
  return x ^ (x >> 31U);
}

std::uint64_t fieldId(std::string_view name) {
  std::uint64_t hash = 0xCBF29CE484222325ULL;  // FNV-1a
  for (const char c : name) {
    hash = (hash ^ static_cast<unsigned char>(c)) * 0x100000001B3ULL;
  }
  return hash;
}

using AnimationSpec = std::variant<Tween, Keyframes, Rate, Transition, Spring>;

// One running animation of one field.
struct AnimationTrack {
  AnimatedField field{};
  AnimationSpec spec{};
  bool started{false};    // has seen an update (Tween, Keyframes: its start time; Rate/Spring: `last`)
  double start{0.0};      // Tween, Keyframes, Transition: when the run started (clock seconds)
  double last{0.0};       // Rate, Spring: the time of the last step
  glm::vec4 from{0.0F};   // Tween, Transition: where the move started; Keyframes: the value before the first frame
  glm::vec4 to{0.0F};     // Tween: the end value; Transition, Spring: the target
  glm::vec4 shown{0.0F};  // Transition, Spring: the value last written (or seen)
  glm::vec4 velocity{0.0F};  // Spring
  bool moving{false};     // Transition, Spring: on the way to `to`
};

struct EntityAnimations {
  std::vector<AnimationTrack> tracks{};
  bool paused{false};
  double pausedAt{0.0};
};

// Every entity's field animations (a world singleton). Kept outside the entities so that
// animate() works the same inside event handlers, where flecs defers component changes.
struct AnimationTracks {
  std::map<flecs::entity_t, EntityAnimations> entities{};
};

}  // namespace detail

using detail::AnimationSpec;
using detail::AnimationTrack;
using detail::AnimationTracks;
using detail::EntityAnimations;

namespace ease {

float linear(float t) { return t; }
float inQuad(float t) { return t * t; }
float outQuad(float t) { return t * (2.0F - t); }
float inOutQuad(float t) { return t < 0.5F ? 2.0F * t * t : 1.0F - (2.0F * (1.0F - t) * (1.0F - t)); }
float inCubic(float t) { return t * t * t; }
float outCubic(float t) {
  const float u = 1.0F - t;
  return 1.0F - (u * u * u);
}
float inOutCubic(float t) {
  if (t < 0.5F) {
    return 4.0F * t * t * t;
  }
  const float u = 1.0F - t;
  return 1.0F - (4.0F * u * u * u);
}
float inOutSine(float t) { return 0.5F - (0.5F * std::cos(t * std::numbers::pi_v<float>)); }
float outBack(float t) {
  constexpr float kOvershoot = 1.70158F;
  const float u = t - 1.0F;
  return 1.0F + (u * u * (((kOvershoot + 1.0F) * u) + kOvershoot));
}

Easing cubicBezier(float x1, float y1, float x2, float y2) {
  x1 = std::clamp(x1, 0.0F, 1.0F);
  x2 = std::clamp(x2, 0.0F, 1.0F);
  // The curve's x and y at parameter s (start (0, 0), end (1, 1)).
  const auto at = [](float s, float p1, float p2) {
    const float u = 1.0F - s;
    return (3.0F * u * u * s * p1) + (3.0F * u * s * s * p2) + (s * s * s);
  };
  return [=](float t) {
    if (t <= 0.0F || t >= 1.0F) {
      return t <= 0.0F ? 0.0F : 1.0F;
    }
    // x is monotonic in s for x1, x2 in [0, 1]: bisection finds the s with x(s) = t.
    float lo = 0.0F;
    float hi = 1.0F;
    for (int i = 0; i < 24; ++i) {
      const float mid = 0.5F * (lo + hi);
      (at(mid, x1, x2) < t ? lo : hi) = mid;
    }
    return at(0.5F * (lo + hi), y1, y2);
  };
}

}  // namespace ease

Rate spin(float radiansPerSecond) { return {.field = field(&Transform2D::rotation), .perSecond = radiansPerSecond}; }

namespace {

// Springs step at most this long at a time (stable for stiff springs), and jump to their
// target after a gap longer than kSpringMaxGap (a hidden subtree that got no frames).
constexpr float kSpringStep = 1.0F / 240.0F;
constexpr float kSpringMaxGap = 1.0F;

AnimationTracks* tracksOf(const flecs::world& world) { return world.try_get_mut<AnimationTracks>(); }

double now(const flecs::world& world) {
  const AnimationClock* clock = world.try_get<AnimationClock>();
  return clock != nullptr && clock->started ? clock->last.seconds : 0.0;
}

bool same(glm::vec4 a, glm::vec4 b, int size) {
  for (int i = 0; i < size; ++i) {
    if (a[i] != b[i]) {
      return false;
    }
  }
  return true;
}

bool within(glm::vec4 v, float precision, int size) {
  for (int i = 0; i < size; ++i) {
    if (std::abs(v[i]) >= precision) {
      return false;
    }
  }
  return true;
}

glm::vec4 masked(glm::vec4 v, int size) {
  for (int i = size; i < 4; ++i) {
    v[i] = 0.0F;
  }
  return v;
}

const Easing& easingOr(const Easing& easing) {
  static const Easing kLinear = ease::linear;
  return easing ? easing : kLinear;  // NOLINT(bugprone-return-const-ref-from-parameter): called with members only
}

void add(flecs::entity e, const AnimatedField& field, AnimationSpec spec,
         AnimationTrack track = {}) {
  const flecs::world world = e.world();
  AnimationTracks* all = tracksOf(world);
  assert(all != nullptr && "registerAnimationComponents (UiSystem) first");
  assert(field.valid() && "an animation needs a field (plum::field)");
  if (all == nullptr || !field.valid()) {
    return;
  }
  EntityAnimations& animations = all->entities[e.id()];
  std::erase_if(animations.tracks, [&](const AnimationTrack& t) { return t.field == field; });
  track.field = field;
  track.spec = std::move(spec);
  animations.tracks.push_back(std::move(track));
  if (!animations.paused) {
    requestFrame(world);
  }
}

// A value the tween's FieldValue gives, checked against the field's size.
glm::vec4 valueFor(const FieldValue& value, const AnimatedField& field) {
  assert(value.size == field.size() && "the value's type differs from the field's");
  return masked(value.value, field.size());
}

// A change code made to a followed field: move from what is shown towards it. `writeBack`:
// put the shown value back at once (otherwise the caller writes the next value).
bool follow(flecs::entity e, AnimationTrack& track, double time, bool writeBack) {
  const glm::vec4 value = track.field.read(e);
  if (same(value, track.shown, track.field.size())) {
    return false;
  }
  track.to = value;
  track.from = track.shown;
  if (!track.moving) {
    track.last = time;  // a spring at rest starts stepping now
  }
  track.start = time;
  track.moving = true;
  if (writeBack) {
    track.field.write(e, track.shown);  // back to the value on the way; it moves from there
  }
  return true;
}

struct Step {
  std::optional<glm::vec4> write{};
  bool done{false};      // remove the track
  bool finished{false};  // emit AnimationFinished
  float frameIn{-1.0F};  // asks for a frame in this many seconds (< 0: none)
};

// Whether the last run goes back, so that the animation ends where it began.
template <typename Spec>  // Tween or Keyframes
bool endsAtItsStart(const Spec& spec) {
  return spec.yoyo && spec.repeat >= 0 && spec.repeat % 2 == 1;
}

// Where a Tween or Keyframes is: waiting for its delay, in one of its runs, or at the end.
struct RunPlace {
  float wait{0.0F};    // seconds until the first run starts
  bool ended{false};
  bool back{false};    // a yoyo's run back
  float along{0.0F};   // 0..1 of the way from the start to the end, whichever way it runs
};

template <typename Spec>  // Tween or Keyframes
RunPlace placeInRuns(const Spec& spec, AnimationTrack& track, double time) {
  if (!track.started) {
    track.started = true;
    track.start = time;
  }
  const auto local = static_cast<float>(time - track.start - std::max(spec.delay, 0.0F));
  if (local < 0.0F) {
    return {.wait = -local};
  }
  const float runs = spec.repeat < 0 ? INFINITY : static_cast<float>(spec.repeat) + 1.0F;
  const float duration = std::max(spec.seconds, 0.0F);
  const float run = duration > 0.0F ? std::floor(local / duration) : runs;
  if (run >= runs) {
    return {.ended = true};
  }
  const float t = (local / duration) - run;
  const bool back = spec.yoyo && std::fmod(run, 2.0F) == 1.0F;
  return {.back = back, .along = back ? 1.0F - t : t};
}

Step stepTween(const Tween& tween, AnimationTrack& track, double time) {
  const RunPlace place = placeInRuns(tween, track, time);
  if (place.wait > 0.0F) {
    return {.frameIn = place.wait};
  }
  if (place.ended) {
    return {.write = endsAtItsStart(tween) ? track.from : track.to, .done = true, .finished = true};
  }
  return {.write = glm::mix(track.from, track.to, easingOr(tween.ease)(place.along)), .frameIn = 0.0F};
}

// The value of sorted keyframes at `along` (0..1), and between which times it stays the same (both
// `along` while it changes). Before the first frame the way starts at `from`.
struct KeyframesValue {
  glm::vec4 value{0.0F};
  float sameFrom{0.0F};
  float sameTo{0.0F};
};

KeyframesValue valueAt(const Keyframes& keyframes, glm::vec4 from, float along) {
  const auto next = std::ranges::upper_bound(keyframes.frames, along, {}, &Keyframe::at);
  const bool first = next == keyframes.frames.begin();
  const float startsAt = first ? 0.0F : std::prev(next)->at;
  const glm::vec4 start = first ? from : std::prev(next)->value.value;
  if (next == keyframes.frames.end()) {
    return {start, startsAt, 1.0F};
  }
  if (same(start, next->value.value, 4)) {
    return {start, startsAt, next->at};
  }
  const float eased = easingOr(next->ease)((along - startsAt) / (next->at - startsAt));
  return {glm::mix(start, next->value.value, eased), along, along};
}

Step stepKeyframes(const Keyframes& keyframes, AnimationTrack& track, double time) {
  const RunPlace place = placeInRuns(keyframes, track, time);
  if (place.wait > 0.0F) {
    return {.frameIn = place.wait};
  }
  if (place.ended) {
    return {.write = valueAt(keyframes, track.from, endsAtItsStart(keyframes) ? 0.0F : 1.0F).value, .done = true, .finished = true};
  }
  const KeyframesValue now = valueAt(keyframes, track.from, place.along);
  // While the value rests, nothing needs to be drawn until it moves again.
  const float rest = place.back ? place.along - now.sameFrom : now.sameTo - place.along;
  return {.write = now.value, .frameIn = rest * keyframes.seconds};
}

Step stepRate(flecs::entity e, const Rate& rate, AnimationTrack& track, double time) {
  if (!track.started) {
    track.started = true;
    track.last = time;
    return {.frameIn = 0.0F};
  }
  const auto delta = static_cast<float>(time - track.last);
  track.last = time;
  return {.write = track.field.read(e) + (valueFor(rate.perSecond, track.field) * delta), .frameIn = 0.0F};
}

Step stepTransition(flecs::entity e, const Transition& transition, AnimationTrack& track, double time) {
  follow(e, track, time, false);
  if (!track.moving) {
    return {};
  }
  const float progress = transition.seconds > 0.0F ? static_cast<float>(time - track.start) / transition.seconds : 1.0F;
  if (progress >= 1.0F) {
    track.moving = false;
    track.shown = track.to;
    return {.write = track.to, .finished = true};
  }
  track.shown = glm::mix(track.from, track.to, easingOr(transition.ease)(progress));
  return {.write = track.shown, .frameIn = 0.0F};
}

Step stepSpring(flecs::entity e, const Spring& spring, AnimationTrack& track, double time) {
  follow(e, track, time, false);
  if (!track.moving) {
    return {};
  }
  const int size = track.field.size();
  auto gap = static_cast<float>(time - track.last);
  track.last = time;
  glm::vec4 x = track.shown;
  glm::vec4 v = track.velocity;
  const float mass = std::max(spring.mass, 1e-6F);
  if (gap > kSpringMaxGap) {
    x = track.to;
    v = glm::vec4{0.0F};
  }
  while (gap > 0.0F) {
    const float h = std::min(gap, kSpringStep);
    const glm::vec4 force = (-spring.stiffness * (x - track.to)) - (spring.damping * v);
    v += force / mass * h;  // semi-implicit Euler: speed first, then position
    x += v * h;
    gap -= h;
  }
  if (within(x - track.to, spring.precision, size) && within(v, spring.precision, size)) {
    track.moving = false;
    track.shown = track.to;
    track.velocity = glm::vec4{0.0F};
    return {.write = track.to, .finished = true};
  }
  track.shown = masked(x, size);
  track.velocity = masked(v, size);
  return {.write = track.shown, .frameIn = 0.0F};
}

void advanceTracks(const flecs::world& world) {
  AnimationTracks* all = tracksOf(world);
  if (all == nullptr || all->entities.empty()) {
    return;
  }
  const double time = now(world);
  // Keys first: writes run observers, and those may start or stop animations anywhere.
  std::vector<flecs::entity_t> ids;
  ids.reserve(all->entities.size());
  for (const auto& [id, animations] : all->entities) {
    ids.push_back(id);
  }
  struct Write {
    AnimatedField field{};
    glm::vec4 value{0.0F};
  };
  std::vector<Write> writes;
  std::vector<std::uint64_t> finished;
  for (const flecs::entity_t id : ids) {
    const auto found = all->entities.find(id);
    if (found == all->entities.end()) {
      continue;
    }
    const flecs::entity e{world, id};
    if (!e.is_alive() || found->second.tracks.empty()) {
      all->entities.erase(found);
      continue;
    }
    EntityAnimations& animations = found->second;
    if (animations.paused) {
      continue;
    }
    const bool hidden = detail::hiddenInTree(e);
    writes.clear();
    finished.clear();
    for (auto it = animations.tracks.begin(); it != animations.tracks.end();) {
      AnimationTrack& track = *it;
      const Step step = std::visit(
          [&](const auto& spec) {
            using Spec = std::decay_t<decltype(spec)>;
            if constexpr (std::is_same_v<Spec, Tween>) {
              return stepTween(spec, track, time);
            } else if constexpr (std::is_same_v<Spec, Keyframes>) {
              return stepKeyframes(spec, track, time);
            } else if constexpr (std::is_same_v<Spec, Rate>) {
              return stepRate(e, spec, track, time);
            } else if constexpr (std::is_same_v<Spec, Transition>) {
              return stepTransition(e, spec, track, time);
            } else {
              return stepSpring(e, spec, track, time);
            }
          },
          track.spec);
      if (step.write) {
        writes.push_back({track.field, *step.write});
      }
      if (step.finished) {
        finished.push_back(track.field.id());
      }
      if (step.frameIn >= 0.0F && !hidden) {
        requestFrame(world, step.frameIn);
      }
      it = step.done ? animations.tracks.erase(it) : it + 1;
    }
    // Writes and events last: observers and handlers may change this entity's animations.
    for (const Write& write : writes) {
      write.field.write(e, write.value);
    }
    for (const std::uint64_t field : finished) {
      if (e.is_alive()) {
        e.emit<AnimationFinished>({.field = field});
      }
    }
  }
}

EntityAnimations* animationsOf(flecs::entity e) {
  AnimationTracks* all = tracksOf(e.world());
  if (all == nullptr) {
    return nullptr;
  }
  const auto found = all->entities.find(e.id());
  return found != all->entities.end() ? &found->second : nullptr;
}

AnimationTrack* trackOf(flecs::entity e, const AnimatedField& field) {
  EntityAnimations* animations = animationsOf(e);
  if (animations == nullptr) {
    return nullptr;
  }
  const auto found = std::ranges::find(animations->tracks, field, &AnimationTrack::field);
  return found != animations->tracks.end() ? &*found : nullptr;
}

}  // namespace

void animate(flecs::entity e, Tween tween) {
  const AnimatedField field = tween.field;
  AnimationTrack track;
  track.from = tween.from ? valueFor(*tween.from, field) : field.read(e);
  track.to = valueFor(tween.to, field);
  if (tween.from) {
    field.write(e, track.from);  // shown from now on, also during the delay
  }
  add(e, field, std::move(tween), std::move(track));
}

void animate(flecs::entity e, Keyframes keyframes) {
  if (keyframes.frames.empty()) {
    return;
  }
  const AnimatedField field = keyframes.field;
  for (Keyframe& frame : keyframes.frames) {
    frame.at = std::clamp(frame.at, 0.0F, 1.0F);
    frame.value.value = valueFor(frame.value, field);
  }
  std::ranges::stable_sort(keyframes.frames, {}, &Keyframe::at);
  AnimationTrack track;
  track.from = field.read(e);
  track.to = keyframes.frames.back().value.value;
  if (keyframes.frames.front().at <= 0.0F) {
    track.from = valueAt(keyframes, track.from, 0.0F).value;
    field.write(e, track.from);  // shown from now on, also during the delay
  }
  add(e, field, std::move(keyframes), std::move(track));
}

void animate(flecs::entity e, Rate rate) {
  const AnimatedField field = rate.field;
  add(e, field, std::move(rate));
}

void animate(flecs::entity e, Transition transition) {
  const AnimatedField field = transition.field;
  AnimationTrack track;
  track.shown = field.read(e);
  track.to = track.shown;
  add(e, field, std::move(transition), std::move(track));
}

void animate(flecs::entity e, Spring spring) {
  const AnimatedField field = spring.field;
  AnimationTrack track;
  track.shown = field.read(e);
  track.to = track.shown;
  add(e, field, std::move(spring), std::move(track));
}

void stopAnimation(flecs::entity e, const AnimatedField& field) {
  if (EntityAnimations* animations = animationsOf(e); animations != nullptr) {
    std::erase_if(animations->tracks, [&](const AnimationTrack& t) { return t.field == field; });
  }
}

void stopAnimations(flecs::entity e) {
  if (AnimationTracks* all = tracksOf(e.world()); all != nullptr) {
    all->entities.erase(e.id());
  }
}

void pauseAnimations(flecs::entity e, bool paused) {
  AnimationTracks* all = tracksOf(e.world());
  if (all == nullptr) {
    return;
  }
  EntityAnimations& animations = all->entities[e.id()];
  if (animations.paused == paused) {
    return;
  }
  const double time = now(e.world());
  animations.paused = paused;
  if (paused) {
    animations.pausedAt = time;
    return;
  }
  // Resumed: the time spent paused does not count.
  const double pause = time - animations.pausedAt;
  for (AnimationTrack& track : animations.tracks) {
    track.start += pause;
    track.last += pause;
  }
  requestFrame(e.world());
}

bool animating(flecs::entity e, const AnimatedField& field) {
  const AnimationTrack* track = trackOf(e, field);
  if (track == nullptr) {
    return false;
  }
  const bool follower = std::holds_alternative<Transition>(track->spec) || std::holds_alternative<Spring>(track->spec);
  return !follower || track->moving || !same(track->field.read(e), track->shown, track->field.size());
}

std::optional<glm::vec4> animationTarget(flecs::entity e, const AnimatedField& field) {
  const AnimationTrack* track = trackOf(e, field);
  if (track == nullptr || std::holds_alternative<Rate>(track->spec)) {
    return std::nullopt;
  }
  const bool follower = std::holds_alternative<Transition>(track->spec) || std::holds_alternative<Spring>(track->spec);
  if (follower && !same(track->field.read(e), track->shown, track->field.size())) {
    return track->field.read(e);  // set since the last update: that is where it goes
  }
  const auto* tween = std::get_if<Tween>(&track->spec);
  const auto* keyframes = std::get_if<Keyframes>(&track->spec);
  const bool back = (tween != nullptr && endsAtItsStart(*tween)) || (keyframes != nullptr && endsAtItsStart(*keyframes));
  return back ? track->from : track->to;
}

void registerAnimationComponents(const flecs::world& world) {
  world.component<Animated>();
  world.component<AnimationClock>();
  world.component<AnimationFinished>();
  world.component<AnimationTracks>();
  if (!world.has<AnimationTracks>()) {
    world.set<AnimationTracks>({});
  }
}

void updateAnimations(const flecs::world& world, double seconds) {
  PLUM_ZONE_SCOPED;
  AnimationClock& clock = world.ensure<AnimationClock>();
  AnimationTime time{.seconds = seconds};
  if (clock.started) {
    time.delta = static_cast<float>(seconds - clock.last.seconds);
    time.frame = clock.last.frame + 1;
  }
  clock.last = time;
  clock.started = true;

  // Collected first: callbacks may add or remove components, which must not happen while
  // the query iterates.
  std::vector<flecs::entity> animated;
  world.each([&](flecs::entity e, const Animated&) { animated.push_back(e); });
  for (const flecs::entity e : animated) {
    // Another callback may have deleted the entity or removed its Animated.
    const Animated* animation = e.is_alive() ? e.try_get<Animated>() : nullptr;
    if (animation == nullptr || !animation->update || animation->paused) {
      continue;
    }
    if (!detail::hiddenInTree(e)) {
      requestFrame(world);  // it moves: keep frames coming
    }
    // A copy: the callback may replace or remove the component that holds it.
    const auto update = animation->update;
    update(e, time);
  }
  advanceTracks(world);
}

bool updateAnimationTargets(const flecs::world& world) {
  PLUM_ZONE_SCOPED;
  AnimationTracks* all = tracksOf(world);
  if (all == nullptr) {
    return false;
  }
  const double time = now(world);
  std::vector<std::pair<flecs::entity, AnimatedField>> changed;
  for (auto& [id, animations] : all->entities) {
    const flecs::entity e{world, id};
    if (animations.paused || !e.is_alive()) {
      continue;
    }
    for (AnimationTrack& track : animations.tracks) {
      if (std::holds_alternative<Transition>(track.spec) || std::holds_alternative<Spring>(track.spec)) {
        const glm::vec4 value = track.field.read(e);
        if (!same(value, track.shown, track.field.size())) {
          changed.emplace_back(e, track.field);
        }
      }
    }
  }
  // Applied after the walk: the writes run observers, which may start or stop animations.
  for (const auto& [e, field] : changed) {
    if (AnimationTrack* track = trackOf(e, field); track != nullptr && e.is_alive() && follow(e, *track, time, true)) {
      if (!detail::hiddenInTree(e)) {
        requestFrame(world);
      }
    }
  }
  return !changed.empty();
}

}  // namespace plum
