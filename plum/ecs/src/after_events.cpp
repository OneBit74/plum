// SPDX-License-Identifier: MPL-2.0
#include "plum/core/profiling.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/after_events.hpp"

#include <utility>

namespace plum {

void afterEvents(const flecs::world& world, std::function<void()> action) {
  // The singleton exists from registration on, so this only changes its data (no
  // structural change while an event is delivered).
  flecs::world real = world.get_world();
  real.ensure<AfterEventsQueue>().actions.push_back(std::move(action));
}

void runAfterEvents(const flecs::world& world) {
  PLUM_ZONE_SCOPED;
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
      // A handler's own entity (its `self`) belongs to a flecs stage, which only queues what is
      // done through it. Applied here, so that the next action finds it done.
      for (int stage = 0; stage < real.get_stage_count(); ++stage) {
        real.get_stage(stage).merge();
      }
    }
  }
}

}  // namespace plum
