// SPDX-License-Identifier: MPL-2.0
// Which areas of plum/ecs reflection knows of (see describe.hpp). Named here, not registered
// by static initializers: a linker leaves those of a static library out.
#include "behaviors_detail.hpp"
#include "describe.hpp"
#include "plum/ecs/templates.hpp"
#include "widgets/widget_parts.hpp"

namespace plum::detail {

void addEngineAreas(flecs::world& world) {
  // In this order: later ones may use the types of earlier ones.
  addDescriptions(world, describeWidgets);
  addDescriptions(world, describeAccessibility);
  addDescriptions(world, describeNativeWindows);
  addDescriptions(world, describeUiTextures);
  addDescriptions(world, describePersistence);
  addDescriptions(world, describeTemplates);
  addFieldWritten(world, [](flecs::entity entity) {
    if (entity.has(flecs::Prefab)) {
      templateChanged(entity);  // a template's entity: its instances follow
    }
  });
}

}  // namespace plum::detail
