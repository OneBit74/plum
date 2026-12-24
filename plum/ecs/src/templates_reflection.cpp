// SPDX-License-Identifier: MPL-2.0
// Describes the components of templates and behaviors (see describe.hpp).
#include "behaviors_detail.hpp"
#include "describe.hpp"
#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/templates.hpp"

namespace plum::detail {

void describeTemplates(const flecs::world& world) {
  registerTemplateComponents(world);
  internal<Template, TemplateSource>(world);
  as<InstanceOf>(world, kComputed).member(&InstanceOf::node, "node");
  as<Part>(world, kEditable).member(&Part::name, "name");
  as<OverriddenField>(world, kValue)
      .member(&OverriddenField::component, "component")
      .member(&OverriddenField::field, "field");
  reflectVector<OverriddenField>(world);
  as<TemplateOverrides>(world, kComputed).member(&TemplateOverrides::fields, "fields");
  as<PartAlias>(world, kValue).member(&PartAlias::name, "name").member(&PartAlias::part, "part");
  reflectVector<PartAlias>(world);
  as<Behaviors>(world, kEditable).member(&Behaviors::names, "names").member(&Behaviors::aliases, "aliases");
  as<BehaviorErrors>(world, kComputed).member(&BehaviorErrors::messages, "messages");
  internal<AttachedBehaviors, BehaviorsOff>(world);
  inGroup<Part, Behaviors>(world, ComponentGroup::Other);
}

}  // namespace plum::detail
