// SPDX-License-Identifier: MPL-2.0
// Apply to template: what an instance or a variant does differently becomes its template's
// (applyChange() in templates.hpp). ALGORITHMS.md ("Apply to template") describes it.
#include "template_apply.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <flecs.h>

#include "entity_tree_walk.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/templates.hpp"
#include "template_nodes.hpp"
#include "templates_detail.hpp"
#include "value_json.hpp"

namespace plum {
namespace {

using Kind = TemplateChange::Kind;
using detail::childrenOf;
using detail::nodeOf;
using detail::ValueLocation;
using detail::valueOf;

bool alive(flecs::entity entity) { return entity.is_valid() && entity.is_alive(); }

// The entity of the instance whose template entity the change is about.
flecs::entity holderOf(const TemplateChange& change) {
  if (!alive(change.entity)) {
    return {};
  }
  return change.kind == Kind::EntityAdded ? change.entity.parent() : change.entity;
}

std::string quoted(flecs::entity entity) {
  const Part* part = entity.try_get<Part>();
  const std::string name = part != nullptr && !part->name.empty() ? part->name : std::string{entity.name().c_str()};
  return name.empty() ? "an entity without a name" : "\"" + name + "\"";
}

// An instance and its template, seen from the instance's side.
class Instance {
 public:
  Instance(flecs::entity instance, flecs::entity root)
      : root_{root}, nodes_{detail::nodesOf(root)}, map_{detail::mapInstance(instance, root, nodes_)} {
    for (const auto& [node, entity] : map_) {
      nodeOf_.emplace(entity.id(), node);
    }
  }

  [[nodiscard]] bool has(flecs::entity node) const { return map_.contains(node.id()); }
  [[nodiscard]] bool isFromTemplate(flecs::entity entity) const { return nodeOf_.contains(entity.id()); }
  // The first entity from inside the template's `node` that the instance has, which lacks that.
  [[nodiscard]] flecs::entity keptFrom(flecs::entity node) const {
    for (const flecs::entity child : childrenOf(node)) {
      const auto at = map_.find(child.id());
      if (const flecs::entity found = at != map_.end() ? at->second : keptFrom(child); found.is_valid()) {
        return found;
      }
    }
    return {};
  }

  // What a reference to `target` is in the template; nullopt: the template has nothing like it.
  [[nodiscard]] std::optional<flecs::entity_t> inTemplate(flecs::entity_t target) const {
    const flecs::world world = root_.world();
    if (target == 0 || !world.is_alive(target)) {
      return 0;
    }
    if (const auto at = nodeOf_.find(target); at != nodeOf_.end()) {
      return at->second;
    }
    const flecs::entity entity = world.entity(target);
    if (nodes_.contains(target) || entity.has<Template>()) {
      return target;
    }
    // A copy the instance no longer has: deleted ones wait for the Inspector's undo.
    const InstanceOf* of = entity.try_get<InstanceOf>();
    return of != nullptr && nodes_.contains(of->node) ? std::optional<flecs::entity_t>{0} : std::nullopt;
  }

 private:
  flecs::entity root_;
  std::unordered_set<flecs::entity_t> nodes_;
  detail::InstanceMap map_;
  std::unordered_map<flecs::entity_t, flecs::entity_t> nodeOf_;
};

// Everything a value refers to.
std::vector<flecs::entity_t> targetsIn(const flecs::world& world, const std::optional<ValueLocation>& value) {
  std::vector<flecs::entity_t> targets;
  if (value) {
    detail::redirectEntities(world, value->type, value->pointer, [&](flecs::entity_t target) {
      targets.push_back(target);
      return target;
    });
  }
  return targets;
}

// The first entity the value refers to that the template does not have, unless `known`.
flecs::entity strangerIn(const flecs::world& world, const std::optional<ValueLocation>& value, const Instance& instance,
                         const std::vector<flecs::entity_t>& known) {
  for (const flecs::entity_t target : targetsIn(world, value)) {
    if (!std::ranges::contains(known, target) && !instance.inTemplate(target)) {
      return world.entity(target);
    }
  }
  return {};
}

// Points the references in `value`, taken from an instance, at the template's entities.
bool pointIntoTemplate(const flecs::world& world, const ValueLocation& value, const Instance& instance) {
  return detail::redirectReferences(
      world, value, [&](flecs::entity_t target) { return instance.inTemplate(target).value_or(target); });
}

// Of what was added to an instance, and what is below it: not what the instance moved in there.
template <class F>
void eachAdded(flecs::entity entity, const Instance& instance, const F& visit) {
  visit(entity);
  for (const flecs::entity child : childrenOf(entity)) {
    if (!instance.isFromTemplate(child)) {
      eachAdded(child, instance, visit);
    }
  }
}

// The components of `entity` whose values can refer to entities.
std::vector<flecs::entity> describedComponents(flecs::entity entity) {
  std::vector<flecs::entity> components;
  entity.each([&](flecs::id id) {
    if (!id.is_pair() && componentRole(id.entity()) == ComponentRole::Editable) {
      components.push_back(id.entity());
    }
  });
  return components;
}

std::string refersOutside(flecs::entity target, flecs::entity root) {
  return "it refers to " + quoted(target) + ", which " + root.name().c_str() + " does not have";
}

// What an added entity and what is below it refer to outside of itself.
std::string additionProblem(flecs::entity entity, flecs::entity root, const Instance& instance) {
  if (detail::wouldNest(entity, root)) {
    return std::string{"it would put "} + root.name().c_str() + " into itself";
  }
  std::vector<flecs::entity_t> own;
  eachAdded(entity, instance, [&](flecs::entity e) { own.push_back(e.id()); });
  flecs::entity stranger;
  eachAdded(entity, instance, [&](flecs::entity e) {
    if (stranger.is_valid() || e.has(flecs::Observer) || e.has(flecs::System)) {
      return;
    }
    for (const flecs::entity component : describedComponents(e)) {
      if (const flecs::entity found = strangerIn(e.world(), valueOf(e, component), instance, own); found.is_valid()) {
        stranger = found;
        return;
      }
    }
  });
  return stranger.is_valid() ? refersOutside(stranger, root) : std::string{};
}

// What is an instance's own although it differs from the template's.
std::string ownProblem(const TemplateChange& change, flecs::entity node) {
  const flecs::world world = change.entity.world();
  if (change.component == world.component<Persist>() && change.kind != Kind::ComponentRemoved) {
    return "every instance would be saved under the same key";
  }
  if (!node.has<Template>() || change.entity.has<Template>()) {
    return {};
  }
  if (change.component == world.component<Transform2D>() || change.component == world.component<Floating>()) {
    return "where an instance is placed is its own";
  }
  if (change.component == world.component<Part>()) {
    return "the name an instance has where it is used is its own";
  }
  return {};
}

constexpr const char* kNotDifferent = "it is as in the template";

// Why the template `root` cannot have `entity` where the instance `whole` has put it.
std::string moveProblem(flecs::entity entity, flecs::entity whole, flecs::entity root, const Instance& instance) {
  if (!instance.isFromTemplate(entity) || !std::ranges::contains(detail::placedParts(whole, root), entity)) {
    return kNotDifferent;
  }
  const std::string name = root.name().c_str();
  const flecs::entity parent = entity.parent();
  if (!instance.isFromTemplate(parent)) {
    return "it is in " + quoted(parent) + " here, which " + name + " does not have";
  }
  const flecs::entity node = nodeOf(entity);
  const flecs::entity into = nodeOf(parent);
  if (detail::isWithin(into, node)) {
    return "it would go into itself: in " + name + " " + quoted(into) + " is inside of it";
  }
  const flecs::entity holding = detail::instanceHolding(node);
  if (holding.is_valid() && !detail::canHoldPartsOf(into, holding)) {
    return "in " + name + " it belongs to an instance of " + templateOf(node).name().c_str() + " and cannot leave it";
  }
  return {};
}

void applyValue(const TemplateChange& change) {
  const flecs::entity node = nodeOf(change.entity);
  const flecs::world world = node.world();
  if (change.kind == Kind::ComponentRemoved) {
    node.remove(change.component);
  } else if (const std::optional<ValueLocation> from = valueOf(change.entity, change.component, change.field)) {
    const detail::ScratchValue value{world, *from};
    pointIntoTemplate(world, {.pointer = value.get(), .type = from->type},
                      Instance{detail::changedInstance(change), detail::templateRootOf(node)});
    if (change.kind == Kind::Field) {
      value.copyTo(valueOf(node, change.component, change.field)->pointer);
      node.modified(change.component);
    } else {
      ecs_set_id(world, node, change.component,
                 static_cast<std::size_t>(ecs_get_type_info(world, change.component)->size), value.get());
    }
  } else {
    node.add(change.component);  // a tag
  }
  detail::dropOverrides(change.entity, change.component.id(), change.field);
  templateChanged(node);
}

}  // namespace

flecs::entity detail::changedInstance(const TemplateChange& change) {
  const flecs::entity holder = holderOf(change);
  return alive(holder) ? instanceRoot(holder) : flecs::entity{};
}

std::string applyProblem(const TemplateChange& change) {
  const flecs::entity whole = detail::changedInstance(change);
  const flecs::entity node = whole.is_valid() ? nodeOf(holderOf(change)) : flecs::entity{};
  const flecs::entity root = node.is_valid() ? detail::templateRootOf(node) : flecs::entity{};
  if (!root.is_valid()) {
    return "it is in no instance of a template";
  }
  if (change.kind == Kind::EntityAdded || change.kind == Kind::EntityRemoved || change.kind == Kind::EntityMoved) {
    const Instance instance{whole, root};
    if (change.kind == Kind::EntityMoved) {
      return moveProblem(change.entity, whole, root, instance);
    }
    if (change.kind == Kind::EntityAdded) {
      return instance.isFromTemplate(change.entity) ? kNotDifferent : additionProblem(change.entity, root, instance);
    }
    if (!alive(change.node) || detail::templateRootOf(change.node) != root || change.node == root ||
        instance.has(change.node)) {
      return kNotDifferent;
    }
    const flecs::entity kept = instance.keptFrom(change.node);
    return kept.is_valid() ? quoted(kept) + ", which is inside of it there, was moved here: apply that first" : std::string{};
  }
  if (!alive(change.component)) {
    return kNotDifferent;
  }
  const bool here = change.entity.has(change.component);
  const bool there = node.has(change.component);
  if (change.kind == Kind::Field ? !isOverridden(change.entity, change.component, change.field) || !here || !there
                                 : here == there || here != (change.kind == Kind::ComponentAdded)) {
    return kNotDifferent;
  }
  if (std::string own = ownProblem(change, node); !own.empty() || change.kind == Kind::ComponentRemoved) {
    return own;
  }
  const flecs::world world = node.world();
  const flecs::entity stranger =
      strangerIn(world, valueOf(change.entity, change.component, change.field), Instance{whole, root},
                 targetsIn(world, valueOf(node, change.component, change.field)));
  return stranger.is_valid() ? refersOutside(stranger, root) : std::string{};
}

flecs::entity detail::applyAddition(const TemplateChange& change) {
  const flecs::entity added = change.entity;
  const flecs::entity parent = added.parent();
  const flecs::entity into = nodeOf(parent);
  const flecs::world world = added.world();
  const Instance instance{changedInstance(change), templateRootOf(into)};
  // Before the template's entity of the next sibling that has one there.
  const std::vector<flecs::entity> siblings = childrenOf(parent);
  const auto next = std::find_if(std::ranges::find(siblings, added), siblings.end(), [&](flecs::entity sibling) {
    return instance.isFromTemplate(sibling) && nodeOf(sibling).parent() == into;
  });
  Copies copies;
  const flecs::entity made =
      copyIntoTemplate(added, into, copies, [&](flecs::entity child) { return !instance.isFromTemplate(child); });
  if (!made.is_valid()) {
    return {};
  }
  for (const auto& [from, copy] : copies) {
    for (const flecs::entity component : describedComponents(copy)) {
      if (const std::optional<ValueLocation> value = valueOf(copy, component);
          value && pointIntoTemplate(world, *value, instance)) {
        copy.modified(component);
      }
    }
    from.remove<TemplateOverrides>();
    from.set<InstanceOf>({copy.id()});
    // A name the template had already got a number there.
    if (const Part* part = copy.try_get<Part>(); part != nullptr && from.get<Part>().name != part->name) {
      const Part name = *part;
      from.set<Part>(name);
    }
  }
  if (next != siblings.end()) {
    std::vector<flecs::entity_t> order;
    for (const flecs::entity child : childrenOf(into)) {
      if (child == made) {
        continue;
      }
      if (child == nodeOf(*next)) {
        order.push_back(made.id());
      }
      order.push_back(child.id());
    }
    into.add(flecs::OrderedChildren);
    ecs_set_child_order(world, into, order.data(), static_cast<std::int32_t>(order.size()));
  }
  templateChanged(into);
  templateChanged(added);  // a variant's
  return made;
}

void detail::applyMove(const TemplateChange& change) {
  const flecs::entity moved = change.entity;
  const flecs::entity node = nodeOf(moved);
  const flecs::entity from = node.parent();
  const flecs::entity into = nodeOf(moved.parent());
  const std::vector<flecs::entity> placed = placedParts(changedInstance(change), templateRootOf(node));
  // Before the template's entity of the next sibling that follows it.
  const std::vector<flecs::entity> siblings = childrenOf(moved.parent());
  const auto next = std::find_if(std::ranges::find(siblings, moved) + 1, siblings.end(), [&](flecs::entity sibling) {
    return nodeOf(sibling).is_valid() && nodeOf(sibling).parent() == into && !std::ranges::contains(placed, sibling);
  });
  putInto(node, into, next != siblings.end() ? nodeOf(*next) : flecs::entity{});
  if (instanceHolding(node).is_valid()) {
    recordPlace(node);  // the template's own, against what it is made from
  }
  forgetPlace(moved);
  templateChanged(from);
  templateChanged(moved);  // a variant's
}

bool applyChange(const TemplateChange& change) {
  const flecs::entity instance = detail::changedInstance(change);
  if (!instance.is_valid()) {
    return false;
  }
  const flecs::world world = instance.world();
  syncTemplates(world);  // what waits reaches the instance too
  if (!applyProblem(change).empty()) {
    return false;
  }
  detail::ensureSnapshot(world, templateOf(instance));
  switch (change.kind) {
    case Kind::Field:
    case Kind::ComponentAdded:
    case Kind::ComponentRemoved:
      applyValue(change);
      break;
    case Kind::EntityAdded:
      (void)detail::applyAddition(change);
      break;
    case Kind::EntityMoved:
      detail::applyMove(change);
      break;
    case Kind::EntityRemoved: {
      const flecs::entity parent = change.node.parent();
      change.node.destruct();
      templateChanged(parent);
      break;
    }
  }
  detail::syncTemplatesExcept(world, instance);
  return true;
}

std::vector<TemplateChange> detail::applyInOrder(std::vector<TemplateChange> changes,
                                                 const std::function<bool(const TemplateChange&)>& apply) {
  // Removed parts first, whose names added ones may take; fields last, which may refer to
  // what was added.
  const auto rank = [](const TemplateChange& change) {
    switch (change.kind) {
      case Kind::EntityRemoved:
        return 0;
      case Kind::ComponentRemoved:
        return 1;
      case Kind::EntityAdded:
        return 2;
      case Kind::EntityMoved:  // perhaps into what was added
        return 3;
      case Kind::ComponentAdded:
        return 4;
      case Kind::Field:
        return 5;
    }
    return 5;
  };
  std::ranges::stable_sort(changes, {}, rank);
  for (bool progress = true; progress && !changes.empty();) {
    std::vector<TemplateChange> left;
    for (TemplateChange& change : changes) {
      if (!apply(change)) {
        left.push_back(std::move(change));
      }
    }
    progress = left.size() < changes.size();
    changes = std::move(left);
  }
  return changes;
}

std::vector<TemplateChange> applyChanges(flecs::entity instance) {
  return detail::applyInOrder(changesOf(instance), applyChange);
}

}  // namespace plum
