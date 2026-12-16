#include "engine/core/profiling.hpp"
#include "engine/ecs/after_events.hpp"

#include <utility>

namespace engine {

void afterEvents(flecs::world world, std::function<void()> action) {
  // The singleton exists from registration on, so this only changes its data (no
  // structural change while an event is delivered).
  flecs::world real = world.get_world();
  real.ensure<AfterEventsQueue>().actions.push_back(std::move(action));
}

void runAfterEvents(flecs::world world) {
  ENGINE_ZONE_SCOPED;
  flecs::world real = world.get_world();
  if (!real.has<AfterEventsQueue>()) {
    return;
  }
  // Take the queue before running: actions may queue more (and may touch the singleton).
  for (int round = 0; round < 64; ++round) {
    std::vector<std::function<void()>> actions = std::move(real.ensure<AfterEventsQueue>().actions);
    real.ensure<AfterEventsQueue>().actions.clear();
    if (actions.empty()) {
      return;
    }
    for (std::function<void()>& action : actions) {
      action();
    }
  }
}

}  // namespace engine
