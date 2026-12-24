// SPDX-License-Identifier: MPL-2.0
#pragma once

// Template groups: other versions of templates (templates.hpp), shown while their group is
// enabled. For themes that change how things are built, not only their colors:
//
//   const flecs::entity button = makeTemplate(world, "Button", ...);          // the regular one
//   const flecs::entity fantasy = plum::makeTemplateGroup(world, "Fantasy");
//   const flecs::entity ornate = plum::makeGroupVariant(fantasy, button);     // "Button" in the group
//   spawn(ornate, ImageVisual{...});                                          // what it adds
//
//   plum::setThemeTemplateGroups(world, "Parchment", {"Fantasy"});  // with a theme, and / or
//   plum::enableTemplateGroup(fantasy);                             // by the program
//
// Which version is shown: that of the enabled group with the highest priority that has one
// (of the same priority: the group made last), else the regular one. It depends only on what
// is enabled, not on the order. A group is enabled while the program enabled it or the theme
// in use names it. All changes of a frame are applied together at the start of
// UiSystem::update (syncTemplates()); nothing is done in frames without any.
//
// Every version needs a regular template of its name: code and other templates refer to that
// one, `instantiate(panel, button)` makes an instance of the version that is shown.
//
// Then instances become instances of the other version, in place, as if the template had been
// edited: entities with the same Part (else the same contents or place) stay the same ones,
// with their event handlers and state, and what an instance changed stays its own. Entities
// the other version lacks are deleted, with what an instance changed on them; those of
// instances inside templates come back as they were. So give the parts of all versions the
// same names, and put code into behaviors (behaviors.hpp), which run again when parts change.
//
// templateOf() an instance is the version it is made from now, which is what edits of the
// Inspector go to.

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <flecs.h>

#include "plum/ecs/templates.hpp"

namespace plum {

/// On a group's entity. Read it; change it with the functions below, which have the templates
/// looked at again.
struct TemplateGroup {
  int priority{0};
  bool enabled{false};  // by the program; see isTemplateGroupEnabled() for whether it is
};

/// A new group of templates, not enabled. Returns an invalid entity when the name is empty or
/// taken. Groups stay as long as the world. Not from event handlers.
flecs::entity makeTemplateGroup(const flecs::world& world, std::string_view name, int priority = 0);
/// The group named `name`, or an invalid entity.
[[nodiscard]] flecs::entity findTemplateGroup(const flecs::world& world, std::string_view name);
/// The world's groups, in the order they were made.
[[nodiscard]] std::vector<flecs::entity> templateGroupsOf(const flecs::world& world);

/// Enables a group from the program's side, or takes that back: then it stays enabled while
/// the theme in use names it (setThemeTemplateGroups(), themes.hpp).
void enableTemplateGroup(flecs::entity group, bool enabled = true);
/// Gives the group another priority (the highest enabled one is shown).
void setTemplateGroupPriority(flecs::entity group, int priority);
/// Gives the group another name, also in the themes that name it; false when it is empty or
/// taken. Code that looks for the old name (findTemplateGroup()) does not follow.
bool renameTemplateGroup(flecs::entity group, std::string_view name);
/// Whether the program or the theme in use enables the group.
[[nodiscard]] bool isTemplateGroupEnabled(flecs::entity group);

/// The group's version of the template named `name`, with `components` on its root; filled
/// like any template. Returns an invalid entity when the group has one.
template <class... Components>
flecs::entity makeGroupTemplate(flecs::entity group, std::string_view name, Components&&... components);
/// The group's version of `regular` as a variant of it (makeVariant()): what it does not
/// change follows the regular one. Returns an invalid entity when the group has one.
template <class... Components>
flecs::entity makeGroupVariant(flecs::entity group, flecs::entity regular, Components&&... components);
/// The group's version of the template named `name`, or an invalid entity.
[[nodiscard]] flecs::entity findGroupTemplate(flecs::entity group, std::string_view name);
/// The group's templates, in the order they were made (templatesOf() has the regular ones).
[[nodiscard]] std::vector<flecs::entity> groupTemplatesOf(flecs::entity group);

/// The group a template belongs to; an invalid entity for regular ones.
[[nodiscard]] flecs::entity templateGroupOf(flecs::entity templ);
/// The version of `templ` (any of them) that instances are made from now.
[[nodiscard]] flecs::entity shownTemplate(flecs::entity templ);

/// What keeps versions from being shown, as of the last update: no regular template of the
/// name, a template that would contain itself, a theme that names a group there is not. Each
/// is also reported once as a message (plum/core/message.hpp).
[[nodiscard]] std::vector<std::string> templateGroupProblems(const flecs::world& world);

// --- Implementation ---

namespace detail {
flecs::entity newGroupTemplate(flecs::entity group, std::string_view name);
flecs::entity newGroupVariant(flecs::entity group, flecs::entity regular);
}  // namespace detail

template <class... Components>
flecs::entity makeGroupTemplate(flecs::entity group, std::string_view name, Components&&... components) {
  const flecs::entity root = detail::newGroupTemplate(group, name);
  return root.is_valid() ? compose(root, std::forward<Components>(components)...) : root;
}

template <class... Components>
flecs::entity makeGroupVariant(flecs::entity group, flecs::entity regular, Components&&... components) {
  const flecs::entity root = detail::newGroupVariant(group, regular);
  return root.is_valid() ? compose(root, std::forward<Components>(components)...) : root;
}

}  // namespace plum
