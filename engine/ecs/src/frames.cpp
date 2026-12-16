#include "engine/ecs/frames.hpp"

#include <algorithm>

namespace engine {

void requestFrame(flecs::world world, float inSeconds) {
  // The singleton exists from registration on: only its data changes (no structural
  // change while an event is delivered).
  FrameDemand& demand = world.get_world().ensure<FrameDemand>();
  demand.in = std::min(demand.in, std::max(inSeconds, 0.0F));
}

float takeFrameDemand(flecs::world world) {
  flecs::world real = world.get_world();
  if (!real.has<FrameDemand>()) {
    return std::numeric_limits<float>::infinity();
  }
  FrameDemand& demand = real.ensure<FrameDemand>();
  return std::exchange(demand.in, std::numeric_limits<float>::infinity());
}

}  // namespace engine
