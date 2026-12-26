// SPDX-License-Identifier: MPL-2.0
#pragma once

// Fields without effect: what the engine draws or places an entity with instead of a value the
// application set, so that the detail panel can say so beside the field.

#include <optional>
#include <string>
#include <string_view>

#include <flecs.h>
#include <glm/glm.hpp>

namespace plum::dev {

/// What counts instead of a field.
struct FieldOverride {
  std::string text;                  // "Accent (Themed.box)", "164 × 148 (layout)"
  std::optional<glm::vec4> color{};  // when it is a color: for a swatch
  flecs::entity component{};         // of the same entity: where to change it
};

/// What the engine uses instead of `field` of `component` on `entity`; nullopt when the field
/// itself counts. It follows the rules of drawing (scene.cpp) and cornerRadiiOf(), and layout's.
[[nodiscard]] std::optional<FieldOverride> overrideOf(flecs::entity entity, flecs::entity component, std::string_view field);

}  // namespace plum::dev
