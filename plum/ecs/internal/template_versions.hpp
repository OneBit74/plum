// SPDX-License-Identifier: MPL-2.0
// Internal: the versions of templates in groups (template_groups.hpp), for reading files into
// a group and for the Inspector.
#pragma once

#include <memory>
#include <string_view>
#include <vector>

#include <flecs.h>

namespace plum::detail {

/// Tag: instances made below the entity are of the very template given, whatever is shown,
/// and stay so (a preview). On a template: it does not follow what is shown of its base.
struct ExactTemplate {};

/// The regular templates, then those in groups.
[[nodiscard]] std::vector<flecs::entity> allTemplatesOf(const flecs::world& world);
/// Whether something in `templ` is as a group's template has it, directly or through other
/// templates, because that is shown: not what its file has to say.
[[nodiscard]] bool holdsGroupVersions(flecs::entity templ);
/// usesTemplate() for any version of `other`: what `templ` uses while another one is shown.
/// The versions of one template do not use each other.
[[nodiscard]] bool usesAnyVersion(flecs::entity templ, flecs::entity other);

/// While it lives, templates are as they are without any group shown: their definitions, to
/// be written or copied. Entities that the shown versions lack are back, the same ones. The
/// scene does not take part. Nothing to do when `templ` (or any template of `world`) holds
/// none of a group's versions, or inside another one. Not from event handlers: does nothing.
class RegularTemplates {
 public:
  explicit RegularTemplates(flecs::entity templ);
  explicit RegularTemplates(const flecs::world& world);
  ~RegularTemplates();
  RegularTemplates(const RegularTemplates&) = delete;
  RegularTemplates& operator=(const RegularTemplates&) = delete;

 private:
  struct Shown;
  void begin(const flecs::world& world);
  std::unique_ptr<Shown> shown_;
};

/// New or removed templates or groups, or instances in templates: which versions are shown is
/// looked at with the next sync.
void instancesInTemplatesChanged(const flecs::world& world);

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
