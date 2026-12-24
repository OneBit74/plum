// SPDX-License-Identifier: MPL-2.0
// Behaviors: see behaviors.hpp. ALGORITHMS.md ("Behaviors") describes the checking.
#include "plum/ecs/behaviors.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <unordered_set>

#include "behaviors_detail.hpp"
#include "plum/core/message.hpp"
#include "plum/core/profiling.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/templates.hpp"

namespace plum {

namespace detail {

// Singleton: the behaviors by name, and what updateBehaviors() has to look at.
struct BehaviorRegistry {
  std::vector<std::shared_ptr<const BehaviorDefinition>> definitions;
  std::vector<flecs::entity_t> pending;  // Behaviors set or removed, or perhaps other parts
  bool all{false};                       // a new definition
  std::unordered_set<std::string> printed;  // messages on stderr, each once while it holds
};

}  // namespace detail

namespace {

using detail::AttachedBehavior;
using detail::AttachedBehaviors;
using detail::BehaviorDefinition;
using detail::BehaviorRegistry;

std::shared_ptr<const BehaviorDefinition> find(const flecs::world& world, std::string_view name) {
  const BehaviorRegistry* registry = world.try_get<BehaviorRegistry>();
  if (registry == nullptr) {
    return nullptr;
  }
  const auto at = std::ranges::find(registry->definitions, name, [](const auto& d) { return std::string_view{d->name}; });
  return at != registry->definitions.end() ? *at : nullptr;
}

bool switchedOff(flecs::entity entity) {
  for (flecs::entity e = entity; e.is_valid() && e.id() != 0; e = e.parent()) {
    if (e.has<BehaviorsOff>()) {
      return true;
    }
  }
  return false;
}

// The entity's behaviors that are to run, each name once.
std::vector<std::string> namesOn(flecs::entity entity) {
  std::vector<std::string> names;
  if (switchedOff(entity)) {
    return names;
  }
  if (const Behaviors* behaviors = entity.try_get<Behaviors>()) {
    for (const std::string& name : behaviors->names) {
      if (!std::ranges::contains(names, name)) {
        names.push_back(name);
      }
    }
  }
  return names;
}

// What the entity's part `name` is called there (see PartAlias); null: just that.
const std::string* aliasOf(flecs::entity entity, std::string_view name) {
  const Behaviors* behaviors = entity.try_get<Behaviors>();
  if (behaviors == nullptr) {
    return nullptr;
  }
  const auto at = std::ranges::find_if(behaviors->aliases, [&](const PartAlias& a) { return a.name == name && !a.part.empty(); });
  return at != behaviors->aliases.end() ? &at->part : nullptr;
}

std::vector<flecs::entity> findParts(flecs::entity entity, const BehaviorDefinition& definition) {
  std::vector<flecs::entity> parts;
  for (const BehaviorPart& wanted : definition.parts) {
    parts.push_back(behaviorPart(entity, wanted.name));
  }
  return parts;
}

// Why `name` cannot run on `entity`; `definition` is null when nobody registered it.
std::vector<BehaviorProblem> problemsOf(flecs::entity entity, const std::string& name,
                                        const BehaviorDefinition* definition) {
  if (definition == nullptr) {
    return {{.entity = entity, .behavior = name, .part = {}, .message = "behavior \"" + name + "\" is not registered"}};
  }
  std::vector<BehaviorProblem> problems;
  const std::vector<flecs::entity> parts = findParts(entity, *definition);
  for (std::size_t i = 0; i < parts.size(); ++i) {
    const BehaviorPart& wanted = definition->parts[i];
    if (!wanted.optional && !parts[i].is_valid()) {
      const std::string* alias = aliasOf(entity, wanted.name);
      problems.push_back({.entity = entity,
                          .behavior = name,
                          .part = wanted.name,
                          .message = "behavior \"" + name + "\" needs the part \"" + wanted.name + "\", which is missing" +
                                     (alias != nullptr ? " (its alias \"" + *alias + "\" names no part)" : "")});
    }
  }
  return problems;
}

template <typename Visit>
void eachChild(flecs::entity entity, const Visit& visit) {
  std::vector<flecs::entity> children;
  entity.children([&](flecs::entity child) { children.push_back(child); });
  for (const flecs::entity child : children) {
    visit(child);
  }
}

// The subtree's entities and bindings before a behavior runs, to tell what it added.
struct Before {
  std::unordered_set<flecs::entity_t> entities;
  std::unordered_set<const detail::Binding*> bindings;

  explicit Before(flecs::entity entity) { collect(entity); }

  void added(flecs::entity entity, AttachedBehavior& into) const {
    if (const Bindings* bound = entity.try_get<Bindings>()) {
      for (const auto& binding : bound->list) {
        if (!bindings.contains(binding.get())) {
          into.bindings.emplace_back(entity, binding);
        }
      }
    }
    eachChild(entity, [&](flecs::entity child) {
      if (entities.contains(child.id())) {
        added(child, into);
      } else if (!child.has<WidgetPart>()) {  // those belong to a widget it configured
        into.made.push_back(child);
      }
    });
  }

 private:
  void collect(flecs::entity entity) {
    entities.insert(entity.id());
    if (const Bindings* bound = entity.try_get<Bindings>()) {
      for (const auto& binding : bound->list) {
        bindings.insert(binding.get());
      }
    }
    eachChild(entity, [&](flecs::entity child) { collect(child); });
  }
};

void detach(AttachedBehavior& attached) {
  for (const auto& [entity, binding] : attached.bindings) {
    if (!entity.is_alive()) {
      continue;
    }
    binding->ended();
    if (Bindings* bound = entity.try_get_mut<Bindings>()) {
      std::erase(bound->list, binding);
    }
  }
  for (const flecs::entity made : attached.made) {
    if (made.is_alive()) {
      made.destruct();
    }
  }
}

void writeErrors(const flecs::world& world, flecs::entity entity, std::vector<std::string> messages) {
  const BehaviorErrors* old = entity.try_get<BehaviorErrors>();
  if (old == nullptr ? messages.empty() : old->messages == messages) {
    return;
  }
  const flecs::entity templ = templateOf(entity);
  const std::string where = templ.is_valid() ? "template \"" + std::string{templ.name().c_str()} + "\": " : "";
  std::unordered_set<std::string>& printed = world.ensure<BehaviorRegistry>().printed;
  if (old != nullptr) {
    for (const std::string& message : old->messages) {
      if (!std::ranges::contains(messages, message)) {
        printed.erase(where + message);
      }
    }
  }
  for (const std::string& message : messages) {
    if (printed.insert(where + message).second) {
      detail::say(MessageLevel::Warning, "plum", "%s%s", where.c_str(), message.c_str());
    }
  }
  if (messages.empty()) {
    entity.remove<BehaviorErrors>();
  } else {
    entity.set<BehaviorErrors>({std::move(messages)});
  }
}

// Makes the behaviors that run on `entity` those it names, with the parts it has now.
bool reconcile(const flecs::world& world, flecs::entity entity) {
  if (!entity.is_alive() || entity.has(flecs::Prefab)) {
    return false;
  }
  std::vector<AttachedBehavior> attached;
  if (AttachedBehaviors* old = entity.try_get_mut<AttachedBehaviors>()) {
    attached = std::move(old->list);
    old->list.clear();
  }
  const std::vector<std::string> names = namesOn(entity);
  bool changed = false;
  std::erase_if(attached, [&](AttachedBehavior& a) {
    if (std::ranges::contains(names, a.definition->name) && a.parts == findParts(entity, *a.definition)) {
      return false;
    }
    detach(a);
    changed = true;
    return true;
  });
  std::vector<std::string> errors;
  for (const std::string& name : names) {
    if (std::ranges::contains(attached, name, [](const AttachedBehavior& a) { return a.definition->name; })) {
      continue;
    }
    const std::shared_ptr<const BehaviorDefinition> definition = find(world, name);
    const std::vector<BehaviorProblem> problems = problemsOf(entity, name, definition.get());
    if (!problems.empty()) {
      std::ranges::transform(problems, std::back_inserter(errors), &BehaviorProblem::message);
      continue;
    }
    AttachedBehavior made{.definition = definition, .parts = findParts(entity, *definition), .made = {}, .bindings = {}};
    const Before before{entity};
    definition->run(entity, made.parts);
    changed = true;
    if (!entity.is_alive()) {
      return true;  // the behavior deleted its entity
    }
    before.added(entity, made);
    attached.push_back(std::move(made));
  }
  writeErrors(world, entity, std::move(errors));
  if (!attached.empty()) {
    entity.set<AttachedBehaviors>({std::move(attached)});
  } else if (entity.has<AttachedBehaviors>()) {
    entity.remove<AttachedBehaviors>();
  }
  if (changed) {
    markLayoutDirty(entity);
  }
  return changed;
}

// Entities with Behaviors in the subtree, inner ones first.
void collectInnerFirst(flecs::entity entity, std::vector<flecs::entity>& into) {
  eachChild(entity, [&](flecs::entity child) { collectInnerFirst(child, into); });
  if (entity.has<Behaviors>()) {
    into.push_back(entity);
  }
}

int depthOf(flecs::entity entity) {
  int depth = 0;
  for (flecs::entity e = entity.parent(); e.is_valid() && e.id() != 0; e = e.parent()) {
    ++depth;
  }
  return depth;
}

}  // namespace

bool detail::addBehavior(const flecs::world& world, BehaviorDefinition definition) {
  registerBehaviorComponents(world);
  if (definition.name.empty() || find(world, definition.name) != nullptr) {
    detail::say(MessageLevel::Warning, "plum", "behavior \"%s\" not registered: the name is %s", definition.name.c_str(),
                definition.name.empty() ? "empty" : "taken");
    return false;
  }
  BehaviorRegistry& registry = world.ensure<BehaviorRegistry>();
  registry.definitions.push_back(std::make_shared<const BehaviorDefinition>(std::move(definition)));
  registry.all = true;  // entities that already name it
  return true;
}

void detail::checkBehaviorsAround(flecs::entity instance) {
  const flecs::world world = instance.world();
  BehaviorRegistry* registry = world.try_get_mut<BehaviorRegistry>();
  if (registry == nullptr || registry->all || world.count<Behaviors>() == 0) {
    return;
  }
  std::vector<flecs::entity> entities;
  collectInnerFirst(instance, entities);
  for (flecs::entity e = instance.parent(); e.is_valid() && e.id() != 0; e = e.parent()) {
    if (e.has<Behaviors>()) {
      entities.push_back(e);
    }
  }
  std::ranges::transform(entities, std::back_inserter(registry->pending), [](flecs::entity e) { return e.id(); });
}

void detail::runBehaviors(flecs::entity instance) {
  if (!instance.is_valid()) {
    return;
  }
  const flecs::world world = instance.world();
  if (!instance.has<InstanceOf>()) {
    return;  // in an event handler flecs defers: its components arrive later, Behaviors marked then
  }
  if (instance.has(flecs::Prefab)) {
    return;  // a nested instance of a template
  }
  std::vector<flecs::entity> entities;
  collectInnerFirst(instance, entities);
  if (entities.empty()) {
    return;
  }
  registerBehaviorComponents(world);
  for (const flecs::entity entity : entities) {
    reconcile(world, entity);
  }
}

std::vector<std::string> behaviorNames(const flecs::world& world) {
  std::vector<std::string> names;
  if (const BehaviorRegistry* registry = world.try_get<BehaviorRegistry>()) {
    std::ranges::transform(registry->definitions, std::back_inserter(names), [](const auto& d) { return d->name; });
  }
  return names;
}

std::vector<BehaviorPart> behaviorParts(const flecs::world& world, std::string_view name) {
  const std::shared_ptr<const BehaviorDefinition> definition = find(world, name);
  return definition != nullptr ? definition->parts : std::vector<BehaviorPart>{};
}

flecs::entity behaviorPart(flecs::entity entity, std::string_view name) {
  if (!entity.is_valid() || !entity.is_alive()) {
    return {};
  }
  const std::string* alias = aliasOf(entity, name);
  return part(entity, alias != nullptr ? std::string_view{*alias} : name);
}

std::vector<BehaviorProblem> behaviorProblems(flecs::entity entity) {
  std::vector<BehaviorProblem> problems;
  if (!entity.is_valid() || !entity.is_alive()) {
    return problems;
  }
  std::vector<flecs::entity> entities;
  collectInnerFirst(entity, entities);
  for (const flecs::entity e : entities) {
    for (const std::string& name : namesOn(e)) {
      std::ranges::move(problemsOf(e, name, find(e.world(), name).get()), std::back_inserter(problems));
    }
  }
  return problems;
}

bool updateBehaviors(const flecs::world& world) {
  const BehaviorRegistry* registry = world.try_get<BehaviorRegistry>();
  if (registry == nullptr || (registry->pending.empty() && !registry->all)) {
    return false;
  }
  PLUM_ZONE_SCOPED;
  bool changed = false;
  // Behaviors can make entities with behaviors: those follow in the same call. The bound is
  // for behaviors that make themselves again; what is left waits for the next frame.
  for (int round = 0; round < 16; ++round) {
    BehaviorRegistry& reg = world.ensure<BehaviorRegistry>();
    std::vector<flecs::entity_t> ids = std::exchange(reg.pending, {});
    if (std::exchange(reg.all, false)) {
      world.each([&](flecs::entity entity, const Behaviors&) { ids.push_back(entity.id()); });
    }
    if (ids.empty()) {
      break;
    }
    std::unordered_set<flecs::entity_t> seen;
    std::vector<std::pair<int, flecs::entity>> entities;
    for (const flecs::entity_t id : ids) {
      const flecs::entity entity = world.entity(id);
      if (entity.is_alive() && seen.insert(id).second) {
        entities.emplace_back(depthOf(entity), entity);
      }
    }
    // Inner instances before those around them.
    std::ranges::stable_sort(entities, std::ranges::greater{}, &std::pair<int, flecs::entity>::first);
    for (const auto& [depth, entity] : entities) {
      changed = reconcile(world, entity) || changed;
    }
  }
  return changed;
}

void registerBehaviorComponents(const flecs::world& world) {
  world.component<Behaviors>();
  world.component<BehaviorsOff>();
  world.component<BehaviorErrors>();
  world.component<AttachedBehaviors>();
  if (world.has<BehaviorRegistry>()) {
    return;
  }
  world.set<BehaviorRegistry>({});
  // Only marks: behaviors create event handlers, which cannot be done while events run.
  world.observer<const Behaviors>()
      .event(flecs::OnSet)
      .event(flecs::OnRemove)
      .each([](flecs::entity entity, const Behaviors&) {
        const flecs::world real = entity.world().get_world();
        if (ecs_should_quit(real.c_ptr())) {
          return;
        }
        if (BehaviorRegistry* registry = real.try_get_mut<BehaviorRegistry>()) {
          registry->pending.push_back(entity.id());
        }
      });
}

}  // namespace plum
