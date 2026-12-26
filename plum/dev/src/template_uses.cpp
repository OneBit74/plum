// SPDX-License-Identifier: MPL-2.0
// Where a template is used (template_uses.hpp).
#include "template_uses.hpp"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <unordered_map>

#include "plum/ecs/templates.hpp"
#include "tree_edit.hpp"

namespace plum::dev {

std::vector<TemplateUse> variantUses(flecs::entity templ) {
  std::vector<TemplateUse> uses;
  const auto add = [&uses](this const auto& self, flecs::entity base, int depth) -> void {
    for (const flecs::entity variant : variantsOf(base)) {
      uses.push_back({.entity = variant.id(), .depth = depth});
      self(variant, depth + 1);
    }
  };
  add(templ, 0);
  if (uses.empty()) {
    return uses;
  }
  // One pass over the application's instances for all of them.
  std::unordered_map<flecs::entity_t, int*> counts;
  for (TemplateUse& use : uses) {
    counts.emplace(use.entity, &use.count);
  }
  templ.world().each([&counts](flecs::entity entity, const InstanceOf& of) {
    if (const auto at = counts.find(of.node); at != counts.end() && !isPreview(entity)) {
      ++*at->second;
    }
  });
  return uses;
}

std::vector<TemplateUse> nestedUses(flecs::entity templ) {
  std::vector<TemplateUse> uses;
  for (const flecs::entity other : templatesOf(templ.world())) {
    TemplateUse use;
    // Not `other` itself: a variant is made from its base, which is no use inside it. What a
    // variant or a nested instance has from its template names that one's entity instead.
    const auto look = [&](this const auto& self, flecs::entity entity) -> void {
      entity.children([&](flecs::entity child) {
        if (const InstanceOf* of = child.try_get<InstanceOf>(); of != nullptr && of->node == templ.id()) {
          use.entity = use.count++ == 0 ? child.id() : use.entity;
        }
        self(child);
      });
    };
    look(other);
    if (use.count > 0) {
      uses.push_back(use);
    }
  }
  return uses;
}

std::vector<TemplateUse> instanceUses(flecs::entity templ) {
  std::vector<TemplateUse> uses;
  std::ranges::transform(applicationInstances(templ), std::back_inserter(uses),
                         [](flecs::entity instance) { return TemplateUse{.entity = instance.id()}; });
  // flecs goes by components, and a change of those would move a row: by index instead, about
  // the order they were made in.
  std::ranges::sort(uses, {}, [](const TemplateUse& use) { return static_cast<std::uint32_t>(use.entity); });
  return uses;
}

}  // namespace plum::dev
