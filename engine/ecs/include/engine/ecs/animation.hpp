#pragma once

#include <cstdint>
#include <functional>

#include <flecs.h>

namespace engine {

/// The time an Animated callback runs at.
struct AnimationTime {
  float seconds{0.0F};      // as passed to updateAnimations (a monotonic clock)
  float delta{0.0F};        // seconds since the previous update (0 on the first)
  std::uint64_t frame{0};   // number of earlier updates: 0 on the first
};

/// Per-frame behavior of one entity: `update(entity, time)` runs in every
/// updateAnimations(), so what moves is described where the entity is built (rotation,
/// pulsing, text that shows live values...). The callback may change any of the entity's
/// components, including its own.
struct Animated {
  std::function<void(flecs::entity, const AnimationTime&)> update;
  /// Paused: not called, and asks for no frames. An Animated that is not paused asks for a
  /// frame every frame (on-demand frames keep coming) unless it is inside a Hidden subtree,
  /// where it is still called when frames come but asks for none.
  bool paused{false};
};

/// The clock updateAnimations() keeps (a world singleton).
struct AnimationClock {
  AnimationTime last{};
  bool started{false};
};

void registerAnimationComponents(flecs::world& world);

/// Runs every Animated callback once, in no particular order. Call once per frame before
/// layout and updateWorldTransforms(), so the changes show in the same frame.
void updateAnimations(flecs::world& world, float seconds);

}  // namespace engine
