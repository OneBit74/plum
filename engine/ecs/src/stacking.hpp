#pragma once

#include <cstdint>

#include <flecs.h>

#include "engine/ecs/components.hpp"
#include "engine/ecs/scene.hpp"

namespace engine::detail {

// The stacking context a scene traversal is inside (the outermost one it entered).
struct StackScope {
  bool active{false};
  std::uint8_t layer{};
  std::uint16_t stack{};
};

// The scope below `entity`: entering its stacking context if it has one and none is active.
[[nodiscard]] StackScope enterScope(flecs::entity entity, StackScope scope);
// The entity's effective order inside `scope`.
[[nodiscard]] EffectiveDrawOrder orderIn(flecs::entity entity, StackScope scope);

}  // namespace engine::detail
