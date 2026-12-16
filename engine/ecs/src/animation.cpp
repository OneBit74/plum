#include "engine/ecs/animation.hpp"

#include "engine/ecs/components.hpp"
#include "engine/ecs/frames.hpp"

#include <vector>

#include "engine/core/profiling.hpp"

namespace engine {

void registerAnimationComponents(flecs::world& world) {
  world.component<Animated>();
  world.component<AnimationClock>();
}

void updateAnimations(flecs::world& world, float seconds) {
  ENGINE_ZONE_SCOPED;
  AnimationClock& clock = world.ensure<AnimationClock>();
  AnimationTime time{.seconds = seconds};
  if (clock.started) {
    time.delta = seconds - clock.last.seconds;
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
    bool hidden = false;
    for (flecs::entity a = e; a.id() != 0 && !hidden; a = a.parent()) {
      hidden = a.has<Hidden>();
    }
    if (!hidden) {
      requestFrame(world);  // it moves: keep frames coming
    }
    // A copy: the callback may replace or remove the component that holds it.
    const auto update = animation->update;
    update(e, time);
  }
}

}  // namespace engine
