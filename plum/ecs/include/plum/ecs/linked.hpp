// SPDX-License-Identifier: MPL-2.0
#pragma once

// Which targets of plum/ecs a program links: plum_ui_core alone, or with plum_widgets,
// plum_templates or both (plum_ecs is all three). UiSystem runs the steps of what is there and
// registerReflection() describes it, so a program says it once, in its CMake file. Nothing in
// here is for applications.
//
// plum_widgets and plum_templates give what links them a compile definition (PLUM_WITH_...),
// with which the variables below tell the core so before main(). They are the program's, not
// the libraries': the headers whose functions depend on the answer include this one, so an
// object file that calls such a function brings the variables itself, and no linker can leave
// them out as it does with those of an archive's member that nothing names.

namespace plum::detail {

struct WidgetSteps;    // internal/ui_steps.hpp
struct TemplateSteps;

/// Null: not linked.
struct LinkedModules {
  const WidgetSteps* widgets{nullptr};
  const TemplateSteps* templates{nullptr};
};
[[nodiscard]] LinkedModules linkedModules() noexcept;

/// Tell the core that they are there; again changes nothing. In plum_widgets and plum_templates.
bool linkWidgets() noexcept;
bool linkTemplates() noexcept;

#ifdef PLUM_WITH_WIDGETS
inline const bool kWidgetsLinked = linkWidgets();
#endif
#ifdef PLUM_WITH_TEMPLATES
inline const bool kTemplatesLinked = linkTemplates();
#endif

}  // namespace plum::detail
