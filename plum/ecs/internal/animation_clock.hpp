// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <optional>

#include <flecs.h>

#include "plum/ecs/animation.hpp"

namespace plum::detail {

/// The time of the frame's animations; nullopt before the first update.
[[nodiscard]] inline std::optional<double> animationSeconds(const flecs::world& world) {
  const AnimationClock* clock = world.try_get<AnimationClock>();
  return clock != nullptr && clock->started ? std::optional{clock->last.seconds} : std::nullopt;
}

}  // namespace plum::detail
