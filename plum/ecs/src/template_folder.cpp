// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/template_folder.hpp"

#include <utility>

#include "plum/core/profiling.hpp"
#include "template_versions.hpp"

namespace plum {

std::vector<TemplateProblem> defineTemplates(const flecs::world& world, const TemplateFolder& folder) {
  PLUM_ZONE_SCOPED;
  std::vector<const CompiledTemplate*> left;
  for (const CompiledTemplate& file : folder.files) {
    left.push_back(&file);
  }
  // A file fails while a template it uses is missing: rounds until one makes nothing.
  std::vector<TemplateProblem> problems;
  for (bool progress = true; progress && !left.empty();) {
    progress = false;
    problems.clear();
    std::vector<const CompiledTemplate*> failed;
    for (const CompiledTemplate* file : left) {
      if (const auto made = file->define(world)) {
        made->set<TemplateSource>({.directory = std::string{folder.directory}, .file = std::string{file->file}});
        progress = true;
      } else {
        problems.push_back({.file = std::string{file->file}, .line = made.error().line, .message = made.error().message});
        failed.push_back(file);
      }
    }
    left = std::move(failed);
  }
  return problems;
}

std::vector<TemplateProblem> defineTemplates(const flecs::world& world, const TemplateFolder& folder, flecs::entity group) {
  detail::setGroupOfFolder(group, folder.directory);
  const detail::IntoTemplateGroup into{group};
  return defineTemplates(world, folder);
}

}  // namespace plum
