// SPDX-License-Identifier: MPL-2.0
// Internal: the versions of templates in groups (template_groups.hpp), for reading files into
// a group and for the Inspector.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>

namespace plum::detail {

/// Tag: instances made below the entity are of the very template given, whatever is shown,
/// and stay so (a preview). On a template: it does not follow what is shown of its base.
struct ExactTemplate {};

/// The regular templates, then those in groups.
[[nodiscard]] std::vector<flecs::entity> allTemplatesOf(const flecs::world& world);
/// Whether `templ` has instances of a group's templates in it or is a variant of one, because
/// they are shown: what it says of them is not what its file has to say.
[[nodiscard]] bool holdsGroupVersions(flecs::entity templ);

/// The text writeTemplate() would give if `templ` were made from the file `text`; nullopt
/// when it cannot be. Makes and drops a template: not from event handlers.
[[nodiscard]] std::optional<std::string> textOfFile(flecs::entity templ, std::string_view text);

/// While it lives, new templates (makeTemplate(), files) go into `group`, if that is valid.
class IntoTemplateGroup {
 public:
  explicit IntoTemplateGroup(flecs::entity group);
  ~IntoTemplateGroup();
  IntoTemplateGroup(const IntoTemplateGroup&) = delete;
  IntoTemplateGroup& operator=(const IntoTemplateGroup&) = delete;

 private:
  flecs::entity group_;
  flecs::entity_t before_{0};
};

/// The group whose templates come from the files in `directory` (defineTemplates()).
void setGroupOfFolder(flecs::entity group, std::string_view directory);
[[nodiscard]] flecs::entity groupOfFolder(const flecs::world& world, std::string_view directory);

}  // namespace plum::detail
