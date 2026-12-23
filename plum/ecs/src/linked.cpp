// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/linked.hpp"

#include "ui_steps.hpp"

namespace plum::detail {
namespace {

// Set before main(), by variables initialized in any order: so itself a constant at first.
constinit LinkedModules linked{};

}  // namespace

LinkedModules linkedModules() noexcept { return linked; }

void setLinked(const WidgetSteps& steps) noexcept { linked.widgets = &steps; }
void setLinked(const TemplateSteps& steps) noexcept { linked.templates = &steps; }

}  // namespace plum::detail
