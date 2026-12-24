// SPDX-License-Identifier: MPL-2.0
// What templates add to a UiSystem and to registerReflection() (ui_steps.hpp).
#include "behaviors_detail.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/templates.hpp"
#include "ui_steps.hpp"

namespace plum::detail {
namespace {

// A field or the children of a template's entity: its instances follow.
void templateEdited(flecs::entity entity) {
  if (entity.has(flecs::Prefab)) {
    templateChanged(entity);
  }
}

constexpr TemplateSteps kSteps{.registerComponents = registerBehaviorComponents,
                               .describe = describeTemplates,
                               .fieldWritten = templateEdited,
                               .childrenPlaced = templateEdited,
                               .sync = syncTemplates,
                               .updateBehaviors = updateBehaviors};

}  // namespace

bool linkTemplates() noexcept {
  setLinked(kSteps);
  return true;
}

}  // namespace plum::detail
