// SPDX-License-Identifier: MPL-2.0
// Which version of a template is shown: see template_groups.hpp. Making instances those of
// another version is in templates.cpp (switchInstances). ALGORITHMS.md ("Template groups").
#include "plum/ecs/template_groups.hpp"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <cstdint>
#include <iterator>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "entity_tree_walk.hpp"
#include "plum/core/message.hpp"
#include "plum/core/profiling.hpp"
#include "plum/ecs/themes.hpp"
#include "template_nodes.hpp"
#include "template_versions.hpp"
#include "templates_detail.hpp"

namespace plum {
namespace {

// Singleton, there once a group was made.
struct TemplateGroups {
  bool enabledChanged{false};    // a group or a theme: look which groups are enabled
  bool templatesChanged{false};  // new or removed templates, or instances in them: look at all
  std::vector<flecs::entity_t> enabled;                      // as last applied, first wins
  std::unordered_map<flecs::entity_t, flecs::entity_t> shown;  // regular template -> version
  std::vector<std::string> problems;
  std::vector<std::string> missing;  // named by the theme, as last looked at
  flecs::entity_t making{0};  // see IntoTemplateGroup
  bool held{false};           // see RegularTemplates
};

TemplateGroups* groupsOf(const flecs::world& world) {
  const flecs::world real = world.get_world();
  return ecs_should_quit(real.c_ptr()) ? nullptr : real.try_get_mut<TemplateGroups>();
}

bool isGroup(flecs::entity group) { return group.is_valid() && group.is_alive() && group.has<TemplateGroup>(); }
bool isTemplate(flecs::entity templ) { return templ.is_valid() && templ.is_alive() && templ.has<Template>(); }

flecs::entity groupScope(const flecs::world& world) {
  return world.entity("plum::templateGroups").add(flecs::OrderedChildren);
}

// What the theme in use names; one with values of the program's own is the one last used.
const std::vector<std::string>& groupsOfTheme(const flecs::world& world) {
  static const std::vector<std::string> kNone;
  const Themes& themes = themesOf(world);
  const std::string current = currentTheme(world);
  const auto entry = std::ranges::find(themes.list, current.empty() ? themes.used : current, &NamedTheme::name);
  return entry != themes.list.end() ? entry->templateGroups : kNone;
}

// Those that are children of `group`: every version is one of its first group.
std::vector<flecs::entity> versionsUnder(flecs::entity group) {
  std::vector<flecs::entity> versions = detail::childrenOf(group);
  std::erase_if(versions, [](flecs::entity e) { return !e.has<Template>(); });
  return versions;
}
bool isFor(flecs::entity version, flecs::entity group) {
  const detail::InTemplateGroups* in = version.try_get<detail::InTemplateGroups>();
  return in != nullptr ? std::ranges::contains(in->groups, group.id()) : version.parent() == group;
}

// The enabled groups, the one that wins first.
std::vector<flecs::entity> enabledGroups(const flecs::world& world) {
  std::vector<flecs::entity> groups = templateGroupsOf(world);
  std::erase_if(groups, [](flecs::entity group) { return !isTemplateGroupEnabled(group); });
  std::ranges::sort(groups, {}, [](flecs::entity group) {
    return std::pair{-static_cast<std::int64_t>(group.get<TemplateGroup>().priority), std::string{group.name().c_str()}};
  });
  return groups;
}

// Whether a template would contain itself. By name, over all versions of each: so it does not
// depend on which are shown, and switching several at once cannot pass through a cycle.
class SelfUse {
 public:
  explicit SelfUse(const flecs::world& world) {
    for (const flecs::entity templ : detail::allTemplatesOf(world)) {
      versions_[templ.name().c_str()].push_back(templ);
    }
  }
  [[nodiscard]] bool operator()(flecs::entity version) {
    std::unordered_set<std::string> seen;
    return reaches(version, version.name().c_str(), seen);
  }

 private:
  // The names of the templates `templ` has instances of, or is a variant of.
  const std::vector<std::string>& usedBy(flecs::entity templ) {
    const auto [at, added] = used_.try_emplace(templ.id());
    if (added) {
      const auto visit = [&](this const auto& self, flecs::entity entity) -> void {
        if (const flecs::entity node = detail::nodeOf(entity); node.is_valid() && node.has<Template>()) {
          const std::string name = node.name().c_str();
          if (entity != templ || name != templ.name().c_str()) {  // a version of its base
            at->second.push_back(name);
          }
        }
        entity.children([&](flecs::entity child) { self(child); });
      };
      visit(templ);
    }
    return at->second;
  }
  bool reaches(flecs::entity templ, const std::string& name, std::unordered_set<std::string>& seen) {
    const std::vector<std::string> uses = usedBy(templ);  // a copy: the map grows below
    return std::ranges::any_of(uses, [&](const std::string& used) {
      return used == name || (seen.insert(used).second && std::ranges::any_of(versions_[used], [&](flecs::entity version) {
                                return reaches(version, name, seen);
                              }));
    });
  }

  std::unordered_map<std::string, std::vector<flecs::entity>> versions_;
  std::unordered_map<flecs::entity_t, std::vector<std::string>> used_;
};

void report(TemplateGroups& groups, std::vector<std::string> problems) {
  for (const std::string& problem : problems) {
    if (!std::ranges::contains(groups.problems, problem)) {
      detail::say(MessageLevel::Warning, "templates", "%s", problem.c_str());
    }
  }
  groups.problems = std::move(problems);
}

std::string named(flecs::entity templ) {
  return "\"" + std::string{templ.name().c_str()} + "\" of the template group \"" + templ.parent().name().c_str() + "\"";
}

// Every regular template with versions, and what is to be shown of it.
std::vector<detail::ShownVersion> versionsToShow(const flecs::world& world, const std::vector<flecs::entity>& enabled,
                                                 const TemplateGroups& groups, std::vector<std::string>& problems) {
  std::vector<detail::ShownVersion> versions;
  std::unordered_map<flecs::entity_t, std::size_t> places;
  const auto place = [&](flecs::entity regular) -> detail::ShownVersion& {
    const auto [at, added] = places.try_emplace(regular.id(), versions.size());
    if (added) {
      versions.push_back({.shown = regular, .others = {}});
    }
    return versions[at->second];
  };
  for (const flecs::entity group : templateGroupsOf(world)) {
    for (const flecs::entity version : versionsUnder(group)) {
      if (const flecs::entity regular = findTemplate(world, version.name().c_str()); regular.is_valid()) {
        place(regular).others.push_back(version);
      } else {
        problems.push_back(named(version) + " is not shown: there is no regular template of this name");
      }
    }
  }
  // One that was shown and is no template any more (the Inspector keeps deleted ones).
  for (const auto& [regular, shown] : groups.shown) {
    if (world.is_alive(regular) && world.is_alive(shown) && isTemplate(world.entity(regular))) {
      if (std::vector<flecs::entity>& others = place(world.entity(regular)).others;
          !std::ranges::contains(others, world.entity(shown)) && shown != regular) {
        others.push_back(world.entity(shown));
      }
    }
  }
  SelfUse containsItself{world};
  for (detail::ShownVersion& version : versions) {
    const flecs::entity regular = version.shown;
    for (const flecs::entity group : enabled) {
      const flecs::entity candidate = findGroupTemplate(group, regular.name().c_str());
      if (!candidate.is_valid()) {
        continue;
      }
      if (!containsItself(candidate)) {
        version.shown = candidate;
        for (const flecs::entity other : enabled) {
          if (const flecs::entity instead = findGroupTemplate(other, regular.name().c_str());
              other != group && other.get<TemplateGroup>().priority == group.get<TemplateGroup>().priority &&
              instead.is_valid() && instead != candidate) {
            problems.push_back("the template groups \"" + std::string{group.name().c_str()} + "\" and \"" +
                               other.name().c_str() + "\" have the same priority and both a version of \"" +
                               regular.name().c_str() + "\": that of the first by name is shown");
          }
        }
        break;
      }
      problems.push_back(named(candidate) + " is not shown: it would contain itself");
    }
    if (version.shown != regular) {
      std::erase(version.others, version.shown);
      version.others.push_back(regular);
    }
  }
  return versions;
}

}  // namespace

flecs::entity makeTemplateGroup(const flecs::world& world, std::string_view name, int priority) {
  (void)templateScope(world);  // the components of templates
  world.component<TemplateGroup>();
  world.component<detail::ExactTemplate>();
  world.component<detail::InTemplateGroups>();
  const flecs::entity scope = groupScope(world);
  const std::string text{name};
  if (text.empty()) {
    return {};
  }
  if (const flecs::entity there = scope.lookup(text.c_str()); there.is_valid()) {
    setTemplateGroupPriority(there, priority);
    return there;
  }
  if (!world.has<TemplateGroups>()) {
    world.set<TemplateGroups>({});
    // Only marks: which version is shown is looked at when templates are synced.
    const auto themed = [](flecs::entity entity) {
      if (TemplateGroups* groups = groupsOf(entity.world())) {
        groups->enabledChanged = true;
      }
    };
    world.observer().with<Theme>().event(flecs::OnSet).each(themed);
    world.observer().with<Themes>().event(flecs::OnSet).each(themed);
    world.observer()
        .with<Template>()
        .query_flags(EcsQueryMatchPrefab | EcsQueryMatchDisabled)
        .event(flecs::OnAdd)
        .event(flecs::OnRemove)
        .each([](flecs::entity entity) { detail::instancesInTemplatesChanged(entity.world()); });
  }
  groupsOf(world)->enabledChanged = true;  // a theme may name it already
  return world.entity()
      .child_of(scope)
      .set_name(text.c_str())
      .set<TemplateGroup>({.priority = priority})
      .add(flecs::OrderedChildren);
}

flecs::entity findTemplateGroup(const flecs::world& world, std::string_view name) {
  if (!world.has<TemplateGroups>() || name.empty()) {
    return {};
  }
  return groupScope(world).lookup(std::string{name}.c_str());
}

std::vector<flecs::entity> templateGroupsOf(const flecs::world& world) {
  return world.has<TemplateGroups>() ? detail::childrenOf(groupScope(world)) : std::vector<flecs::entity>{};
}

void enableTemplateGroup(flecs::entity group, bool enabled) {
  if (!isGroup(group) || group.get<TemplateGroup>().enabled == enabled) {
    return;
  }
  group.get_mut<TemplateGroup>().enabled = enabled;
  if (TemplateGroups* groups = groupsOf(group.world())) {
    groups->enabledChanged = true;
  }
}

void setTemplateGroupPriority(flecs::entity group, int priority) {
  if (!isGroup(group) || group.get<TemplateGroup>().priority == priority) {
    return;
  }
  group.get_mut<TemplateGroup>().priority = priority;
  detail::instancesInTemplatesChanged(group.world());  // also when the order stays: a problem may be solved
}

bool renameTemplateGroup(flecs::entity group, std::string_view name) {
  const std::string to{name};
  if (!isGroup(group) || to.empty() || group.parent().lookup(to.c_str()).is_valid()) {
    return false;
  }
  const std::string from = group.name().c_str();
  const flecs::world world = group.world();
  group.set_name(to.c_str());
  for (NamedTheme theme : std::vector<NamedTheme>{themesOf(world).list}) {
    if (std::ranges::contains(theme.templateGroups, from)) {
      std::ranges::replace(theme.templateGroups, from, to);
      setThemeTemplateGroups(world, theme.name, std::move(theme.templateGroups));
    }
  }
  detail::instancesInTemplatesChanged(world);
  return true;
}

bool isTemplateGroupEnabled(flecs::entity group) {
  return isGroup(group) && (group.get<TemplateGroup>().enabled ||
                            std::ranges::contains(groupsOfTheme(group.world()), std::string{group.name().c_str()}));
}

flecs::entity detail::newGroupTemplate(flecs::entity group, std::string_view name) {
  if (!isGroup(group) || findGroupTemplate(group, name).is_valid()) {
    return {};
  }
  const IntoTemplateGroup into{group};
  return newTemplate(group.world(), name);
}

flecs::entity detail::newGroupVariant(flecs::entity group, flecs::entity regular) {
  if (!isGroup(group) || !isTemplate(regular) || findGroupTemplate(group, regular.name().c_str()).is_valid()) {
    return {};
  }
  const IntoTemplateGroup into{group};
  return newVariant(group.world(), regular.name().c_str(), regular);
}

flecs::entity findGroupTemplate(flecs::entity group, std::string_view name) {
  if (!isGroup(group) || name.empty()) {
    return {};
  }
  const std::string text{name};
  if (const flecs::entity found = group.lookup(text.c_str()); isTemplate(found)) {
    return found;
  }
  for (const flecs::entity other : templateGroupsOf(group.world())) {
    if (const flecs::entity found = other.lookup(text.c_str()); isTemplate(found) && isFor(found, group)) {
      return found;
    }
  }
  return {};
}

std::vector<flecs::entity> groupTemplatesOf(flecs::entity group) {
  std::vector<flecs::entity> templates;
  if (isGroup(group)) {
    templates = versionsUnder(group);
    for (const flecs::entity other : templateGroupsOf(group.world())) {
      if (other != group) {
        std::ranges::copy_if(versionsUnder(other), std::back_inserter(templates),
                             [&](flecs::entity version) { return isFor(version, group); });
      }
    }
  }
  return templates;
}

std::vector<flecs::entity> groupsOfTemplate(flecs::entity templ) {
  std::vector<flecs::entity> groups;
  if (!isTemplate(templ)) {
    return groups;
  }
  if (const detail::InTemplateGroups* in = templ.try_get<detail::InTemplateGroups>()) {
    const flecs::world world = templ.world();
    std::ranges::transform(in->groups, std::back_inserter(groups), [&](flecs::entity_t id) { return world.entity(id); });
    std::erase_if(groups, [](flecs::entity group) { return !isGroup(group); });
  } else if (const flecs::entity group = detail::templateGroupOf(templ); group.is_valid()) {
    groups.push_back(group);
  }
  return groups;
}

bool setGroupsOfTemplate(flecs::entity templ, const std::vector<flecs::entity>& groups) {
  const flecs::entity before = detail::templateGroupOf(templ);
  if (!before.is_valid() || groups.empty() || !std::ranges::all_of(groups, [&](flecs::entity group) {
        const flecs::entity there = isGroup(group) ? findGroupTemplate(group, templ.name().c_str()) : flecs::entity{};
        return isGroup(group) && (!there.is_valid() || there == templ);
      })) {
    return false;
  }
  detail::InTemplateGroups in;
  for (const flecs::entity group : groups) {
    if (!std::ranges::contains(in.groups, group.id())) {
      in.groups.push_back(group.id());
    }
  }
  if (before != groups.front()) {
    templ.child_of(groups.front());
  }
  if (in.groups.size() > 1) {
    templ.set<detail::InTemplateGroups>(std::move(in));
  } else {
    templ.remove<detail::InTemplateGroups>();
  }
  detail::instancesInTemplatesChanged(templ.world());
  return true;
}

flecs::entity detail::templateGroupOf(flecs::entity templ) {
  if (!isTemplate(templ)) {
    return {};
  }
  const flecs::entity parent = templ.parent();
  return isGroup(parent) ? parent : flecs::entity{};
}

flecs::entity shownTemplate(flecs::entity templ) { return detail::shownVersion(templ); }

std::vector<std::string> templateGroupProblems(const flecs::world& world) {
  const TemplateGroups* groups = groupsOf(world);
  return groups != nullptr ? groups->problems : std::vector<std::string>{};
}

// --- For templates.cpp, files and the Inspector ---

flecs::entity detail::scopeForNew(const flecs::world& world) {
  const TemplateGroups* groups = groupsOf(world);
  return groups != nullptr && groups->making != 0 ? world.entity(groups->making) : templateScope(world);
}

flecs::entity detail::regularVersion(flecs::entity templ) {
  if (!templateGroupOf(templ).is_valid()) {
    return templ;
  }
  const flecs::entity regular = findTemplate(templ.world(), templ.name().c_str());
  return regular.is_valid() ? regular : templ;
}

flecs::entity detail::shownVersion(flecs::entity templ) {
  if (!isTemplate(templ)) {
    return templ;
  }
  const flecs::world world = templ.world();
  const TemplateGroups* groups = groupsOf(world);
  if (groups == nullptr) {
    return templ;
  }
  const flecs::entity regular = regularVersion(templ);
  const auto at = groups->shown.find(regular.id());
  return at != groups->shown.end() && world.is_alive(at->second) && isTemplate(world.entity(at->second))
             ? world.entity(at->second)
             : regular;
}

std::vector<flecs::entity> detail::versionsInGroups(flecs::entity templ) {
  std::vector<flecs::entity> versions;
  if (!isTemplate(templ) || templateGroupOf(templ).is_valid()) {
    return versions;
  }
  for (const flecs::entity group : templateGroupsOf(templ.world())) {
    if (const flecs::entity version = group.lookup(templ.name().c_str()); isTemplate(version)) {
      versions.push_back(version);
    }
  }
  return versions;
}

void detail::instancesInTemplatesChanged(const flecs::world& world) {
  if (TemplateGroups* groups = groupsOf(world)) {
    groups->templatesChanged = true;
  }
}

bool detail::followsShownVersion(flecs::entity instance, flecs::entity from) {
  if (instance.has<ExactTemplate>()) {
    return false;
  }
  if (const flecs::entity parent = instance.parent(); parent.is_valid() && parent.has<ExactTemplate>()) {
    return false;
  }
  return !templateGroupOf(instance).is_valid() || instance.name() != from.name();
}

bool detail::showGroupTemplates(const flecs::world& world) {
  TemplateGroups* groups = groupsOf(world);
  if (groups == nullptr || groups->held || (!groups->enabledChanged && !groups->templatesChanged)) {
    return false;
  }
  PLUM_ZONE_SCOPED;
  const std::vector<flecs::entity> enabled = enabledGroups(world);
  std::vector<flecs::entity_t> ids;
  std::ranges::transform(enabled, std::back_inserter(ids), [](flecs::entity e) { return e.id(); });
  std::vector<std::string> problems;
  for (const std::string& name : groupsOfTheme(world)) {
    if (!findTemplateGroup(world, name).is_valid()) {
      problems.push_back("the theme in use names the template group \"" + name + "\", which there is not");
    }
  }
  const bool look = groups->templatesChanged || ids != groups->enabled || problems != groups->missing;
  groups->missing = problems;
  groups->enabledChanged = false;
  groups->templatesChanged = false;
  if (!look) {
    return false;  // another theme, or new colors, with the same groups
  }
  const std::vector<ShownVersion> versions = versionsToShow(world, enabled, *groups, problems);
  report(*groups, std::move(problems));
  groups->enabled = std::move(ids);
  groups->shown.clear();
  for (const ShownVersion& version : versions) {
    if (templateGroupOf(version.shown).is_valid()) {
      groups->shown.emplace(regularVersion(version.shown).id(), version.shown.id());
    }
  }
  return switchInstances(world, versions);
}

std::vector<detail::ShownVersion> detail::versionsShown(const flecs::world& world) {
  std::vector<ShownVersion> versions;
  if (const TemplateGroups* groups = groupsOf(world)) {
    for (const auto& [regular, shown] : groups->shown) {
      if (world.is_alive(regular) && world.is_alive(shown)) {
        versions.push_back({.shown = world.entity(shown), .others = {world.entity(regular)}});
      }
    }
  }
  return versions;
}

void detail::showVersionsIn(flecs::entity templ) {
  const flecs::world world = templ.world();
  if (const std::vector<ShownVersion> versions = versionsShown(world); !versions.empty()) {
    switchInstances(world, versions, templ);
  }
}

bool detail::holdGroups(const flecs::world& world, bool hold) {
  TemplateGroups* groups = groupsOf(world);
  return groups != nullptr && std::exchange(groups->held, hold) != hold;
}

std::vector<flecs::entity> detail::allTemplatesOf(const flecs::world& world) {
  std::vector<flecs::entity> templates = templatesOf(world);
  for (const flecs::entity group : templateGroupsOf(world)) {
    std::ranges::copy(versionsUnder(group), std::back_inserter(templates));
  }
  return templates;
}

bool detail::holdsGroupVersions(flecs::entity templ) {
  if (!isTemplate(templ) || !templ.world().has<TemplateGroups>()) {
    return false;
  }
  const auto holds = [](this const auto& self, flecs::entity entity) -> bool {
    int guard = 0;
    for (flecs::entity node = nodeOf(entity); node.is_valid() && guard < 64; node = nodeOf(node), ++guard) {
      if (templateGroupOf(node).is_valid()) {
        return true;
      }
    }
    return std::ranges::any_of(childrenOf(entity), self);
  };
  return holds(templ);
}

bool detail::usesAnyVersion(flecs::entity templ, flecs::entity other) {
  if (!isTemplate(templ) || !isTemplate(other)) {
    return false;
  }
  const flecs::entity regular = regularVersion(other);
  if (regularVersion(templ) == regular) {
    return templ == other;
  }
  std::vector<flecs::entity> versions = versionsInGroups(regular);
  versions.push_back(regular);
  return std::ranges::any_of(versions, [&](flecs::entity version) { return usesTemplate(templ, version); });
}

detail::IntoTemplateGroup::IntoTemplateGroup(flecs::entity group) : group_{group} {
  if (TemplateGroups* groups = isGroup(group) ? groupsOf(group.world()) : nullptr) {
    before_ = std::exchange(groups->making, group.id());
  }
}
detail::IntoTemplateGroup::~IntoTemplateGroup() {
  if (TemplateGroups* groups = isGroup(group_) ? groupsOf(group_.world()) : nullptr) {
    groups->making = before_;
  }
}

}  // namespace plum
