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
  float zBoost{0.0F};  // added to z inside a dragged subtree (it draws above its siblings)
};

// Inside its window, a dragged subtree draws above everything else (scrollbars too).
inline constexpr float kDraggedZBoost = 2000.0F;

// The scope below `entity`: entering its stacking context if it has one and none is active.
[[nodiscard]] StackScope enterScope(flecs::entity entity, StackScope scope);
// The entity's effective order inside `scope`.
[[nodiscard]] EffectiveDrawOrder orderIn(flecs::entity entity, StackScope scope);

}  // namespace engine::detail
