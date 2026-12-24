// SPDX-License-Identifier: MPL-2.0
#pragma once

// A folder of template files (template_file.hpp) compiled into an application. In its
// CMakeLists.txt:
//
//   plum_add_templates(my_app templates)          # every templates/**/*.plum
//
// makes a header with a function of the same name:
//
//   #include "my_app_templates.hpp"
//   for (const plum::TemplateProblem& p : plum::defineTemplates(world, my_app_templates())) { ... }
//
// With dev tools, dev::watchTemplates (plum/dev/template_files.hpp) then follows the files
// in the source tree.

#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>

#include "plum/ecs/template_file.hpp"

namespace plum {

/// One file of a folder, as plum_add_templates() compiles it.
struct CompiledTemplate {
  std::string_view file;  // relative to the folder, "buttons/save.plum"
  std::expected<flecs::entity, TemplateFileError> (*define)(const flecs::world& world);
};

struct TemplateFolder {
  /// The folder in the source tree, in builds with dev tools; empty in others and on the web.
  std::string_view directory;
  std::span<const CompiledTemplate> files;
};

/// Why a file of a folder made no template, or did not change one.
struct TemplateProblem {
  std::string file;
  int line{0};  // 1-based; 0: not known (compiled files)
  std::string message;
};

/// Makes the folder's templates, those that others use first (in any order of the files),
/// each with its TemplateSource. Returns the files that made none: a taken name, a missing
/// template or part, templates that use each other. Not from event handlers.
std::vector<TemplateProblem> defineTemplates(const flecs::world& world, const TemplateFolder& folder);
/// The same into a template group (template_groups.hpp): each file is the group's version of
/// the regular template of its name. `use` and `variant` name regular templates, so
/// `variant("Button", "Button", ...)` changes the regular one; define those first.
std::vector<TemplateProblem> defineTemplates(const flecs::world& world, const TemplateFolder& folder, flecs::entity group);

}  // namespace plum
