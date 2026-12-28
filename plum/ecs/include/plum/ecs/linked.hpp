// SPDX-License-Identifier: MPL-2.0
#pragma once

// Which targets of plum/ecs a program links: plum_ui_core alone, or with plum_widgets,
// plum_templates or both (plum_ecs is all three). UiSystem runs the steps of what is there and
// registerReflection() describes it, so a program says it once, in its CMake file. Nothing in
// here is for applications.
//
// plum_widgets and plum_templates tell the core so before main(): each brings an object file
// (widgets/widgets_linked.cpp, templates_linked.cpp) that CMake puts on the link line of the
// program itself, whatever its sources include and whichever library links them. In the archive
// the linker would leave it out, as nothing names it.

namespace plum::detail {

struct WidgetSteps;    // internal/ui_steps.hpp
struct TemplateSteps;

/// Null: not linked.
struct LinkedModules {
  const WidgetSteps* widgets{nullptr};
  const TemplateSteps* templates{nullptr};
};
[[nodiscard]] LinkedModules linkedModules() noexcept;

}  // namespace plum::detail
