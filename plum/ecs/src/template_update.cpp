// SPDX-License-Identifier: MPL-2.0
// updateTemplate: turns a template into a newly read one, keeping the entities both have.
// ALGORITHMS.md ("Template update") describes the matching.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <flecs.h>

#include "clone_detail.hpp"
#include "entity_tree_walk.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/templates.hpp"
#include "template_nodes.hpp"
#include "templates_detail.hpp"
#include "template_types.hpp"
#include "value_json.hpp"

namespace plum {
namespace {

using detail::childrenOf;
using detail::eachMember;
using detail::isInstanceRoot;
using detail::ScratchValue;

// The id of the entity it was made from, also when that is gone; 0 without one.
flecs::entity_t nodeIdOf(flecs::entity entity) {
  const InstanceOf* of = entity.try_get<InstanceOf>();
  return of != nullptr ? of->node : 0;
}
std::string partName(flecs::entity entity) {
  const Part* part = entity.try_get<Part>();
  return part != nullptr ? part->name : "";
}
bool isHandler(flecs::entity entity) { return entity.has(flecs::Observer) || entity.has(flecs::System); }

// The components of `entity` that files hold.
std::vector<flecs::entity> fileComponents(flecs::entity entity) {
  std::vector<flecs::entity> components;
  entity.each([&](flecs::id id) {
    if (!id.is_pair() && detail::isFileComponent(id.entity())) {
      components.push_back(id.entity());
    }
  });
  std::ranges::sort(components, {}, [](flecs::entity c) { return c.id(); });
  return components;
}

// Which entities of a template (`made`) are which of another one (`existing`).
class Matcher {
 public:
  Matcher(flecs::entity existing, flecs::entity made) : world_{existing.world()}, existing_{existing}, made_{made} {}

  /// Two versions of one template: what they are variants of does not tell their entities
  /// apart, and entities both have from there belong together.
  void ofVersions() {
    for (const flecs::entity version : {existing_, made_}) {
      // By the entity: one the Inspector deleted is no template (baseOf()) any more.
      for (flecs::entity base = detail::nodeOf(version); base.is_valid() && base.has<Template>(); base = baseOf(base)) {
        baseNodes_.merge(detail::nodesOf(base));
      }
    }
    std::unordered_map<flecs::entity_t, flecs::entity> byOrigin;
    eachBelow(existing_, [&](flecs::entity e) { eachOrigin(e, [&](flecs::entity_t id) { byOrigin.emplace(id, e); }); });
    pair(made_, existing_);
    eachBelow(made_, [&](flecs::entity m) {
      eachOrigin(m, [&](flecs::entity_t id) {
        if (const auto found = byOrigin.find(id); found != byOrigin.end() && fits(m, found->second)) {
          pair(m, found->second);
        }
      });
    });
  }
  void run() {
    pair(made_, existing_);
    std::unordered_map<std::string, flecs::entity> parts;
    eachPart(existing_, "", [&](const std::string& path, flecs::entity e) { parts.emplace(path, e); });
    eachPart(made_, "", [&](const std::string& path, flecs::entity m) {
      const auto found = parts.find(path);
      if (found != parts.end() && fits(m, found->second)) {
        pair(m, found->second);
      }
    });
    eachBelow(existing_, [&](flecs::entity e) {
      if (const flecs::entity holding = isInherited(e) ? detail::instanceHolding(e) : flecs::entity{}; holding.is_valid()) {
        inherited_[holding.id()].emplace(originOf(e), e);
      }
    });
    match(made_);
  }

  void pair(flecs::entity made, flecs::entity existing) {
    targets_.emplace(made.id(), existing);
    taken_.insert(existing.id());
  }
  // The entity of the result that `made` stands for: the existing one, else itself.
  [[nodiscard]] flecs::entity target(flecs::entity made) const {
    const auto found = targets_.find(made.id());
    return found != targets_.end() ? found->second : made;
  }
  [[nodiscard]] bool isPaired(flecs::entity made) const { return targets_.contains(made.id()); }
  [[nodiscard]] bool isTaken(flecs::entity existing) const { return taken_.contains(existing.id()); }
  /// made -> existing
  [[nodiscard]] const std::unordered_map<flecs::entity_t, flecs::entity>& pairs() const { return targets_; }

 private:
  template <class F>
  void eachBelow(flecs::entity entity, const F& visit) const {
    for (const flecs::entity child : childrenOf(entity)) {
      visit(child);
      eachBelow(child, visit);
    }
  }
  // The entity and what it comes from in the templates its version is a variant of.
  template <class F>
  void eachOrigin(flecs::entity entity, const F& visit) const {
    visit(entity.id());
    for (flecs::entity_t id = nodeIdOf(entity); baseNodes_.contains(id); id = nodeIdOf(world_.entity(id))) {
      visit(id);
    }
  }
  // What it was made from; 0 for the template's own, which include (ofVersions) what it has
  // as a variant.
  [[nodiscard]] flecs::entity_t originOf(flecs::entity entity) const {
    flecs::entity_t id = nodeIdOf(entity);
    while (baseNodes_.contains(id)) {
      id = nodeIdOf(world_.entity(id));
    }
    return id;
  }
  // Part of a nested instance, which its own template makes; not the root of one (use()).
  [[nodiscard]] bool isInherited(flecs::entity entity) const {
    const flecs::entity_t origin = originOf(entity);
    return origin != 0 && !world_.entity(origin).has<Template>();
  }
  [[nodiscard]] bool isNested(flecs::entity entity) const {
    const flecs::entity_t origin = originOf(entity);
    return origin != 0 && (world_.entity(origin).has<Template>() || isInstanceRoot(world_.entity(origin)));
  }
  // Both free, and both plain or instances of the same template.
  [[nodiscard]] bool fits(flecs::entity made, flecs::entity existing) const {
    return !targets_.contains(made.id()) && !taken_.contains(existing.id()) && originOf(made) == originOf(existing);
  }

  // The template's own named entities by the path part() finds them by, the first of a path.
  template <class F>
  void eachPart(flecs::entity entity, const std::string& scope, const F& visit) const {
    for (const flecs::entity child : childrenOf(entity)) {
      const std::string name = partName(child);
      if (!name.empty() && !isInherited(child)) {
        visit(scope + name, child);
      }
      const bool instance = isNested(child);
      if (!instance) {
        eachPart(child, scope, visit);
      } else if (!name.empty()) {
        eachPart(child, scope + name + ".", visit);
      }
    }
  }
  // One of a nested instance that the instance has put elsewhere, or had.
  void matchMoved(flecs::entity made) {
    const flecs::entity holding = detail::instanceHolding(made);
    const auto pairOf = holding.is_valid() ? targets_.find(holding.id()) : targets_.end();
    const auto parts = pairOf != targets_.end() ? inherited_.find(pairOf->second.id()) : inherited_.end();
    if (parts == inherited_.end()) {
      return;
    }
    if (const auto found = parts->second.find(originOf(made)); found != parts->second.end() && fits(made, found->second)) {
      pair(made, found->second);
    }
  }
  // The children of matched parents: those of nested instances by the entity they come
  // from (wherever that is in the instance), then by part, by equal contents (renamed, or without a name with others added
  // before them), and what has no name by its place.
  void match(flecs::entity made) {
    const std::vector<flecs::entity> children = childrenOf(made);
    if (const auto parent = targets_.find(made.id()); parent != targets_.end()) {
      const std::vector<flecs::entity> candidates = childrenOf(parent->second);
      const auto pass = [&](const auto& same) {
        for (const flecs::entity child : children) {
          if (isHandler(child)) {
            continue;
          }
          const auto found = std::ranges::find_if(candidates, [&](flecs::entity c) {
            return !isHandler(c) && fits(child, c) && same(child, c);
          });
          if (found != candidates.end()) {
            pair(child, *found);
          }
        }
      };
      pass([this](flecs::entity m, flecs::entity) { return isInherited(m); });
      pass([](flecs::entity m, flecs::entity e) { return !partName(m).empty() && partName(m) == partName(e); });
      pass([this](flecs::entity m, flecs::entity e) { return contents(m) == contents(e); });
      pass([](flecs::entity m, flecs::entity e) { return partName(m).empty() && partName(e).empty(); });
    }
    for (const flecs::entity child : children) {
      if (!targets_.contains(child.id()) && isInherited(child)) {
        matchMoved(child);
      }
      match(child);
    }
  }
  // The entity's components and its subtree's as text, without part names of its own and
  // references.
  const std::string& contents(flecs::entity entity) {
    if (const auto known = contents_.find(entity.id()); known != contents_.end()) {
      return known->second;
    }
    std::string text = std::to_string(originOf(entity)) + "{";
    for (const flecs::entity component : fileComponents(entity)) {
      if (component == world_.component<Part>()) {
        continue;
      }
      text += std::to_string(component.id()) + ":";
      eachMember(component, [&](const ecs_member_t& member) {
        if (bool list = false; !detail::isEntityField(world_.entity(member.type), list)) {
          text += readField(entity, component, member.name).value_or("") + ",";
        }
      });
    }
    for (const flecs::entity child : childrenOf(entity)) {
      if (!isHandler(child)) {
        text += partName(child) + contents(child);
      }
    }
    return contents_.emplace(entity.id(), text + "}").first->second;
  }

  flecs::world world_;
  flecs::entity existing_;
  flecs::entity made_;
  std::unordered_set<flecs::entity_t> baseNodes_;
  std::unordered_map<flecs::entity_t, flecs::entity> targets_;  // new -> existing
  std::unordered_set<flecs::entity_t> taken_;                   // existing ones paired
  std::unordered_map<flecs::entity_t, std::string> contents_;
  // Existing entities of nested instances: by the instance, then by what they come from.
  std::unordered_map<flecs::entity_t, std::unordered_map<flecs::entity_t, flecs::entity>> inherited_;
};

class Updater {
 public:
  Updater(flecs::entity existing, flecs::entity made)
      : world_{existing.world()}, existing_{existing}, made_{made}, matcher_{existing, made} {}

  void run() {
    matcher_.run();

    std::vector<flecs::entity> entities;  // of the new template, parents first
    collect(made_, entities);
    for (const flecs::entity entity : entities) {
      pointAtTargets(entity);
    }
    // The tree as it was read: moving entities takes it apart.
    std::vector<std::vector<flecs::entity>> children;
    for (const flecs::entity entity : entities) {
      children.push_back(childrenOf(entity));
    }
    std::vector<flecs::entity> old;
    collect(existing_, old);
    // Parents first: an entity's new parent is in its final place by then, so no move can
    // put an entity below itself.
    for (std::size_t i = 0; i < entities.size(); ++i) {
      for (const flecs::entity child : children[i]) {
        move(target(child), target(entities[i]));
      }
    }
    for (const flecs::entity entity : entities) {
      if (const flecs::entity to = target(entity); to != entity) {
        copyComponents(entity, to);
        detail::moveParked(entity, to, [this](flecs::entity e) { return target(e); });
      }
    }
    std::vector<std::vector<flecs::entity>> wanted(entities.size());
    for (std::size_t i = 0; i < entities.size(); ++i) {
      std::ranges::transform(children[i], std::back_inserter(wanted[i]), [&](flecs::entity c) { return target(c); });
    }
    std::vector<flecs::entity> parents;
    std::ranges::transform(entities, std::back_inserter(parents), [&](flecs::entity e) { return target(e); });
    for (const flecs::entity entity : old) {
      if (!matcher_.isTaken(entity) && entity.is_alive() && !isHandler(entity)) {
        entity.destruct();
      }
    }
    for (const flecs::entity entity : entities) {
      if (entity != made_ && entity.is_alive() && matcher_.isPaired(entity)) {
        entity.destruct();
      }
    }
    // What it is a variant of, if anything.
    if (const flecs::entity_t base = nodeIdOf(made_); base != 0) {
      existing_.set<InstanceOf>({base});
    } else {
      existing_.remove<InstanceOf>();
    }
    detail::dropTemplate(made_);
    for (std::size_t i = 0; i < parents.size(); ++i) {
      order(parents[i], wanted[i]);
    }
    templateChanged(existing_);
  }

 private:
  [[nodiscard]] flecs::entity target(flecs::entity made) const { return matcher_.target(made); }

  // --- Making the existing one the new one ---

  void collect(flecs::entity entity, std::vector<flecs::entity>& into) const {
    into.push_back(entity);
    for (const flecs::entity child : childrenOf(entity)) {
      collect(child, into);
    }
  }
  // References between entities of the new template, to the entities that stay.
  void pointAtTargets(flecs::entity entity) const {
    for (const flecs::entity component : fileComponents(entity)) {
      eachMember(component, [&](const ecs_member_t& member) {
        bool list = false;
        if (!detail::isEntityField(world_.entity(member.type), list)) {
          return;
        }
        char* field = static_cast<char*>(ecs_get_mut_id(world_, entity, component)) + member.offset;
        if (list) {
          for (flecs::entity& reference : *reinterpret_cast<std::vector<flecs::entity>*>(field)) {
            reference = target(reference);
          }
        } else {
          auto& reference = *reinterpret_cast<flecs::entity*>(field);
          reference = target(reference);
        }
      });
    }
  }
  static void move(flecs::entity entity, flecs::entity parent) {
    if (entity.parent() == parent) {
      return;
    }
    if (entity.name().length() > 0 && parent.lookup(entity.name().c_str()).is_valid()) {
      entity.set_name(nullptr);  // names are unique among siblings
    }
    entity.child_of(parent);
  }
  void copyComponents(flecs::entity from, flecs::entity to) const {
    const std::vector<flecs::entity> components = fileComponents(from);
    for (const flecs::entity component : fileComponents(to)) {
      if (!std::ranges::contains(components, component)) {
        to.remove(component);
      }
    }
    for (const flecs::entity component : components) {
      const ecs_type_info_t* info = ecs_get_type_info(world_, component);
      if (info == nullptr || info->size == 0) {
        to.add(component);
        continue;
      }
      if (!to.has(component)) {
        // Through a copy: adding the component can move the one it is taken from.
        const ScratchValue value{world_, {.pointer = ecs_get_mut_id(world_, from, component), .type = component.id()}};
        ecs_set_id(world_, to, component, static_cast<std::size_t>(info->size), value.get());
        continue;
      }
      // Field by field: what files cannot hold (callbacks) stays as code set it.
      char* source = static_cast<char*>(ecs_get_mut_id(world_, from, component));
      char* into = static_cast<char*>(ecs_get_mut_id(world_, to, component));
      eachMember(component, [&](const ecs_member_t& member) {
        ecs_value_t field{.type = member.type, .ptr = into + member.offset};
        const ecs_value_t value{.type = member.type, .ptr = source + member.offset};
        ecs_value_copy(world_, &field, &value);
      });
      to.modified(component);
    }
    if (from.has<TemplateOverrides>()) {
      // A copy: adding the component to `to` can move where `from`'s is stored.
      TemplateOverrides overrides = from.get<TemplateOverrides>();
      to.set<TemplateOverrides>(std::move(overrides));
    } else {
      to.remove<TemplateOverrides>();
    }
  }
  // `wanted` first; event handlers after them.
  void order(flecs::entity parent, const std::vector<flecs::entity>& wanted) const {
    std::vector<flecs::entity_t> ids;
    std::ranges::transform(wanted, std::back_inserter(ids), [](flecs::entity e) { return e.id(); });
    std::vector<flecs::entity_t> now;
    for (const flecs::entity child : childrenOf(parent)) {
      now.push_back(child.id());
      if (!std::ranges::contains(wanted, child)) {
        ids.push_back(child.id());
      }
    }
    if (now == ids) {
      return;
    }
    parent.add(flecs::OrderedChildren);
    ecs_set_child_order(world_, parent, ids.data(), static_cast<std::int32_t>(ids.size()));
  }

  flecs::world world_;
  flecs::entity existing_;
  flecs::entity made_;
  Matcher matcher_;
};

}  // namespace

void detail::replaceTemplate(flecs::entity existing, flecs::entity made) { Updater{existing, made}.run(); }

std::unordered_map<flecs::entity_t, flecs::entity> detail::pairVersions(flecs::entity from, flecs::entity to) {
  Matcher matcher{from, to};
  matcher.ofVersions();
  matcher.run();
  return matcher.pairs();
}

}  // namespace plum
