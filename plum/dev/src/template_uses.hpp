// SPDX-License-Identifier: MPL-2.0
#pragma once

// Where a template of the application is used: what the Inspector lists about it
// (template_uses_panel.hpp).

#include <vector>

#include <flecs.h>

namespace plum::dev {

/// One row of a list.
struct TemplateUse {
  flecs::entity_t entity{0};  // what the row stands for, and selects
  int depth{0};
  int count{0};

  friend bool operator==(const TemplateUse&, const TemplateUse&) = default;
};

/// The variants of `templ`, each followed by its own (depth + 1). `count`: its instances in
/// the application.
[[nodiscard]] std::vector<TemplateUse> variantUses(flecs::entity templ);
/// The templates that hold instances of `templ` themselves (not through another template or
/// from their base): `entity` is the first of those, `count` how many there are.
[[nodiscard]] std::vector<TemplateUse> nestedUses(flecs::entity templ);
/// The instances of `templ` in the application, in an order that stays.
[[nodiscard]] std::vector<TemplateUse> instanceUses(flecs::entity templ);

}  // namespace plum::dev
