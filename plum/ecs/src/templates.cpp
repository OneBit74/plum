// SPDX-License-Identifier: MPL-2.0
// Templates: see templates.hpp. ALGORITHMS.md ("Template sync") describes the sync.
#include "plum/ecs/templates.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "behaviors_detail.hpp"
#include "clone_detail.hpp"
#include "entity_tree_walk.hpp"
#include "template_nodes.hpp"
#include "plum/core/message.hpp"
#include "plum/core/profiling.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/template_groups.hpp"
#include "template_apply.hpp"
#include "template_types.hpp"
#include "template_versions.hpp"
#include "given_by_widget.hpp"
#include "templates_detail.hpp"
#include "value_json.hpp"

namespace plum {

namespace detail {

// What a template looked like when its instances were last brought up to date.
struct FieldSnapshot {
  std::string name;
  std::string json;
  bool reference{false};  // refers to entities: `targets`, no json
  std::vector<flecs::entity_t> targets{};
  bool operator==(const FieldSnapshot&) const = default;
};
struct ComponentSnapshot {
  flecs::entity_t id{0};
  bool described{false};  // fields follow; otherwise only presence does
  std::vector<FieldSnapshot> fields;
  bool operator==(const ComponentSnapshot&) const = default;
};
struct NodeSnapshot {
  flecs::entity_t node{0};
  flecs::entity_t parent{0};  // 0 for the root
  std::string name;
  std::vector<flecs::entity_t> children;
  std::vector<ComponentSnapshot> components;
  bool operator==(const NodeSnapshot&) const = default;
};
struct TemplateSnapshot {
  std::vector<NodeSnapshot> nodes;  // depth first, the root first
  bool operator==(const TemplateSnapshot&) const = default;
};

// Entities an instance inside a template has for template entities that the version shown
// now lacks (switchInstances()): kept out of sight, to be there again with that version.
struct ParkedPart {
  flecs::entity entity;  // invalid: the instance had none (it was taken out there)
  flecs::entity holder;  // the hidden parent of the topmost ones
  NodeSnapshot node;     // the template's entity when it was parked
};
using ParkedParts = std::unordered_map<flecs::entity_t, ParkedPart>;  // by the template's entity

// How the children of an instance's entity stood while the template's had these: what was
// added there stands where it did when the template is that way again (switchInstances()).
struct KnownOrder {
  std::vector<flecs::entity_t> templateChildren;
  std::vector<flecs::entity_t> children;
};
using KnownOrders = std::unordered_map<flecs::entity_t, std::vector<KnownOrder>>;  // by the template's entity

// An entity that an instance inside a template had put into `parent`, which the version shown
// now lacks (or lacks the entity): it goes there again with a version that has both.
struct Displaced {
  flecs::entity entity;
  flecs::entity parent;
};

// Singleton: the snapshots, the templates marked changed, what is parked, the orders of
// children known and what lost its own place, by instance.
struct TemplateRegistry {
  std::unordered_map<flecs::entity_t, TemplateSnapshot> snapshots;
  std::vector<flecs::entity_t> changed;
  std::unordered_map<flecs::entity_t, ParkedParts> parked;
  std::unordered_map<flecs::entity_t, KnownOrders> orders;
  std::unordered_map<flecs::entity_t, std::vector<Displaced>> displaced;
};

}  // namespace detail

flecs::entity detail::templateRootOf(flecs::entity entity) {
  for (flecs::entity e = entity; e.is_valid() && e.id() != 0 && e.is_alive(); e = e.parent()) {
    if (e.has<Template>()) {
      return e;
    }
    if (!e.has(flecs::Prefab)) {
      return {};
    }
  }
  return {};
}

namespace {

using detail::childrenOf;
using detail::ComponentSnapshot;
using detail::Copies;
using detail::Displaced;
using detail::dropOverrides;
using detail::ensureSnapshot;
using detail::FieldSnapshot;
using detail::forgetPlace;
using detail::InstanceMap;
using detail::isInstanceRoot;
using detail::isWithin;
using detail::KnownOrder;
using detail::KnownOrders;
using detail::mapInstance;
using detail::nodeOf;
using detail::NodeSnapshot;
using detail::nodesOf;
using detail::ownsPlace;
using detail::ParkedPart;
using detail::ParkedParts;
using detail::placedParts;
using detail::recordPlace;
using detail::TemplateRegistry;
using detail::templateRootOf;
using detail::TemplateSnapshot;

// Whether the instance data of an entity includes `component` (what copies take, minus
// the template bookkeeping, which instances get their own of).
bool isTemplateData(flecs::entity component) {
  const flecs::world world = component.world();
  if (component == world.component<InstanceOf>() || component == world.component<TemplateOverrides>() ||
      component == world.component<Template>()) {
    return false;
  }
  return detail::isCopiedComponent(component);
}

// The described member `field` of `component` when it refers to entities (flecs::entity, or
// a vector of them), else null; `list`: to several.
const ecs_member_t* referenceMember(flecs::entity component, std::string_view field, bool& list) {
  const ecs_member_t* found = nullptr;
  detail::eachMember(component, [&](const ecs_member_t& member) {
    if (field == member.name && detail::isEntityField(component.world().entity(member.type), list)) {
      found = &member;
    }
  });
  return found;
}
bool isReference(flecs::entity component, std::string_view field) {
  bool list = false;
  return referenceMember(component, field, list) != nullptr;
}

// What a reference refers to, without nothing.
using Targets = std::vector<flecs::entity_t>;
Targets targetsOf(flecs::entity entity, flecs::entity component, std::string_view field) {
  Targets targets;
  bool list = false;
  const ecs_member_t* member = referenceMember(component, field, list);
  const void* value = member != nullptr ? ecs_get_id(entity.world(), entity, component) : nullptr;
  if (value == nullptr) {
    return targets;
  }
  const char* at = static_cast<const char*>(value) + member->offset;
  const auto add = [&](flecs::entity target) {
    if (target.id() != 0) {
      targets.push_back(target.id());
    }
  };
  if (list) {
    std::ranges::for_each(*reinterpret_cast<const std::vector<flecs::entity>*>(at), add);
  } else {
    add(*reinterpret_cast<const flecs::entity*>(at));
  }
  return targets;
}
void setTargets(flecs::entity entity, flecs::entity component, std::string_view field, const Targets& targets) {
  bool list = false;
  const ecs_member_t* member = referenceMember(component, field, list);
  void* value = member != nullptr ? ecs_get_mut_id(entity.world(), entity, component) : nullptr;
  if (value == nullptr) {
    return;
  }
  char* at = static_cast<char*>(value) + member->offset;
  std::vector<flecs::entity> entities;
  for (const flecs::entity_t target : targets) {
    entities.emplace_back(entity.world().c_ptr(), target);
  }
  if (list) {
    *reinterpret_cast<std::vector<flecs::entity>*>(at) = std::move(entities);
  } else {
    *reinterpret_cast<flecs::entity*>(at) = entities.empty() ? flecs::entity{} : entities.front();
  }
  entity.modified(component);
}

// The types of fields that refer to entities, looked up once per snapshot.
struct ReferenceTypes {
  explicit ReferenceTypes(const flecs::world& world)
      : one{world.component<flecs::entity>()}, list{world.component<std::vector<flecs::entity>>()} {}
  flecs::entity one;
  flecs::entity list;
};

ComponentSnapshot snapshotComponent(flecs::entity node, flecs::entity component, const ReferenceTypes& references) {
  ComponentSnapshot snapshot{.id = component.id(), .described = false, .fields = {}};
  if (componentRole(component) != ComponentRole::Editable) {
    return snapshot;
  }
  for (const FieldInfo& field : fieldsOf(component)) {
    if (field.type == references.one || field.type == references.list) {
      snapshot.fields.push_back(
          {.name = field.name, .json = {}, .reference = true, .targets = targetsOf(node, component, field.name)});
    } else if (std::optional<std::string> json = readField(node, component, field.name)) {
      snapshot.fields.push_back({.name = field.name, .json = std::move(*json)});
    }
  }
  snapshot.described = !snapshot.fields.empty();
  return snapshot;
}

void snapshotNode(flecs::entity node, flecs::entity_t parent, const ReferenceTypes& references, TemplateSnapshot& out) {
  NodeSnapshot snapshot{.node = node.id(), .parent = parent, .name = node.name().c_str(), .children = {},
                        .components = {}};
  node.each([&](flecs::id id) {
    if (!id.is_pair() && isTemplateData(id.entity())) {
      snapshot.components.push_back(snapshotComponent(node, id.entity(), references));
    }
  });
  std::ranges::sort(snapshot.components, {}, &ComponentSnapshot::id);
  const std::vector<flecs::entity> children = childrenOf(node);
  for (const flecs::entity child : children) {
    snapshot.children.push_back(child.id());
  }
  out.nodes.push_back(std::move(snapshot));
  for (const flecs::entity child : children) {
    snapshotNode(child, node.id(), references, out);
  }
}

TemplateSnapshot snapshotOf(flecs::entity root) {
  TemplateSnapshot snapshot;
  snapshotNode(root, 0, ReferenceTypes{root.world()}, snapshot);
  return snapshot;
}

TemplateRegistry& registry(const flecs::world& world) { return world.ensure<TemplateRegistry>(); }

}  // namespace

void detail::ensureSnapshot(const flecs::world& world, flecs::entity root) {
  TemplateRegistry& reg = registry(world);
  if (!reg.snapshots.contains(root.id())) {
    reg.snapshots.emplace(root.id(), snapshotOf(root));
  }
}

namespace {

// Whether `templ` contains an instance of `target`, directly or through other templates.
bool contains(flecs::entity templ, flecs::entity target, std::unordered_set<flecs::entity_t>& seen) {
  if (!seen.insert(templ.id()).second) {
    return false;
  }
  bool found = false;
  const auto visit = [&](this const auto& self, flecs::entity entity) -> void {
    if (found) {
      return;
    }
    if (const flecs::entity node = nodeOf(entity); node.is_valid()) {
      const flecs::entity inner = templateRootOf(node);
      if (inner.is_valid() && (inner == target || contains(inner, target, seen))) {
        found = true;
        return;
      }
    }
    entity.children([&](flecs::entity child) { self(child); });
  };
  visit(templ);
  return found;
}

}  // namespace

detail::InstanceMap detail::mapInstance(flecs::entity instance, flecs::entity root,
                                        const std::unordered_set<flecs::entity_t>& nodes) {
  InstanceMap map;
  map.emplace(root.id(), instance);
  // Of two made from the same entity (a copy, or one from another instance) the one where the
  // template has it, else the first.
  const auto isInItsPlace = [&map](flecs::entity entity, flecs::entity node) {
    const auto parent = node.is_alive() ? map.find(node.parent().id()) : map.end();
    return parent != map.end() && parent->second == entity.parent();
  };
  const auto visit = [&](this const auto& self, flecs::entity entity) -> void {
    entity.children([&](flecs::entity child) {
      const InstanceOf* of = child.try_get<InstanceOf>();
      if (of != nullptr && of->node == root.id()) {
        return;  // another instance of the same template, inside this one
      }
      if (of != nullptr && nodes.contains(of->node)) {
        if (const auto [at, first] = map.emplace(of->node, child); !first) {
          const flecs::entity node{child.world().c_ptr(), of->node};
          if (isInItsPlace(child, node) && !isInItsPlace(at->second, node)) {
            at->second = child;
          }
        }
      }
      self(child);
    });
  };
  visit(instance);
  return map;
}

namespace {

// The instances of the templates `roots`: entities made from their roots, in templates too
// (and variants), enabled ones. One pass over the world's instances, however many roots.
using InstancesByTemplate = std::unordered_map<flecs::entity_t, std::vector<flecs::entity>>;
InstancesByTemplate allInstancesOf(const flecs::world& world, const std::vector<flecs::entity_t>& roots) {
  InstancesByTemplate instances;
  for (const flecs::entity_t root : roots) {
    instances.try_emplace(root);
  }
  const auto query = world.query_builder<const InstanceOf>().query_flags(EcsQueryMatchPrefab).build();
  if (roots.size() == 1) {  // the usual case, without a look into the map per entity
    std::vector<flecs::entity>& only = instances.begin()->second;
    query.each([&, root = roots.front()](flecs::entity entity, const InstanceOf& of) {
      if (of.node == root) {
        only.push_back(entity);
      }
    });
    return instances;
  }
  query.each([&](flecs::entity entity, const InstanceOf& of) {
        if (const auto at = instances.find(of.node); at != instances.end()) {
          at->second.push_back(entity);
        }
      });
  return instances;
}

// Fields of a template's entities as they read in an instance: entities of the template
// inside them (in lists of structs, say; whole fields are handled as Targets) are the
// instance's.
class FieldMapper {
 public:
  /// `other`: a second template whose entities `map` has too, if any.
  FieldMapper(flecs::entity root, const InstanceMap& map, flecs::entity other = {}) : map_{&map} {
    prefix_ = "\"" + std::string{root.path(".", "").c_str()};
    otherPrefix_ = other.is_valid() ? "\"" + std::string{other.path(".", "").c_str()} : prefix_;
  }
  /// `json`: a value of `field` of `node`'s `component`.
  [[nodiscard]] std::string operator()(std::string json, flecs::entity node, flecs::entity component,
                                       std::string_view field) const {
    // Entities without a name (or below one) have the path "#id".
    if (json.find(prefix_) == std::string::npos && json.find(otherPrefix_) == std::string::npos &&
        json.find("\"#") == std::string::npos) {
      return json;
    }
    const flecs::world world = node.world();
    void* value = ecs_get_mut_id(world, node, component);
    const std::optional<detail::ValueLocation> member =
        value != nullptr ? detail::locateMember(world, component, value, field) : std::nullopt;
    if (!member) {
      return json;
    }
    detail::ScratchValue mapped{world, member->type};
    const auto redirect = [this](flecs::entity_t entity) {
      const auto at = map_->find(entity);
      return at != map_->end() ? at->second.id() : entity;
    };
    if (!mapped.parse(json) || !detail::redirectEntities(world, member->type, mapped.get(), redirect)) {
      return json;
    }
    return detail::valueToJson(world, member->type, mapped.get()).value_or(std::move(json));
  }

 private:
  const InstanceMap* map_;
  std::string prefix_;
  std::string otherPrefix_;
};

// A template's reference as it is in an instance: to the instance's entities, without those
// it lacks. `nodes`: the template's entities.
Targets mappedTargets(const flecs::world& world, const Targets& targets, const InstanceMap& map,
                      const std::unordered_set<flecs::entity_t>& nodes) {
  Targets mapped;
  for (const flecs::entity_t target : targets) {
    if (const auto at = map.find(target); at != map.end()) {
      mapped.push_back(at->second.id());
    } else if (!nodes.contains(target) && world.is_alive(target)) {
      mapped.push_back(target);  // outside the template: the same one
    }
  }
  return mapped;
}
// What a reference of an instance refers to, without entities that are gone and copies the
// instance no longer has (deleted ones the Inspector keeps for undo).
Targets currentTargets(flecs::entity entity, flecs::entity component, std::string_view field, const InstanceMap& map,
                       const std::unordered_set<flecs::entity_t>& nodes) {
  const flecs::world world = entity.world();
  Targets targets = targetsOf(entity, component, field);
  std::erase_if(targets, [&](flecs::entity_t id) {
    if (!world.is_alive(id)) {
      return true;
    }
    const InstanceOf* of = world.entity(id).try_get<InstanceOf>();
    return of != nullptr && nodes.contains(of->node) && !map.contains(of->node);
  });
  return targets;
}

// Whether layout writes the entity's position, or did until it was hidden: it says nothing
// about the template.
bool laidOut(flecs::entity entity) {
  const flecs::entity parent = entity.parent();
  return !entity.has(flecs::Prefab) && parent.is_valid() && parent.id() != 0 && parent.has<LayoutContainer>() &&
         (isLayoutItem(entity) || (entity.has<Hidden>() && !entity.has<Floating>()));
}
bool keptByWidget(flecs::entity entity, flecs::entity_t component, std::string_view field) {
  const detail::GivenByWidgets* noted = entity.try_get<detail::GivenByWidgets>();
  const detail::GivenByWidgets::Given* given = noted != nullptr ? noted->find(component) : nullptr;
  return given != nullptr && (given->keepsAll || std::ranges::contains(given->keeps, field));
}
bool writtenByEngine(flecs::entity entity, flecs::entity_t component, std::string_view field) {
  return keptByWidget(entity, component, field) ||
         (component == entity.world().component<Transform2D>().id() && field == "position" && laidOut(entity));
}

// An image without a size gets its pixel size when it is set, but not in a template (the
// observer that does it skips prefabs): there the size stays 0 x 0. That an instance has the
// pixel size then says nothing about the instance.
constexpr std::string_view kNoSize = R"({"x":0, "y":0})";
bool hasPixelSize(flecs::entity entity, flecs::entity_t component) {
  if (component != entity.world().component<ImageVisual>().id()) {
    return false;
  }
  const ImageVisual* image = entity.try_get<ImageVisual>();
  return image != nullptr && image->image && image->size == glm::vec2{image->image.size()};
}

bool hasOverride(flecs::entity entity, flecs::entity_t component, std::string_view field) {
  const TemplateOverrides* overrides = entity.try_get<TemplateOverrides>();
  return overrides != nullptr && std::ranges::any_of(overrides->fields, [&](const OverriddenField& f) {
           return f.component == component && f.field == field;
         });
}

void addOverride(flecs::entity entity, flecs::entity_t component, std::string_view field) {
  if (hasOverride(entity, component, field)) {
    return;
  }
  entity.ensure<TemplateOverrides>().fields.push_back({.component = component, .field = std::string{field}});
  entity.modified<TemplateOverrides>();
}

}  // namespace

void detail::dropOverrides(flecs::entity entity, flecs::entity_t component, std::string_view field) {
  TemplateOverrides* overrides = entity.try_get_mut<TemplateOverrides>();
  if (overrides == nullptr) {
    return;
  }
  std::erase_if(overrides->fields, [&](const OverriddenField& f) {
    return f.component == component && (field.empty() || f.field == field);
  });
  if (overrides->fields.empty()) {
    entity.remove<TemplateOverrides>();
  } else {
    entity.modified<TemplateOverrides>();
  }
}

namespace {
constexpr std::string_view kPlace = "place";
}  // namespace

bool detail::ownsPlace(flecs::entity entity) { return hasOverride(entity, flecs::ChildOf, kPlace); }
void detail::recordPlace(flecs::entity entity) { addOverride(entity, flecs::ChildOf, kPlace); }
void detail::forgetPlace(flecs::entity entity) { dropOverrides(entity, flecs::ChildOf, kPlace); }

namespace {

// What a template's entity is in an instance: the instance's own, none when it lacks it;
// others stay the same.
flecs::entity_t inInstance(flecs::entity_t target, const InstanceMap& map,
                           const std::unordered_set<flecs::entity_t>& nodes) {
  const auto at = map.find(target);
  return at != map.end() ? at->second.id() : nodes.contains(target) ? 0
                                                                    : target;
}

// The template entity's component on the instance's entity, referring to the instance's.
void copyValue(const flecs::world& world, flecs::entity from, flecs::entity to, flecs::entity_t id, const InstanceMap& map,
               const std::unordered_set<flecs::entity_t>& nodes) {
  if (const std::optional<detail::ValueLocation> source = detail::valueOf(from, world.entity(id))) {
    const detail::ScratchValue value{world, *source};
    detail::redirectReferences(world, {.pointer = value.get(), .type = id},
                               [&](flecs::entity_t target) { return inInstance(target, map, nodes); });
    ecs_set_id(world, to, id, static_cast<std::size_t>(ecs_get_type_info(world, id)->size), value.get());
  } else {
    ecs_add_id(world, to, id);
  }
}

// References of `copies`, made of a part of a template, to its other entities.
void pointIntoInstance(const InstanceMap& copies, const InstanceMap& map,
                       const std::unordered_set<flecs::entity_t>& nodes) {
  for (const auto& [node, copy] : copies) {
    std::vector<flecs::entity> components;
    copy.each([&](flecs::id id) {
      if (!id.is_pair() && componentRole(id.entity()) == ComponentRole::Editable) {
        components.push_back(id.entity());
      }
    });
    for (const flecs::entity component : components) {
      if (const std::optional<detail::ValueLocation> value = detail::valueOf(copy, component);
          value && detail::redirectReferences(copy.world(), *value,
                                              [&](flecs::entity_t target) { return inInstance(target, map, nodes); })) {
        copy.modified(component);
      }
    }
  }
}

// An instance copy of `node`'s subtree under `parent`: every copy gets InstanceOf and no
// overrides (those of a nested instance belong to the template it sits in). `include`
// picks children; `map` gets the copies.
flecs::entity copyNode(flecs::entity node, flecs::entity parent, const std::function<bool(flecs::entity)>& include,
                       InstanceMap& map, bool nameRoot, bool prefab = false) {
  std::vector<std::pair<flecs::entity, flecs::entity>> copies;
  detail::SubtreeCopy options{
      .prefab = prefab,
      .nameRoot = nameRoot,
      .leaveOut = node.world().component<InstanceOf>().id(),
      .includeChild = include,
      .copied = [&](flecs::entity source, flecs::entity made) { copies.emplace_back(source, made); },
  };
  const flecs::entity made = detail::copySubtree(node, parent, options);
  // After the copy, whose path remapping would point InstanceOf at the copies themselves.
  for (const auto& [source, copy] : copies) {
    copy.remove<TemplateOverrides>();
    copy.set<InstanceOf>({source.id()});
    map[source.id()] = copy;
  }
  return made;
}

// `children` of an entity inside a template, with those from its own template in the order
// `wanted` and each other one (added, or placed by the instance itself) before the inherited
// sibling that followed it, else at the end: what a template file says. `before`: the
// inherited ones that were there before the change; newer ones and those that `arrived` stand
// at the end until they are put in order.
std::vector<flecs::entity> anchoredOrder(const std::vector<flecs::entity>& children,
                                         const std::vector<flecs::entity>& wanted,
                                         const std::vector<flecs::entity_t>& before,
                                         const std::unordered_set<flecs::entity_t>& arrived) {
  std::unordered_map<flecs::entity_t, std::vector<flecs::entity>> added;  // by what follows them
  std::vector<flecs::entity> waiting;
  for (const flecs::entity child : children) {
    if (!std::ranges::contains(wanted, child)) {
      waiting.push_back(child);
    } else if (!arrived.contains(child.id()) && std::ranges::contains(before, child.get<InstanceOf>().node)) {
      added.emplace(child.id(), std::exchange(waiting, {}));
    }
  }
  std::vector<flecs::entity> order;
  for (const flecs::entity child : wanted) {
    if (const auto at = added.find(child.id()); at != added.end()) {
      std::ranges::copy(at->second, std::back_inserter(order));
    }
    order.push_back(child);
  }
  std::ranges::copy(waiting, std::back_inserter(order));
  return order;
}

void setOrder(flecs::entity parent, const std::vector<flecs::entity_t>& order) {
  if (!parent.has(flecs::OrderedChildren)) {
    parent.add(flecs::OrderedChildren);
  }
  const flecs::world world = parent.world().get_world();
  ecs_set_child_order(world.c_ptr(), parent.id(), order.data(), static_cast<std::int32_t>(order.size()));
  markLayoutDirty(parent);  // no event tells layout, and it keeps what is laid out inside an instance
}

// Whether all of `ids` are in `wanted`, in the same order.
bool comeInOrder(const std::vector<flecs::entity_t>& ids, const std::vector<flecs::entity_t>& wanted) {
  auto next = wanted.begin();
  for (const flecs::entity_t id : ids) {
    next = std::find(next, wanted.end(), id);
    if (next == wanted.end()) {
      return false;
    }
    ++next;
  }
  return true;
}

// Those of `now` that are not in the order of `wanted`, which has them all: the fewest that,
// put elsewhere, leave the others in it (what is not in a longest increasing subsequence).
std::unordered_set<flecs::entity_t> outOfOrder(const std::vector<flecs::entity_t>& now,
                                               const std::vector<flecs::entity_t>& wanted) {
  if (comeInOrder(now, wanted)) {
    return {};  // nearly always
  }
  std::unordered_map<flecs::entity_t, std::size_t> places;
  for (std::size_t i = 0; i < wanted.size(); ++i) {
    places.emplace(wanted[i], i);
  }
  std::vector<std::size_t> ends;                   // of the best run of each length, as indices in `now`
  std::vector<std::optional<std::size_t>> before(now.size());  // the one before it in its run
  for (std::size_t i = 0; i < now.size(); ++i) {
    const auto at = std::ranges::lower_bound(ends, places.at(now[i]), {}, [&](std::size_t k) { return places.at(now[k]); });
    if (at != ends.begin()) {
      before[i] = *std::prev(at);
    }
    if (at == ends.end()) {
      ends.push_back(i);
    } else {
      *at = i;
    }
  }
  std::unordered_set<flecs::entity_t> out{now.begin(), now.end()};
  for (std::optional<std::size_t> i = ends.back(); i; i = before[*i]) {
    out.erase(now[*i]);
  }
  return out;
}

// Records which children of an instance's `parent` it put elsewhere among the others itself:
// `templateChildren` are those of the template's entity, or were when the instance last
// followed. Not looked at: what `arrived` just now, and parents that keep no order.
void recordOrder(flecs::entity parent, const std::vector<flecs::entity>& children,
                 const std::vector<flecs::entity_t>& templateChildren, const InstanceMap& map,
                 const std::unordered_set<flecs::entity_t>& arrived) {
  if (!parent.has(flecs::OrderedChildren)) {
    return;
  }
  std::vector<flecs::entity_t> now;
  for (const flecs::entity child : children) {
    const InstanceOf* of = child.try_get<InstanceOf>();
    if (of == nullptr || arrived.contains(child.id()) || ownsPlace(child) || !std::ranges::contains(templateChildren, of->node)) {
      continue;
    }
    if (const auto at = map.find(of->node); at != map.end() && at->second == child) {
      now.push_back(of->node);
    }
  }
  for (const flecs::entity_t node : outOfOrder(now, templateChildren)) {
    recordPlace(map.at(node));
  }
}

// Puts the instance's children made from the template's children of `node` in the
// template's order, without those the instance placed itself. In the scene they take the places
// they hold among the instance's children (the others keep theirs); in a template see
// anchoredOrder(). `arrived`: what was put into the instance's entities just now.
bool reorder(flecs::entity parent, const std::vector<flecs::entity_t>& templateChildren,
             const std::vector<flecs::entity_t>& before, const InstanceMap& map,
             const std::unordered_set<flecs::entity_t>& arrived) {
  std::vector<flecs::entity> children = childrenOf(parent);
  recordOrder(parent, children, before, map, arrived);
  std::vector<flecs::entity> wanted;
  for (const flecs::entity_t node : templateChildren) {
    const auto at = map.find(node);
    if (at != map.end() && at->second.is_alive() && at->second.parent() == parent && !ownsPlace(at->second)) {
      wanted.push_back(at->second);
    }
  }
  // Not by InstanceOf alone: a copy the application made of one has it too, and stays.
  std::vector<std::size_t> slots;
  for (std::size_t i = 0; i < children.size(); ++i) {
    if (std::ranges::contains(wanted, children[i])) {
      slots.push_back(i);
    }
  }
  const std::vector<flecs::entity> now = children;
  if (parent.has(flecs::Prefab)) {
    children = anchoredOrder(children, wanted, before, arrived);
  } else {
    for (std::size_t i = 0; i < slots.size(); ++i) {
      children[slots[i]] = wanted[i];
    }
  }
  if (children == now) {
    return false;
  }
  std::vector<flecs::entity_t> order;
  order.reserve(children.size());
  for (const flecs::entity child : children) {
    order.push_back(child.id());
  }
  setOrder(parent, order);
  return true;
}

const ComponentSnapshot* findComponent(const NodeSnapshot& node, flecs::entity_t id) {
  const auto at = std::ranges::find(node.components, id, &ComponentSnapshot::id);
  return at == node.components.end() ? nullptr : &*at;
}

const FieldSnapshot* findField(const ComponentSnapshot& component, std::string_view name) {
  const auto at = std::ranges::find(component.fields, name, &FieldSnapshot::name);
  return at == component.fields.end() ? nullptr : &*at;
}

// What changed in a template, found once and then applied to each of its instances.
struct NodeChange {
  const NodeSnapshot* now{nullptr};
  const NodeSnapshot* old{nullptr};  // null: added
  struct Component {
    const ComponentSnapshot* now{nullptr};  // null: removed
    const ComponentSnapshot* old{nullptr};  // null: added
  };
  std::vector<Component> components{};  // of an entity that was there
};
struct TemplateDiff {
  std::unordered_set<flecs::entity_t> nodes;   // before and now
  std::unordered_set<flecs::entity_t> before;
  std::vector<flecs::entity_t> removed;
  std::vector<NodeChange> changed;  // entities that differ or are new, in the template's order
  bool parts{false};                // whether part() may find other entities than before
};

// `part`: the component Part.
TemplateDiff diffOf(const TemplateSnapshot& before, const TemplateSnapshot& now, flecs::entity_t part) {
  TemplateDiff diff;
  std::unordered_map<flecs::entity_t, const NodeSnapshot*> old;
  for (const NodeSnapshot& n : before.nodes) {
    old.emplace(n.node, &n);
    diff.nodes.insert(n.node);
    diff.before.insert(n.node);
  }
  std::unordered_set<flecs::entity_t> there;
  for (const NodeSnapshot& n : now.nodes) {
    diff.nodes.insert(n.node);
    there.insert(n.node);
    const auto at = old.find(n.node);
    if (at == old.end()) {
      diff.changed.push_back({.now = &n});
      continue;
    }
    if (*at->second == n) {
      continue;
    }
    NodeChange change{.now = &n, .old = at->second};
    for (const ComponentSnapshot& component : n.components) {
      if (const ComponentSnapshot* was = findComponent(*at->second, component.id); was == nullptr || *was != component) {
        change.components.push_back({.now = &component, .old = was});
      }
    }
    for (const ComponentSnapshot& component : at->second->components) {
      if (findComponent(n, component.id) == nullptr) {
        change.components.push_back({.old = &component});
      }
    }
    diff.changed.push_back(std::move(change));
  }
  for (const NodeSnapshot& n : before.nodes) {
    if (!there.contains(n.node)) {
      diff.removed.push_back(n.node);
    }
  }
  // An entity added, removed or moved shows in its parent's children.
  diff.parts = std::ranges::any_of(diff.changed, [part](const NodeChange& change) {
    return change.old != nullptr &&
           (change.old->children != change.now->children ||
            std::ranges::any_of(change.components, [part](const NodeChange::Component& c) {
              return (c.now != nullptr ? c.now : c.old)->id == part;
            }));
  });
  return diff;
}

// Whether a component of an instance's entity has a value that is not the template's `old`.
bool hasOwnValue(const flecs::world& world, flecs::entity entity, flecs::entity node, const ComponentSnapshot& old,
                 const InstanceMap& map, const std::unordered_set<flecs::entity_t>& nodes, const FieldMapper& mapped) {
  const flecs::entity type = world.entity(old.id);
  return std::ranges::any_of(old.fields, [&](const FieldSnapshot& field) {
    if (hasOverride(entity, old.id, field.name)) {
      return true;
    }
    if (writtenByEngine(entity, old.id, field.name) ||
        (field.name == "size" && field.json == kNoSize && hasPixelSize(entity, old.id))) {
      return false;
    }
    if (field.reference) {
      return currentTargets(entity, type, field.name, map, nodes) != mappedTargets(world, field.targets, map, nodes);
    }
    const std::optional<std::string> current = readField(entity, type, field.name);
    return current && *current != mapped(field.json, node, type, field.name);
  });
}

// The component changes of one template entity into its instance entity. `keepOwn`: another
// version of the template is shown, which is no edit: what the instance has of its own stays
// even where it is what the new version says, or where that lacks the component.
bool applyComponents(const flecs::world& world, const NodeChange& change, flecs::entity node,
                     flecs::entity entity, const InstanceMap& map, const std::unordered_set<flecs::entity_t>& nodes,
                     const FieldMapper& mapped, bool keepOwn) {
  bool changed = false;
  for (const NodeChange::Component& one : change.components) {
    const ComponentSnapshot* old = one.old;
    if (one.now == nullptr) {
      if (const flecs::entity type = world.entity(old->id);
          entity.has(type) && !(keepOwn && hasOwnValue(world, entity, node, *old, map, nodes, mapped))) {
        entity.remove(type);
        dropOverrides(entity, old->id);
        changed = true;
      }
      continue;
    }
    const ComponentSnapshot& component = *one.now;
    const flecs::entity type = world.entity(component.id);
    if (old == nullptr) {
      if (!entity.has(type)) {
        copyValue(world, node, entity, component.id, map, nodes);
        changed = true;
      }
      continue;
    }
    if (!component.described || !entity.has(type)) {
      continue;  // values not followed, or the instance removed the component
    }
    const bool pixelSize = hasPixelSize(entity, component.id);
    for (const FieldSnapshot& field : component.fields) {
      const FieldSnapshot* oldField = findField(*old, field.name);
      if (oldField != nullptr && *oldField == field) {
        continue;
      }
      if (hasOverride(entity, component.id, field.name) || writtenByEngine(entity, component.id, field.name)) {
        continue;
      }
      if (field.reference) {
        const Targets current = currentTargets(entity, type, field.name, map, nodes);
        const Targets wanted = mappedTargets(world, field.targets, map, nodes);
        const bool followed = oldField != nullptr && current == mappedTargets(world, oldField->targets, map, nodes);
        if (current == wanted && (followed || !keepOwn)) {
          continue;
        }
        if (followed) {
          setTargets(entity, type, field.name, wanted);
          changed = true;
        } else {
          addOverride(entity, component.id, field.name);
        }
        continue;
      }
      const std::string wanted = mapped(field.json, node, type, field.name);
      const std::optional<std::string> current = readField(entity, type, field.name);
      if (!current || (*current == wanted && !keepOwn)) {
        continue;
      }
      const bool filledIn = pixelSize && field.name == "size" && oldField != nullptr && oldField->json == kNoSize;
      if (filledIn || (oldField != nullptr && *current == mapped(oldField->json, node, type, field.name))) {
        if (*current == wanted) {
          continue;
        }
        changed = writeField(entity, type, field.name, wanted) || changed;
        if (const FieldSnapshot* size = findField(component, "size");
            pixelSize && field.name == "path" && size != nullptr && size->json == kNoSize) {
          (void)writeField(entity, type, "size", kNoSize);  // the new image's
        }
      } else {
        addOverride(entity, component.id, field.name);
      }
    }
  }
  return changed;
}

// Another version of a template is shown than before (switchInstances()).
struct VersionSwitch {
  // What the instances were made from; the same as now for instances of templates in which
  // something was switched.
  flecs::entity from;
  const TemplateSnapshot* original{nullptr};              // of `from`
  std::unordered_map<flecs::entity_t, flecs::entity> pairs{};  // now -> from
};

// Gives `entity` another parent; its name goes when that has a child of the name.
void moveTo(flecs::entity entity, flecs::entity parent) {
  if (entity.parent() == parent) {
    return;
  }
  if (entity.name().length() > 0 && parent.lookup(entity.name().c_str(), false).is_valid()) {
    entity.set_name(nullptr);
  }
  entity.child_of(parent);
}

// Before a switch: remembers where what was added to the instance stands among what it has
// from the template `original`.
void rememberOrders(const flecs::world& world, flecs::entity instance, const TemplateSnapshot& original,
                    const InstanceMap& map) {
  std::unordered_map<flecs::entity_t, KnownOrder> found;
  for (const NodeSnapshot& n : original.nodes) {
    const auto at = map.find(n.node);
    if (at == map.end() || !at->second.is_alive()) {
      continue;
    }
    KnownOrder order{.templateChildren = n.children, .children = {}};
    bool added = false;
    const std::vector<flecs::entity> children = childrenOf(at->second);
    recordOrder(at->second, children, n.children, map, {});
    for (const flecs::entity child : children) {
      order.children.push_back(child.id());
      added = added || ownsPlace(child) || std::ranges::none_of(n.children, [&](flecs::entity_t node) {
                const auto made = map.find(node);
                return made != map.end() && made->second == child;
              });
    }
    if (added && order.children.size() > 1) {
      found.emplace(n.node, std::move(order));
    }
  }
  if (found.empty()) {
    return;
  }
  KnownOrders& orders = registry(world).orders[instance.id()];
  for (auto& [node, order] : found) {
    std::vector<KnownOrder>& known = orders[node];
    std::erase_if(known, [&](const KnownOrder& k) { return k.templateChildren == order.templateChildren; });
    known.push_back(std::move(order));  // the last one is what was just left
    if (known.size() > 8) {
      known.erase(known.begin());
    }
  }
}

// After a switch: puts what was added to `parent`, or placed there by the instance, before what it stood before when the
// template's entity had the children it has now, or nearly (it was edited meanwhile).
// `left`: that entity's children in the version just left; none: it is another one's.
bool recallOrder(const flecs::world& world, flecs::entity instance, flecs::entity parent, const NodeSnapshot& node,
                 const std::vector<flecs::entity_t>* left, const InstanceMap& map) {
  const auto& all = registry(world).orders;
  const auto ofInstance = all.find(instance.id());
  if (ofInstance == all.end()) {
    return false;
  }
  const auto known = ofInstance->second.find(node.node);
  if (known == ofInstance->second.end()) {
    return false;
  }
  const KnownOrder* best = nullptr;
  std::ptrdiff_t bestShared = 0;
  for (const KnownOrder& k : known->second) {
    if (k.templateChildren == node.children) {
      best = &k;
      break;
    }
    if (left != nullptr && k.templateChildren == *left) {
      continue;
    }
    const std::ptrdiff_t shared =
        std::ranges::count_if(k.templateChildren, [&](flecs::entity_t c) { return std::ranges::contains(node.children, c); });
    if (shared > bestShared) {
      best = &k;
      bestShared = shared;
    }
  }
  if (best == nullptr) {
    return false;
  }
  std::unordered_set<flecs::entity_t> ofTemplate;
  for (const flecs::entity_t child : node.children) {
    if (const auto at = map.find(child); at != map.end() && !ownsPlace(at->second)) {
      ofTemplate.insert(at->second.id());
    }
  }
  std::vector<flecs::entity_t> now;
  for (const flecs::entity child : childrenOf(parent)) {
    now.push_back(child.id());
  }
  std::vector<flecs::entity_t> order = now;
  std::vector<flecs::entity_t> moving;
  std::ranges::copy_if(best->children, std::back_inserter(moving), [&](flecs::entity_t child) {
    return !ofTemplate.contains(child) && std::ranges::contains(now, child);
  });
  std::erase_if(order, [&](flecs::entity_t child) { return std::ranges::contains(moving, child); });
  // The last first, so that what stood behind each is there.
  for (const flecs::entity_t child : std::views::reverse(moving)) {
    auto place = order.end();
    for (auto next = std::ranges::find(best->children, child) + 1; next != best->children.end() && place == order.end(); ++next) {
      place = std::ranges::find(order, *next);
    }
    order.insert(place, child);
  }
  if (order == now) {
    return false;
  }
  setOrder(parent, order);
  return true;
}

// Takes the instance's entities for `removed` out of sight instead of deleting them.
void park(const flecs::world& world, flecs::entity instance, const std::vector<flecs::entity_t>& removed,
          const TemplateSnapshot& original, const InstanceMap& map) {
  std::unordered_map<flecs::entity_t, const NodeSnapshot*> nodes;
  for (const NodeSnapshot& n : original.nodes) {
    nodes.emplace(n.node, &n);
  }
  ParkedParts& parked = registry(world).parked[instance.id()];
  std::unordered_set<flecs::entity_t> gone;
  for (const flecs::entity_t node : removed) {
    const auto known = nodes.find(node);
    if (known == nodes.end()) {
      continue;
    }
    ParkedPart part{.entity = {}, .holder = {}, .node = *known->second};
    if (const auto at = map.find(node); at != map.end() && at->second.is_alive() && at->second != instance) {
      part.entity = at->second;
      const auto parent = map.find(part.node.parent);
      const bool placed = ownsPlace(part.entity) || parent == map.end() || part.entity.parent() != parent->second;
      if (placed) {
        registry(world).displaced[instance.id()].push_back({.entity = part.entity, .parent = part.entity.parent()});
      }
      if (placed || !gone.contains(part.entity.parent().id())) {
        part.holder = world.prefab();
        part.node.parent = 0;  // moves to its place when it comes back
        part.entity.child_of(part.holder);
      }
      gone.insert(part.entity.id());
    }
    parked.insert_or_assign(node, std::move(part));
  }
}

// The entities of an instance, made from its template, that stay although they are inside of
// one that goes (`removed`): the topmost ones.
std::vector<flecs::entity> stayingInside(const flecs::world& world, const std::vector<flecs::entity_t>& removed,
                                         const InstanceMap& map) {
  std::vector<flecs::entity> found;
  std::unordered_set<flecs::entity_t> going;
  for (const flecs::entity_t node : removed) {
    if (const auto at = map.find(node); at != map.end() && at->second.is_alive()) {
      going.insert(at->second.id());
    }
  }
  const auto look = [&](this const auto& self, flecs::entity entity) -> void {
    entity.children([&](flecs::entity child) {
      if (going.contains(child.id())) {
        return;  // looked into by itself
      }
      const InstanceOf* of = child.try_get<InstanceOf>();
      if (const auto at = of != nullptr ? map.find(of->node) : map.end(); at != map.end() && at->second == child) {
        found.push_back(child);
      } else {
        self(child);
      }
    });
  };
  for (const flecs::entity_t id : going) {
    look(world.entity(id));
  }
  return found;
}

// An entity of an instance that is to follow the template to another parent.
struct Following {
  flecs::entity entity;
  flecs::entity_t parent{0};  // the template's
};

// Moves them, each once its new parent is not inside of it: another one may have to leave
// first. Where the instance moved things itself, it can stay so; then the instance's place wins
// and the entity stays where it is. Whether any moved; `into`, `arrived`: which and where.
bool follow(std::vector<Following> moves, flecs::entity instance, flecs::entity root, const InstanceMap& map,
            std::unordered_set<flecs::entity_t>& into, std::unordered_set<flecs::entity_t>& arrived) {
  bool changed = false;
  for (bool progress = true; progress && !moves.empty();) {
    const std::size_t count = std::erase_if(moves, [&](const Following& move) {
      const auto parent = map.find(move.parent);
      if (parent == map.end() || !parent->second.is_alive()) {
        return true;  // the instance lacks it: the entity stays
      }
      if (isWithin(parent->second, move.entity)) {
        return false;
      }
      moveTo(move.entity, parent->second);
      into.insert(parent->second.id());
      arrived.insert(move.entity.id());
      changed = true;
      return true;
    });
    progress = count > 0;
  }
  const auto name = [](flecs::entity entity) {
    const Part* part = entity.try_get<Part>();
    return part != nullptr && !part->name.empty() ? "'" + part->name + "'" : std::string{"an entity without a Part"};
  };
  for (const Following& move : moves) {
    recordPlace(move.entity);
    const flecs::entity parent = map.at(move.parent);
    const std::string where = instance.has<Template>() ? instance.name().c_str() : "an instance";
    detail::say(MessageLevel::Warning, "templates", "%s does not move into %s in %s, as %s has it: there it is around it",
                name(move.entity).c_str(), name(parent).c_str(), where.c_str(), root.name().c_str());
  }
  return changed;
}

// What a switch before took from its own place, back to it where this version has both again.
bool returnDisplaced(const flecs::world& world, flecs::entity instance, std::unordered_set<flecs::entity_t>& into,
                     std::unordered_set<flecs::entity_t>& arrived) {
  auto& all = registry(world).displaced;
  const auto known = all.find(instance.id());
  if (known == all.end()) {
    return false;
  }
  bool changed = false;
  std::erase_if(known->second, [&](const Displaced& displaced) {
    if (!displaced.entity.is_alive() || !displaced.parent.is_alive()) {
      return true;
    }
    if (!isWithin(displaced.entity, instance) || !isWithin(displaced.parent, instance) ||
        isWithin(displaced.parent, displaced.entity)) {
      return false;
    }
    moveTo(displaced.entity, displaced.parent);
    recordPlace(displaced.entity);
    into.insert(displaced.parent.id());
    arrived.insert(displaced.entity.id());
    changed = true;
    return true;
  });
  if (known->second.empty()) {
    all.erase(known);
  }
  return changed;
}

// Brings one instance of `root` up to date, from `before` to `now`; `known`: what differs
// between them.
bool applyToInstance(const flecs::world& world, flecs::entity root, const TemplateSnapshot& before,
                     const TemplateSnapshot& now, const TemplateDiff& known, flecs::entity instance,
                     const VersionSwitch* switched) {
  // What was parked and is in this version again: it counts as there before.
  TemplateSnapshot withParked;
  std::optional<TemplateDiff> own;
  InstanceMap returned;
  std::vector<flecs::entity> holders;
  if (switched != nullptr && instance.has(flecs::Prefab)) {
    auto& all = registry(world).parked;
    if (const auto parked = all.find(instance.id()); parked != all.end()) {
      for (const NodeSnapshot& n : now.nodes) {
        const auto at = parked->second.find(n.node);
        if (at == parked->second.end()) {
          continue;
        }
        if (withParked.nodes.empty()) {
          withParked = before;
        }
        withParked.nodes.push_back(std::move(at->second.node));
        if (at->second.entity.is_valid() && at->second.entity.is_alive()) {
          returned.emplace(n.node, at->second.entity);
          if (at->second.holder.is_valid()) {
            holders.push_back(at->second.holder);
          }
        }
        parked->second.erase(at);
      }
      if (!withParked.nodes.empty()) {
        own = diffOf(withParked, now, world.component<Part>().id());
      }
    }
  }
  const TemplateDiff& diff = own ? *own : known;
  InstanceMap map = mapInstance(instance, root, diff.nodes);
  map.merge(returned);
  std::unordered_set<flecs::entity_t> withOld;
  if (switched != nullptr && !switched->pairs.empty()) {
    // The old version's values refer to its entities: they are the same in the instance.
    withOld = diff.nodes;
    for (const auto& [to, from] : switched->pairs) {
      withOld.insert(from.id());
      if (const auto at = map.find(to); at != map.end()) {
        map.emplace(from.id(), at->second);
      }
    }
  }
  const std::unordered_set<flecs::entity_t>& nodes = withOld.empty() ? diff.nodes : withOld;
  bool changed = false;
  const bool keepsOrder = switched != nullptr && instance.has(flecs::Prefab);
  std::unordered_set<flecs::entity_t> movedInto;  // entities of the instance
  if (keepsOrder) {
    rememberOrders(world, instance, *switched->original, map);
  }
  std::unordered_set<flecs::entity_t> arrived;  // what was moved
  // What goes to another parent with the template: not what the instance put elsewhere itself.
  std::vector<Following> moves;
  for (const NodeChange& change : diff.changed) {
    const auto at = map.find(change.now->node);
    if (change.old == nullptr || change.old->parent == change.now->parent || at == map.end() || !at->second.is_alive()) {
      continue;
    }
    if (change.old->parent != 0) {  // 0: comes back from where it was parked
      const auto parent = map.find(change.old->parent);
      if (ownsPlace(at->second) || parent == map.end() || at->second.parent() != parent->second) {
        const auto wanted = map.find(change.now->parent);
        if (switched != nullptr || wanted == map.end() || at->second.parent() != wanted->second) {
          recordPlace(at->second);
        }
        continue;
      }
    }
    moves.push_back({.entity = at->second, .parent = change.now->parent});
  }
  // What stays although it is inside of one that goes: where the template has it, also when
  // the instance had put it there.
  if (!diff.removed.empty()) {
    for (const flecs::entity entity : stayingInside(world, diff.removed, map)) {
      if (!std::ranges::contains(moves, entity, &Following::entity)) {
        if (keepsOrder) {
          registry(world).displaced[instance.id()].push_back({.entity = entity, .parent = entity.parent()});
        }
        moves.push_back({.entity = entity, .parent = world.entity(entity.get<InstanceOf>().node).parent().id()});
      }
      forgetPlace(entity);
      moveTo(entity, instance);
    }
  }
  // Removed template entities: their copies go (with what the application put into them).
  if (switched != nullptr && !diff.removed.empty() && instance.has(flecs::Prefab)) {
    park(world, instance, diff.removed, *switched->original, map);
    changed = true;
  }
  for (const flecs::entity_t removed : diff.removed) {
    const auto at = map.find(removed);
    if (at != map.end() && at->second.is_alive() && at->second != instance &&
        !(switched != nullptr && instance.has(flecs::Prefab))) {
      at->second.destruct();
      changed = true;
    }
    map.erase(removed);
  }
  // Added ones: copied with their new descendants (those that existed are moved below).
  InstanceMap added;
  for (const NodeChange& change : diff.changed) {
    if (change.old != nullptr || map.contains(change.now->node)) {
      continue;
    }
    const auto parent = map.find(change.now->parent);
    if (parent == map.end() || !parent->second.is_alive()) {
      continue;
    }
    InstanceMap copies;
    copyNode(
        world.entity(change.now->node), parent->second,
        [&](flecs::entity child) { return !diff.before.contains(child.id()); }, copies, true);
    map.insert(copies.begin(), copies.end());
    added.merge(copies);
    changed = true;
  }
  pointIntoInstance(added, map, nodes);
  if (!moves.empty()) {
    changed = follow(std::move(moves), instance, root, map, movedInto, arrived) || changed;
  }
  if (keepsOrder) {
    changed = returnDisplaced(world, instance, movedInto, arrived) || changed;
  }
  // Renamed ones and component changes.
  const FieldMapper mapped{root, map, switched != nullptr ? switched->from : flecs::entity{}};
  for (const NodeChange& change : diff.changed) {
    const NodeSnapshot& n = *change.now;
    const auto at = map.find(n.node);
    if (change.old == nullptr || at == map.end() || !at->second.is_alive()) {
      continue;
    }
    const flecs::entity entity = at->second;
    if (change.old->name != n.name && entity != instance && !n.name.empty() &&
        !entity.parent().lookup(n.name.c_str()).is_valid()) {
      entity.set_name(n.name.c_str());
      changed = true;
    }
    changed = applyComponents(world, change, world.entity(n.node), entity, map, nodes, mapped, switched != nullptr) || changed;
  }
  // Child order, where the template's changed.
  for (const NodeChange& change : diff.changed) {
    const NodeSnapshot& n = *change.now;
    const auto at = map.find(n.node);
    if ((change.old != nullptr && change.old->children == n.children) || at == map.end() || !at->second.is_alive()) {
      continue;
    }
    changed = reorder(at->second, n.children, change.old != nullptr ? change.old->children : n.children, map, arrived) || changed;
    movedInto.erase(at->second.id());
    if (keepsOrder) {
      const std::vector<flecs::entity_t>* left = switched->pairs.empty() && change.old != nullptr ? &change.old->children : nullptr;
      changed = recallOrder(world, instance, at->second, n, left, map) || changed;
    }
  }
  // Entities that came back as they were left (parked), and what was moved out of them
  // meanwhile with them; those that got something back which the instance had put elsewhere.
  if (!movedInto.empty()) {
    for (const NodeSnapshot& n : now.nodes) {
      if (const auto at = map.find(n.node); at != map.end() && movedInto.contains(at->second.id())) {
        changed = reorder(at->second, n.children, n.children, map, arrived) || changed;
        if (keepsOrder) {
          changed = recallOrder(world, instance, at->second, n, nullptr, map) || changed;
        }
      }
    }
  }
  for (const flecs::entity holder : holders) {
    holder.destruct();
  }
  if (changed) {
    markLayoutDirty(instance);
    if (instance.has(flecs::Prefab)) {
      templateChanged(instance);  // an instance inside another template: that one changed
    } else if (diff.parts) {
      detail::checkBehaviorsAround(instance);
    }
  }
  return changed;
}

// `instances`: gives the instances of `root`; not `apart`. `switching`: what changed is
// that other versions of templates are shown inside it. `templatesOnly`: not into the scene.
bool syncTemplate(const flecs::world& world, flecs::entity root, flecs::entity apart, bool switching, bool templatesOnly,
                  const std::function<const std::vector<flecs::entity>&(flecs::entity)>& instances) {
  TemplateRegistry& reg = registry(world);
  TemplateSnapshot now = snapshotOf(root);
  const auto at = reg.snapshots.find(root.id());
  if (at == reg.snapshots.end()) {
    reg.snapshots.emplace(root.id(), std::move(now));
    return false;
  }
  if (at->second == now) {
    return false;
  }
  const TemplateSnapshot before = std::move(at->second);
  const TemplateDiff diff = diffOf(before, now, world.component<Part>().id());
  at->second = now;
  const VersionSwitch inside{.from = root, .original = &before};
  bool changed = false;
  for (const flecs::entity instance : instances(root)) {
    if (instance != apart && instance.is_alive() && (!templatesOnly || instance.has(flecs::Prefab))) {  // else it went with another template's change
      changed = applyToInstance(world, root, before, now, diff, instance, switching ? &inside : nullptr) || changed;
    }
  }
  return changed;
}

}  // namespace

void registerTemplateComponents(const flecs::world& world) {
  world.component<Template>();
  world.component<InstanceOf>();
  world.component<Part>();
  world.component<OverriddenField>();
  world.component<TemplateOverrides>();
  world.component<TemplateSource>();
  world.set<detail::NotesGivenOn>({.component = world.component<InstanceOf>(), .counts = [](flecs::entity component) {
                                     return detail::isCopiedComponent(component) &&
                                            componentRole(component) != ComponentRole::Computed;
                                   }});
  world.component<TemplateRegistry>();
  world.component<detail::InTemplateGroups>();
}

bool detail::redirectReferences(const flecs::world& world, const ValueLocation& value,
                                const std::function<flecs::entity_t(flecs::entity_t)>& redirect) {
  if (!redirectEntities(world, value.type, value.pointer, redirect)) {
    return false;
  }
  const flecs::entity list = world.component<std::vector<flecs::entity>>();
  const auto prune = [&](flecs::entity_t type, void* at) {
    if (type == list) {
      std::erase_if(*static_cast<std::vector<flecs::entity>*>(at), [](flecs::entity e) { return e.id() == 0; });
    }
  };
  prune(value.type, value.pointer);
  eachMember(world.entity(value.type),
             [&](const ecs_member_t& member) { prune(member.type, static_cast<char*>(value.pointer) + member.offset); });
  return true;
}

bool detail::templateUses(flecs::entity templ, flecs::entity target) {
  std::unordered_set<flecs::entity_t> seen;
  return templ == target || contains(templ, target, seen);
}

void detail::dropTemplate(flecs::entity templ) {
  const flecs::world world = templ.world();
  TemplateRegistry& reg = registry(world);
  reg.snapshots.erase(templ.id());
  std::erase(reg.changed, templ.id());
  templ.destruct();
}

flecs::entity templateScope(const flecs::world& world) {
  registerTemplateComponents(world);
  // Ordered: templatesOf() gives them in the order they were made.
  return world.entity("plum::templates").add(flecs::OrderedChildren);
}

flecs::entity detail::newTemplate(const flecs::world& world, std::string_view name) {
  const flecs::entity scope = detail::scopeForNew(world);
  const std::string text{name};
  if (text.empty() || scope.lookup(text.c_str(), false).is_valid()) {
    return {};
  }
  registerReflection(world);  // fields are compared and copied through it
  // Ordered: its children keep their order also without a Transform2D (see scene.hpp).
  return world.prefab().child_of(scope).set_name(text.c_str()).add<Template>().add(flecs::OrderedChildren);
}

flecs::entity detail::newVariant(const flecs::world& world, std::string_view name, flecs::entity base) {
  const flecs::entity scope = detail::scopeForNew(world);
  const std::string text{name};
  if (text.empty() || scope.lookup(text.c_str(), false).is_valid() || !base.is_valid() || !base.is_alive() ||
      !base.has<Template>()) {
    return {};
  }
  base = detail::regularVersion(base);  // what groups change is taken over with the next sync
  detail::instancesInTemplatesChanged(world);
  syncTemplatesExcept(world, {});  // it starts from the base as it is
  ensureSnapshot(world, base);
  InstanceMap map;
  const flecs::entity made = copyNode(base, scope, {}, map, false, true);
  return made.set_name(text.c_str()).add<Template>().add(flecs::OrderedChildren);
}

flecs::entity findTemplate(const flecs::world& world, std::string_view name) {
  const std::string text{name};
  const flecs::entity found = templateScope(world).lookup(text.c_str());
  return found.is_valid() && found.has<Template>() ? found : flecs::entity{};
}

std::vector<flecs::entity> templatesOf(const flecs::world& world) {
  std::vector<flecs::entity> templates;
  templateScope(world).children([&](flecs::entity child) {
    if (child.has<Template>()) {
      templates.push_back(child);
    }
  });
  return templates;
}

flecs::entity instantiate(flecs::entity parent, flecs::entity templ) {
  const flecs::entity made = detail::copyTemplate(parent, templ);
  detail::runBehaviors(made);
  return made;
}

flecs::entity detail::copyTemplate(flecs::entity parent, flecs::entity templ) {
  if (!parent.is_valid() || !parent.is_alive() || !templ.is_valid() || !templ.is_alive() || !templ.has<Template>()) {
    return {};
  }
  const flecs::world world = templ.world();
  registerTemplateComponents(world);
  const flecs::entity outer = templateRootOf(parent);
  if (outer.is_valid()) {
    // Templates are made of the regular ones, whatever is shown at the moment, and follow
    // the groups with the next sync.
    templ = detail::regularVersion(templ);
    detail::instancesInTemplatesChanged(world);
  } else if (!parent.has<detail::ExactTemplate>()) {
    templ = detail::shownVersion(templ);
  }
  if (outer.is_valid()) {
    std::unordered_set<flecs::entity_t> seen;
    if (outer == templ || contains(templ, outer, seen)) {
      return {};  // the template would contain itself
    }
  }
  syncTemplatesExcept(world, {});  // instances made now start from the template as it is
  ensureSnapshot(world, templ);
  InstanceMap map;
  const flecs::entity made = copyNode(templ, parent, {}, map, false);
  if (outer.is_valid()) {
    templateChanged(outer);
  }
  return made;
}

namespace {

flecs::entity nodeAt(flecs::entity entity, int level) {
  flecs::entity node = nodeOf(entity);
  for (; level > 0 && node.is_valid(); --level) {
    node = nodeOf(node);
  }
  return node;
}

// What `entity`, below `source`, is an instance of once `source` is copied out of the
// instances around it: the node of the outermost instance that lies in the subtree
// (InstanceOf of a scene's entity leads to the outer template's node first, from there to
// the nested template's), and how many steps from its InstanceOf that is.
std::pair<flecs::entity, int> nestedNode(flecs::entity entity, flecs::entity source, bool sourceCounts) {
  for (int level = 0; level < 64 && nodeAt(entity, level).is_valid(); ++level) {
    const flecs::entity root = templateRootOf(nodeAt(entity, level));
    for (flecs::entity a = entity; a != source || sourceCounts; a = a.parent()) {
      // In between can be what the instance added, if it moved the entity in there.
      if (const flecs::entity node = nodeAt(a, level); node.is_valid() && node == root) {
        return {nodeAt(entity, level), level};
      }
      if (a == source) {
        break;
      }
    }
  }
  return {};
}

// Copies made for a template: nested instances keep (or get) their InstanceOf, the rest is
// the template's own; what belongs to one entity of a scene only goes.
void settleCopies(const Copies& copies, flecs::entity source, bool sourceCounts) {
  std::vector<std::pair<flecs::entity, int>> nodes;
  std::ranges::transform(copies, std::back_inserter(nodes),
                         [&](const auto& c) { return nestedNode(c.first, source, sourceCounts); });
  for (std::size_t i = 0; i < copies.size(); ++i) {
    const auto [from, copy] = copies[i];
    if (nodes[i].first.is_valid()) {
      copy.set<InstanceOf>({nodes[i].first.id()});
    } else {
      copy.remove<InstanceOf>();
    }
    if (!nodes[i].first.is_valid() || nodes[i].second > 0) {
      copy.remove<TemplateOverrides>();  // recorded against another template
    }
    copy.remove<Persist>();
    copy.remove<BehaviorErrors>();
    if (laidOut(from)) {
      copy.ensure<Transform2D>().position = glm::vec2{0.0F};
    }
  }
}

// Takes from `to`, a template's copy of `from`, what a widget gave that and gives every
// instance anyway; not what the template of `from` has too.
void leaveOutGiven(flecs::entity from, flecs::entity to) {
  const detail::GivenByWidgets* noted = from.try_get<detail::GivenByWidgets>();
  if (noted == nullptr) {
    return;
  }
  for (const auto& given : noted->given) {
    const flecs::entity component = from.world().entity(given.component);
    if (detail::isAsGivenByWidget(from, component) && !(nodeOf(from).is_valid() && nodeOf(from).has(component))) {
      to.remove(component);
    }
  }
  to.remove<detail::GivenByWidgets>();
}

// `made`'s component C as `base` has it (or none).
template <class C>
void takeOver(flecs::entity base, flecs::entity made) {
  if (const C* value = base.try_get<C>()) {
    const C copy = *value;
    made.set<C>(copy);
  } else {
    made.remove<C>();
  }
  dropOverrides(made, made.world().component<C>().id());
}

// makeTemplateFrom() and makeVariantFrom(): `variant` keeps what `source` itself is an
// instance of.
flecs::entity templateFrom(flecs::entity source, std::string_view name, bool makeInstance, bool variant) {
  const flecs::world world = source.world();
  const flecs::entity scope = detail::scopeForNew(world);
  const std::string text{name};
  if (text.empty() || scope.lookup(text.c_str()).is_valid()) {
    return {};
  }
  detail::syncTemplatesExcept(world, {});  // what is copied is up to date
  detail::instancesInTemplatesChanged(world);
  const detail::RegularTemplates regular{templateRootOf(source)};  // a template: as it is defined
  Copies copies;
  detail::SubtreeCopy options{.prefab = true, .nameRoot = false, .leaveOut = 0, .includeChild = {}, .copied = [&](flecs::entity from, flecs::entity to) {
                                copies.emplace_back(from, to);
                                leaveOutGiven(from, to);
                              }};
  const flecs::entity made = detail::copySubtree(source, scope, options);
  settleCopies(copies, source, variant);
  made.set_name(text.c_str()).add<Template>().add(flecs::OrderedChildren);
  if (const flecs::entity base = nodeOf(made); variant && base.is_valid()) {
    ensureSnapshot(world, base);
    if (!source.has<Template>()) {  // where it stands and what it is there are its own
      takeOver<Transform2D>(base, made);
      takeOver<Part>(base, made);
    }
  }
  if (makeInstance && !source.has<Template>()) {
    for (const auto& [from, to] : copies) {
      from.remove<TemplateOverrides>();
      from.set<InstanceOf>({to.id()});
    }
    templateChanged(source);  // inside a template: a nested instance now
    detail::checkBehaviorsAround(source);  // parts below it are found through it now
  }
  ensureSnapshot(world, made);
  return made;
}

}  // namespace

flecs::entity makeTemplateFrom(flecs::entity source, std::string_view name, bool makeInstance) {
  if (!source.is_valid() || !source.is_alive()) {
    return {};
  }
  return templateFrom(source, name, makeInstance, source.has<Template>() && baseOf(source).is_valid());
}

flecs::entity makeVariantFrom(flecs::entity instance, std::string_view name) {
  if (!instance.is_valid() || !instance.is_alive() || instance.has<Template>() || !isInstanceRoot(instance)) {
    return {};
  }
  return templateFrom(instance, name, true, true);
}

flecs::entity baseOf(flecs::entity templ) {
  if (!templ.is_valid() || !templ.is_alive() || !templ.has<Template>()) {
    return {};
  }
  const flecs::entity node = nodeOf(templ);
  return node.is_valid() && node.has<Template>() ? node : flecs::entity{};
}

std::vector<flecs::entity> variantsOf(flecs::entity templ) {
  std::vector<flecs::entity> variants;
  if (templ.is_valid() && templ.is_alive()) {
    const flecs::world world = templ.world();
    std::ranges::copy_if(templatesOf(world), std::back_inserter(variants),
                         [&](flecs::entity other) { return baseOf(other) == templ; });
  }
  return variants;
}

bool detail::wouldNest(flecs::entity source, flecs::entity into) {
  bool nests = false;
  const auto check = [&](this const auto& self, flecs::entity entity) -> void {
    const flecs::entity node = nestedNode(entity, source, true).first;
    const flecs::entity used = node.is_valid() ? templateRootOf(node) : flecs::entity{};
    nests = nests || (used.is_valid() && templateUses(used, into));
    entity.children([&](flecs::entity child) { self(child); });
  };
  check(source);
  return nests;
}

flecs::entity copyIntoTemplate(flecs::entity source, flecs::entity parent) {
  Copies copies;
  return detail::copyIntoTemplate(source, parent, copies);
}

flecs::entity detail::copyIntoTemplate(flecs::entity source, flecs::entity parent, Copies& copies,
                                       const std::function<bool(flecs::entity)>& include) {
  if (!source.is_valid() || !source.is_alive() || !parent.is_valid() || !parent.is_alive()) {
    return {};
  }
  const flecs::entity into = templateRootOf(parent);
  if (!into.is_valid()) {
    return {};
  }
  if (source.has<Template>()) {
    return instantiate(parent, source);
  }
  for (flecs::entity p = parent; p.is_valid() && p.id() != 0; p = p.parent()) {
    if (p == source) {
      return {};
    }
  }
  if (wouldNest(source, into)) {
    return {};
  }
  // The template's own part names, not those inside nested instances.
  std::unordered_set<std::string> parts;
  const auto collect = [&](this const auto& self, flecs::entity entity) -> void {
    entity.children([&](flecs::entity child) {
      if (const Part* p = child.try_get<Part>()) {
        parts.insert(p->name);
      }
      if (!isInstanceRoot(child)) {
        self(child);
      }
    });
  };
  collect(into);
  detail::SubtreeCopy options{.prefab = false, .nameRoot = false, .leaveOut = 0, .includeChild = include, .copied = [&](flecs::entity from, flecs::entity to) {
                                copies.emplace_back(from, to);
                                leaveOutGiven(from, to);
                              }};
  const flecs::entity made = detail::copySubtree(source, parent, options);
  settleCopies(copies, source, true);
  for (const auto& [from, to] : copies) {
    const Part* p = to.try_get<Part>();
    if (p == nullptr || p->name.empty() || (nodeOf(to).is_valid() && !isInstanceRoot(to))) {
      continue;  // unnamed, or named by the nested template
    }
    std::string free = p->name;
    for (int number = 2; !parts.insert(free).second; ++number) {
      free = p->name + std::to_string(number);
    }
    if (free != p->name) {
      to.set<Part>({std::move(free)});
    }
  }
  templateChanged(parent);
  return made;
}

bool renameTemplate(flecs::entity templ, std::string_view name) {
  const std::vector<flecs::entity> versions = detail::versionsInGroups(templ);
  if (!templ.is_valid() || !templ.is_alive() || !templ.has<Template>()) {
    return false;
  }
  const flecs::world world = templ.world();
  const std::string text{name};
  if (text.empty() || templ.parent().lookup(text.c_str()).is_valid() ||
      std::ranges::any_of(versions, [&](flecs::entity version) {
        return std::ranges::any_of(groupsOfTemplate(version),
                                   [&](flecs::entity group) { return findGroupTemplate(group, text).is_valid(); });
      })) {
    return false;
  }
  templ.set_name(text.c_str());
  for (const flecs::entity version : versions) {
    version.set_name(text.c_str());  // still versions of it
  }
  detail::instancesInTemplatesChanged(world);
  templateChanged(templ);
  return true;
}

bool usesTemplate(flecs::entity templ, flecs::entity other) {
  return templ.is_valid() && templ.is_alive() && other.is_valid() && detail::templateUses(templ, other);
}

std::vector<flecs::entity> instancesOf(flecs::entity templ) {
  std::vector<flecs::entity> instances;
  if (!templ.is_valid() || !templ.is_alive()) {
    return instances;
  }
  templ.world().each([&](flecs::entity entity, const InstanceOf& of) {
    if (of.node == templ.id()) {
      instances.push_back(entity);
    }
  });
  return instances;
}

void templateChanged(flecs::entity entity) {
  if (!entity.is_valid() || !entity.is_alive()) {
    return;
  }
  const flecs::entity root = templateRootOf(entity);
  if (!root.is_valid()) {
    return;
  }
  const flecs::world world = entity.world();
  std::vector<flecs::entity_t>& changed = registry(world).changed;
  if (!std::ranges::contains(changed, root.id())) {
    changed.push_back(root.id());
  }
}

namespace {
bool syncChanged(const flecs::world& world, flecs::entity apart, bool switching, bool templatesOnly = false);
}  // namespace

bool syncTemplates(const flecs::world& world) {
  const bool synced = detail::syncTemplatesExcept(world, {});
  return detail::showGroupTemplates(world) || synced;
}

bool detail::syncTemplatesExcept(const flecs::world& world, flecs::entity apart) { return syncChanged(world, apart, false); }

namespace {

bool syncChanged(const flecs::world& world, flecs::entity apart, bool switching, bool templatesOnly) {
  TemplateRegistry* reg = world.try_get_mut<TemplateRegistry>();
  if (reg == nullptr || reg->changed.empty()) {
    return false;
  }
  PLUM_ZONE_SCOPED;
  bool changed = false;
  // A synced template can mark the templates its instances sit in: those follow in the
  // same call (nesting has no cycles, so this ends; the bound guards against surprises).
  for (int round = 0; round < 64; ++round) {
    std::vector<flecs::entity_t> pending = std::move(world.get_mut<TemplateRegistry>().changed);
    world.get_mut<TemplateRegistry>().changed.clear();
    if (pending.empty()) {
      break;
    }
    // The instances of all of them, looked for once and only when a template did change. A
    // sync makes no direct instance of a template (copies point at the entities of the one
    // being synced), so none is missed.
    std::optional<InstancesByTemplate> found;
    const auto instances = [&](flecs::entity root) -> const std::vector<flecs::entity>& {
      if (!found) {
        found = allInstancesOf(world, pending);
      }
      return found->at(root.id());
    };
    for (const flecs::entity_t id : pending) {
      const flecs::entity root = world.entity(id);
      if (!root.is_alive()) {
        world.get_mut<TemplateRegistry>().snapshots.erase(id);
        continue;
      }
      changed = syncTemplate(world, root, apart, switching, templatesOnly, instances) || changed;
    }
  }
  return changed;
}

// Gives an instance of `from` the entities, components and values of `to`.
bool switchInstance(const flecs::world& world, flecs::entity to, const TemplateSnapshot& before,
                    const TemplateSnapshot& now, const TemplateDiff& diff, flecs::entity instance,
                    const VersionSwitch& switched, const std::unordered_set<flecs::entity_t>& nodes) {
  const InstanceMap map = mapInstance(instance, switched.from, nodes);
  for (const auto& [made, existing] : switched.pairs) {
    if (const auto at = map.find(existing.id()); at != map.end()) {
      at->second.set<InstanceOf>({made});
    }
  }
  return applyToInstance(world, to, before, now, diff, instance, &switched);
}

}  // namespace

bool detail::switchInstances(const flecs::world& world, const std::vector<ShownVersion>& versions, flecs::entity below,
                             bool templatesOnly) {
  PLUM_ZONE_SCOPED;
  bool changed = syncTemplatesExcept(world, {});
  // What was parked for instances that are gone.
  std::erase_if(registry(world).parked, [&](const auto& entry) {
    if (world.is_alive(entry.first)) {
      return false;
    }
    for (const auto& [node, part] : entry.second) {
      if (part.holder.is_valid() && part.holder.is_alive()) {
        part.holder.destruct();
      }
    }
    return true;
  });
  std::erase_if(registry(world).orders, [&](const auto& entry) { return !world.is_alive(entry.first); });
  std::erase_if(registry(world).displaced, [&](const auto& entry) { return !world.is_alive(entry.first); });
  std::vector<flecs::entity_t> roots;
  for (const ShownVersion& version : versions) {
    for (const flecs::entity other : version.others) {
      roots.push_back(other.id());
    }
  }
  if (roots.empty()) {
    return changed;
  }
  const InstancesByTemplate found = allInstancesOf(world, roots);
  const auto isBelow = [&](flecs::entity entity) {
    for (flecs::entity e = entity; e.is_valid(); e = e.parent()) {
      if (e == below) {
        return true;
      }
    }
    return false;
  };
  for (const ShownVersion& version : versions) {
    for (const flecs::entity from : version.others) {
      std::vector<flecs::entity> instances = found.at(from.id());
      std::erase_if(instances, [&](flecs::entity e) {
        return !e.is_alive() || !followsShownVersion(e, from) || (below.is_valid() && !isBelow(e)) ||
               (templatesOnly && !e.has(flecs::Prefab));
      });
      if (instances.empty()) {
        continue;
      }
      ensureSnapshot(world, from);
      ensureSnapshot(world, version.shown);
      // Copies: the registry's change while instances are switched.
      const TemplateSnapshot original = registry(world).snapshots.at(from.id());
      const TemplateSnapshot now = registry(world).snapshots.at(version.shown.id());
      VersionSwitch switched{.from = from, .original = &original, .pairs = pairVersions(from, version.shown)};
      // The old version, with the new one's entities where both have one.
      std::unordered_map<flecs::entity_t, flecs::entity_t> renamed;
      for (const auto& [made, existing] : switched.pairs) {
        renamed.emplace(existing.id(), made);
      }
      const auto rename = [&](flecs::entity_t& id) {
        if (const auto at = renamed.find(id); at != renamed.end()) {
          id = at->second;
        }
      };
      TemplateSnapshot before = original;
      std::unordered_set<flecs::entity_t> nodes;
      for (NodeSnapshot& n : before.nodes) {
        nodes.insert(n.node);
        rename(n.node);
        rename(n.parent);
        std::ranges::for_each(n.children, rename);
      }
      const TemplateDiff diff = diffOf(before, now, world.component<Part>().id());
      for (const flecs::entity instance : instances) {
        changed = switchInstance(world, version.shown, before, now, diff, instance, switched, nodes) || changed;
      }
      // Into the instances of templates in which something was switched, before those are.
      changed = syncChanged(world, {}, true, templatesOnly) || changed;
    }
  }
  return changed;
}

bool detail::canMake(const flecs::world& world) {
  const flecs::entity probe = world.entity().set<Part>({});
  const bool made = probe.has<Part>();
  probe.destruct();
  return made;
}

// What the templates were when the scene last got them.
struct detail::RegularTemplates::Shown {
  flecs::world world;
  std::vector<ShownVersion> versions;
  std::unordered_map<flecs::entity_t, TemplateSnapshot> snapshots;
};

detail::RegularTemplates::RegularTemplates(flecs::entity templ) {
  if (holdsGroupVersions(templ)) {
    begin(templ.world().get_world());
  }
}
detail::RegularTemplates::RegularTemplates(const flecs::world& world) {
  if (std::ranges::any_of(allTemplatesOf(world), holdsGroupVersions)) {
    begin(world.get_world());
  }
}

void detail::RegularTemplates::begin(const flecs::world& world) {
  if (!canMake(world) || !holdGroups(world, true)) {
    return;
  }
  syncTemplatesExcept(world, {});
  shown_ = std::make_unique<Shown>(Shown{.world = world, .versions = versionsShown(world), .snapshots = registry(world).snapshots});
  std::vector<ShownVersion> regular;
  for (const ShownVersion& version : shown_->versions) {
    regular.push_back({.shown = version.others.front(), .others = {version.shown}});
  }
  switchInstances(world, regular, {}, true);
}

// NOLINTNEXTLINE(bugprone-exception-escape): only without memory
detail::RegularTemplates::~RegularTemplates() {
  if (shown_ == nullptr) {
    return;
  }
  const flecs::world& world = shown_->world;
  switchInstances(world, shown_->versions, {}, true);
  // The scene saw nothing of this, so where a template is not exactly as it was (it was
  // changed meanwhile), the difference is still to come.
  TemplateRegistry& reg = registry(world);
  for (auto& [id, before] : shown_->snapshots) {
    if (const auto now = reg.snapshots.find(id); now != reg.snapshots.end() && world.is_alive(id) && now->second != before) {
      now->second = std::move(before);
      templateChanged(world.entity(id));
    }
  }
  holdGroups(world, false);
  syncTemplatesExcept(world, {});
}

void detail::moveParked(flecs::entity from, flecs::entity to, const std::function<flecs::entity(flecs::entity)>& target) {
  const flecs::world world = from.world();
  auto& orders = registry(world).orders;
  orders.erase(to.id());
  if (auto moved = orders.extract(from.id()); !moved.empty()) {
    for (auto& [node, known] : moved.mapped()) {
      for (KnownOrder& order : known) {
        for (flecs::entity_t& child : order.children) {
          child = target(world.entity(child)).id();
        }
      }
    }
    moved.key() = to.id();
    orders.insert(std::move(moved));
  }
  auto& displaced = registry(world).displaced;
  displaced.erase(to.id());
  if (auto moved = displaced.extract(from.id()); !moved.empty()) {
    for (Displaced& one : moved.mapped()) {
      one = {.entity = target(one.entity), .parent = target(one.parent)};
    }
    moved.key() = to.id();
    displaced.insert(std::move(moved));
  }
  auto& parked = registry(world).parked;
  if (auto moved = parked.extract(from.id()); !moved.empty()) {
    if (const auto old = parked.find(to.id()); old != parked.end()) {
      for (const auto& [node, part] : old->second) {
        if (part.holder.is_valid() && part.holder.is_alive()) {
          part.holder.destruct();
        }
      }
      parked.erase(old);
    }
    moved.key() = to.id();
    parked.insert(std::move(moved));
  }
}

bool isTemplateEntity(flecs::entity entity) {
  return entity.is_valid() && entity.is_alive() && templateRootOf(entity).is_valid();
}

flecs::entity templateOf(flecs::entity entity) {
  const flecs::entity node = entity.is_valid() && entity.is_alive() ? nodeOf(entity) : flecs::entity{};
  return node.is_valid() ? templateRootOf(node) : flecs::entity{};
}

flecs::entity instanceRoot(flecs::entity entity) {
  const flecs::entity made = entity.is_valid() && entity.is_alive() ? nodeOf(entity) : flecs::entity{};
  if (!made.is_valid()) {
    return {};
  }
  if (made.has<Template>()) {
    return entity;
  }
  // Around it can be others: the instance may have moved it into what was added to it.
  const flecs::entity root = templateRootOf(made);
  flecs::entity nearest;  // one of another template, with nothing added in between
  bool added = false;
  for (flecs::entity e = entity.parent(); e.is_valid() && e.id() != 0 && e.is_alive(); e = e.parent()) {
    const flecs::entity node = nodeOf(e);
    added = added || !node.is_valid();
    if (node.is_valid() && node.has<Template>()) {
      if (node == root) {
        return e;
      }
      nearest = nearest.is_valid() || added ? nearest : e;
    }
  }
  return nearest;
}

flecs::entity detail::instanceHolding(flecs::entity entity) {
  const flecs::entity instance = instanceRoot(entity);
  return instance != entity ? instance : flecs::entity{};
}

bool detail::canHoldPartsOf(flecs::entity parent, flecs::entity holding) {
  const flecs::entity root = nodeOf(holding);
  for (flecs::entity e = parent; e.is_valid() && e.id() != 0 && e.is_alive(); e = e.parent()) {
    if (e == holding) {
      return true;
    }
    if (nodeOf(e) == root) {
      return false;
    }
  }
  return false;
}

void detail::putInto(flecs::entity entity, flecs::entity parent, flecs::entity next) {
  moveTo(entity, parent);
  std::vector<flecs::entity_t> order;
  for (const flecs::entity child : childrenOf(parent)) {
    if (child == entity) {
      continue;
    }
    if (child == next) {
      order.push_back(entity.id());
    }
    order.push_back(child.id());
  }
  if (!std::ranges::contains(order, entity.id())) {
    order.push_back(entity.id());
  }
  setOrder(parent, order);
}

void detail::notePlace(flecs::entity entity) {
  forgetPlace(entity);
  const flecs::entity instance = instanceHolding(entity);
  if (!instance.is_valid()) {
    return;
  }
  // Of siblings in another order, any can be the one that seems to have moved: it is this one.
  if (std::ranges::any_of(placedParts(instance, nodeOf(instance)), [&](flecs::entity placed) {
        return placed == entity || (placed.parent() == entity.parent() && !ownsPlace(placed));
      })) {
    recordPlace(entity);
  }
}

namespace {

// Whether an instance may have put something elsewhere, without a map of it: `node` is what
// `entity` was made from, if anything.
bool mayHavePlaced(flecs::entity entity, flecs::entity node) {
  const flecs::world world = entity.world();
  bool found = false;
  std::vector<flecs::entity_t> here;
  entity.children([&](flecs::entity child) {
    const flecs::entity made = found ? flecs::entity{} : nodeOf(child);
    if (made.is_valid() && !made.has<Template>()) {
      found = ownsPlace(child) || made.parent() != node;
      here.push_back(made.id());
    }
    found = found || mayHavePlaced(child, made);
  });
  if (found || here.size() < 2 || !entity.has(flecs::OrderedChildren)) {
    return found;
  }
  std::vector<flecs::entity_t> wanted;
  node.children([&wanted](flecs::entity child) { wanted.push_back(child.id()); });
  return !comeInOrder(here, wanted);
}

}  // namespace

std::vector<flecs::entity> detail::placedParts(flecs::entity instance, flecs::entity root, std::vector<flecs::entity>* copies) {
  std::vector<flecs::entity> found;
  if (!mayHavePlaced(instance, root)) {
    return found;
  }
  const std::unordered_set<flecs::entity_t> nodes = nodesOf(root);
  const InstanceMap map = mapInstance(instance, root, nodes);
  const auto visit = [&](this const auto& self, flecs::entity entity) -> void {
    const auto nodeIn = [&](flecs::entity e) {
      const InstanceOf* of = e.try_get<InstanceOf>();
      const auto at = of != nullptr ? map.find(of->node) : map.end();
      return at != map.end() && at->second == e ? nodeOf(e) : flecs::entity{};
    };
    const flecs::entity node = nodeIn(entity);
    const std::vector<flecs::entity> children = childrenOf(entity);
    std::vector<flecs::entity_t> here;
    std::unordered_set<flecs::entity_t> placed;  // the template's
    for (const flecs::entity child : children) {
      if (const flecs::entity made = nodeIn(child); !made.is_valid()) {
        continue;
      } else if (ownsPlace(child) || made.parent() != node) {
        placed.insert(made.id());
      } else {
        here.push_back(made.id());
      }
    }
    if (here.size() > 1 && entity.has(flecs::OrderedChildren)) {
      std::vector<flecs::entity_t> wanted;
      node.children([&wanted](flecs::entity child) { wanted.push_back(child.id()); });
      placed.merge(outOfOrder(here, wanted));
    }
    for (const flecs::entity child : children) {
      if (const flecs::entity made = nodeIn(child); made.is_valid() && placed.contains(made.id())) {
        found.push_back(child);
      } else if (const InstanceOf* of = child.try_get<InstanceOf>(); of != nullptr && !made.is_valid()) {
        if (of->node == root.id()) {
          continue;  // another instance of it
        }
        if (copies != nullptr && nodes.contains(of->node)) {
          copies->push_back(child);
        }
      }
      self(child);
    }
  };
  visit(instance);
  return found;
}

flecs::entity part(flecs::entity instance, std::string_view path) {
  if (!instance.is_valid() || !instance.is_alive()) {
    return {};
  }
  flecs::entity current = instance;
  std::size_t start = 0;
  while (start <= path.size()) {
    const std::size_t dot = path.find('.', start);
    const std::string_view name = path.substr(start, dot == std::string_view::npos ? path.npos : dot - start);
    flecs::entity found;
    const auto visit = [&](this const auto& self, flecs::entity entity) -> void {
      entity.children([&](flecs::entity child) {
        if (found.is_valid()) {
          return;
        }
        const Part* p = child.try_get<Part>();
        if (p != nullptr && p->name == name) {
          found = child;
          return;
        }
        if (!isInstanceRoot(child) && !child.has<Template>()) {
          self(child);  // not into nested instances
        }
      });
    };
    visit(current);
    if (!found.is_valid()) {
      return {};
    }
    current = found;
    if (dot == std::string_view::npos) {
      return current;
    }
    start = dot + 1;
  }
  return {};
}

std::vector<std::string> partPaths(flecs::entity instance) {
  std::vector<std::string> paths;
  if (!instance.is_valid() || !instance.is_alive()) {
    return paths;
  }
  std::unordered_set<std::string> seen;  // part() finds the first of a path
  const auto visit = [&](this const auto& self, flecs::entity parent, const std::string& scope) -> void {
    parent.children([&](flecs::entity child) {
      const Part* named = child.try_get<Part>();
      const bool reachable = named != nullptr && !named->name.empty() && !named->name.contains('.');
      const std::string path = reachable ? scope + named->name : std::string{};
      const bool first = reachable && seen.insert(path).second;
      if (first) {
        paths.push_back(path);
      }
      if (!isInstanceRoot(child) && !child.has<Template>()) {
        self(child, scope);
      } else if (first) {
        self(child, path + ".");  // a nested instance's parts by way of its name
      }
    });
  };
  visit(instance, "");
  return paths;
}

std::unordered_set<flecs::entity_t> detail::nodesOf(flecs::entity root) {
  std::unordered_set<flecs::entity_t> nodes;
  const auto visit = [&](this const auto& self, flecs::entity entity) -> void {
    nodes.insert(entity.id());
    entity.children([&](flecs::entity child) { self(child); });
  };
  visit(root);
  return nodes;
}

namespace {

// The references of an instance's entity and of the template's `node` it was made from.
class References {
 public:
  References(flecs::entity entity, flecs::entity node) : entity_{entity}, node_{node} {
    const flecs::entity root = templateRootOf(node);
    const flecs::entity instance = instanceRoot(entity);
    if (root.is_valid() && instance.is_valid()) {
      nodes_ = nodesOf(root);
      map_ = mapInstance(instance, root, nodes_);
    }
  }
  [[nodiscard]] Targets current(flecs::entity component, std::string_view field) const {
    return currentTargets(entity_, component, field, map_, nodes_);
  }
  [[nodiscard]] Targets wanted(flecs::entity component, std::string_view field) const {
    return mappedTargets(node_.world(), targetsOf(node_, component, field), map_, nodes_);
  }

 private:
  flecs::entity entity_;
  flecs::entity node_;
  std::unordered_set<flecs::entity_t> nodes_;
  InstanceMap map_;
};

// The template entity's value of `field` as it reads in `entity`'s instance.
std::optional<std::string> templateValue(flecs::entity entity, flecs::entity node, flecs::entity component,
                                         std::string_view field) {
  std::optional<std::string> value = readField(node, component, field);
  if (value && value->find("\"plum.templates.") == std::string::npos && value->find("\"#") == std::string::npos) {
    return value;  // refers to no entity of the template
  }
  const flecs::entity instance = instanceRoot(entity);
  const flecs::entity root = templateRootOf(node);
  if (!value || !instance.is_valid() || !root.is_valid()) {
    return value;
  }
  const InstanceMap map = mapInstance(instance, root, nodesOf(root));
  return FieldMapper{root, map}(std::move(*value), node, component, field);
}

}  // namespace

bool isOverridden(flecs::entity entity, flecs::entity component, std::string_view field) {
  if (!entity.is_valid() || !entity.is_alive()) {
    return false;
  }
  if (hasOverride(entity, component.id(), field)) {
    return true;
  }
  const flecs::entity node = nodeOf(entity);
  if (!node.is_valid() || !node.has(component) || !entity.has(component)) {
    return false;
  }
  if (writtenByEngine(entity, component.id(), field)) {
    return false;
  }
  if (isReference(component, field)) {
    const References references{entity, node};
    return references.current(component, field) != references.wanted(component, field);
  }
  const std::optional<std::string> value = templateValue(entity, node, component, field);
  if (field == "size" && value == kNoSize && hasPixelSize(entity, component.id())) {
    return false;
  }
  return readField(entity, component, field) != value;
}

bool revertOverride(flecs::entity entity, flecs::entity component, std::string_view field) {
  if (!entity.is_valid() || !entity.is_alive()) {
    return false;
  }
  const flecs::entity node = nodeOf(entity);
  if (!node.is_valid()) {
    return false;
  }
  dropOverrides(entity, component.id(), field);
  if (!node.has(component)) {
    return true;
  }
  const flecs::world world = entity.world();
  if (!entity.has(component)) {
    const flecs::entity root = templateRootOf(node);
    const flecs::entity instance = instanceRoot(entity);
    if (!root.is_valid() || !instance.is_valid()) {
      return false;
    }
    const std::unordered_set<flecs::entity_t> nodes = nodesOf(root);
    copyValue(world, node, entity, component.id(), mapInstance(instance, root, nodes), nodes);
    return true;
  }
  if (isReference(component, field)) {
    setTargets(entity, component, field, References{entity, node}.wanted(component, field));
    templateChanged(entity);
  } else if (const std::optional<std::string> value = templateValue(entity, node, component, field)) {
    writeField(entity, component, field, *value);
  }
  return true;
}

namespace {

// An event handler, or a part a widget on `parent` makes itself: no part of a template's
// tree that an instance gets (see copySubtree).
bool isMadeAnew(flecs::entity parent, flecs::entity child) {
  if (child.has(flecs::Observer) || child.has(flecs::System)) {
    return true;
  }
  if (!child.has<WidgetPart>()) {
    return false;
  }
  bool managed = false;
  parent.each([&](flecs::id id) { managed = managed || (!id.is_pair() && id.entity().has<MakesParts>()); });
  return managed;
}

std::vector<flecs::entity> missingChildren(flecs::entity node, const InstanceMap& map) {
  std::vector<flecs::entity> missing;
  for (const flecs::entity child : childrenOf(node)) {
    if (!map.contains(child.id()) && !isMadeAnew(node, child)) {
      missing.push_back(child);
    }
  }
  return missing;
}

}  // namespace

std::vector<flecs::entity> removedParts(flecs::entity entity) {
  const flecs::entity node = entity.is_valid() && entity.is_alive() ? nodeOf(entity) : flecs::entity{};
  const flecs::entity instance = node.is_valid() ? instanceRoot(entity) : flecs::entity{};
  if (!instance.is_valid()) {
    return {};
  }
  const flecs::entity root = templateRootOf(node);
  return missingChildren(node, mapInstance(instance, root, nodesOf(root)));
}

flecs::entity restorePart(flecs::entity instance, flecs::entity node) {
  if (!instance.is_valid() || !instance.is_alive() || !node.is_valid() || !node.is_alive()) {
    return {};
  }
  const flecs::entity root = nodeOf(instance);
  if (!root.is_valid() || templateRootOf(node) != root || node == root) {
    return {};
  }
  const flecs::world world = instance.world();
  const std::unordered_set<flecs::entity_t> nodes = nodesOf(root);
  InstanceMap map = mapInstance(instance, root, nodes);
  const auto parent = map.find(node.parent().id());
  if (map.contains(node.id()) || parent == map.end()) {
    return {};
  }
  const flecs::entity into = parent->second;
  // The references that follow the template, although it may refer to what is missing.
  struct Reference {
    flecs::entity entity;
    flecs::entity component;
    std::string field;
    Targets targets;  // the template's
  };
  std::vector<Reference> following;
  for (const auto& [id, entity] : map) {
    const flecs::entity from = world.entity(id);
    from.each([&](flecs::id c) {
      if (c.is_pair() || componentRole(c.entity()) != ComponentRole::Editable || !entity.has(c.entity())) {
        return;
      }
      for (const FieldInfo& field : fieldsOf(c.entity())) {
        Targets targets = targetsOf(from, c.entity(), field.name);
        if (!targets.empty() && !hasOverride(entity, c.entity().id(), field.name) &&
            currentTargets(entity, c.entity(), field.name, map, nodes) == mappedTargets(world, targets, map, nodes)) {
          following.push_back(
              {.entity = entity, .component = c.entity(), .field = field.name, .targets = std::move(targets)});
        }
      }
    });
  }
  InstanceMap copies;
  const flecs::entity made =
      copyNode(node, into, [&](flecs::entity child) { return !map.contains(child.id()); }, copies, true);
  map.insert(copies.begin(), copies.end());
  pointIntoInstance(copies, map, nodes);
  std::vector<flecs::entity_t> order;
  std::vector<flecs::entity_t> before;
  for (const flecs::entity child : childrenOf(node.parent())) {
    order.push_back(child.id());
    if (child != node) {
      before.push_back(child.id());
    }
  }
  (void)reorder(into, order, before, map, {made.id()});
  // What refers to it in the template does here again.
  for (const Reference& reference : following) {
    if (Targets wanted = mappedTargets(world, reference.targets, map, nodes);
        wanted != targetsOf(reference.entity, reference.component, reference.field)) {
      setTargets(reference.entity, reference.component, reference.field, wanted);
    }
  }
  markLayoutDirty(instance);
  templateChanged(instance);
  detail::checkBehaviorsAround(instance);  // one may have waited for the part
  return made;
}

bool restorePlace(flecs::entity entity) {
  const flecs::entity instance = entity.is_valid() && entity.is_alive() ? detail::instanceHolding(entity) : flecs::entity{};
  if (!instance.is_valid()) {
    return false;
  }
  const flecs::entity node = nodeOf(entity);
  const flecs::entity root = nodeOf(instance);
  const InstanceMap map = mapInstance(instance, root, nodesOf(root));
  const auto parent = map.find(node.parent().id());
  if (parent == map.end() || isWithin(parent->second, entity)) {
    return false;
  }
  forgetPlace(entity);
  detail::putInto(entity, parent->second);
  std::vector<flecs::entity_t> order;
  std::vector<flecs::entity_t> before;
  for (const flecs::entity child : childrenOf(node.parent())) {
    order.push_back(child.id());
    if (child != node) {
      before.push_back(child.id());
    }
  }
  (void)reorder(parent->second, order, before, map, {entity.id()});
  markLayoutDirty(instance);
  templateChanged(instance);
  detail::checkBehaviorsAround(instance);
  return true;
}

namespace {
const detail::GivenByWidgets::Given* givenByWidget(flecs::entity entity, flecs::entity component) {
  const detail::GivenByWidgets* noted = entity.try_get<detail::GivenByWidgets>();
  const detail::GivenByWidgets::Given* given = noted != nullptr ? noted->find(component.id()) : nullptr;
  const bool gone = given != nullptr && given->by != 0 && !entity.has(given->by);
  return given != nullptr && !gone && (given->added || given->keepsAll) ? given : nullptr;
}
}  // namespace

std::vector<flecs::entity> detail::givenBy(flecs::entity entity, flecs::entity widget) {
  std::vector<flecs::entity> components;
  if (const GivenByWidgets* noted = entity.try_get<GivenByWidgets>()) {
    for (const GivenByWidgets::Given& given : noted->given) {
      if (given.by == widget.id() && entity.has(given.component) &&
          isAsGivenByWidget(entity, entity.world().entity(given.component))) {
        components.push_back(entity.world().entity(given.component));
      }
    }
  }
  return components;
}

std::optional<std::string> detail::valueGivenByWidget(flecs::entity entity, flecs::entity component) {
  const GivenByWidgets::Given* given = givenByWidget(entity, component);
  if (given == nullptr) {
    return std::nullopt;
  }
  return given->value != nullptr ? valueToJson(entity.world(), component, given->value.get()).value_or("") : "";
}

bool detail::isAsGivenByWidget(flecs::entity entity, flecs::entity component) {
  const GivenByWidgets::Given* given = givenByWidget(entity, component);
  if (given == nullptr) {
    return false;
  }
  if (given->keepsAll || given->value == nullptr) {
    return true;
  }
  const flecs::world world = entity.world();
  const auto* now = static_cast<const char*>(ecs_get_id(world, entity, component));
  bool same = true;
  eachMember(component, [&](const ecs_member_t& member) {
    const auto text = [&](const void* value) {
      return valueToJson(world, member.type, static_cast<const char*>(value) + member.offset);
    };
    same = same && (std::ranges::contains(given->keeps, std::string_view{member.name}) || text(now) == text(given->value.get()));
  });
  return same;
}

std::vector<TemplateChange> changesOf(flecs::entity instance) {
  std::vector<TemplateChange> changes;
  const flecs::entity root = instance.is_valid() && instance.is_alive() ? nodeOf(instance) : flecs::entity{};
  if (!root.is_valid()) {
    return changes;
  }
  const flecs::entity templ = templateRootOf(root);
  const flecs::entity whole = instanceRoot(instance);
  if (!templ.is_valid() || !whole.is_valid()) {
    return changes;
  }
  const InstanceMap map = mapInstance(whole, templ, nodesOf(templ));
  const auto authored = [](flecs::entity entity) {
    std::vector<flecs::entity> components;
    entity.each([&](flecs::id id) {
      if (!id.is_pair() && isTemplateData(id.entity()) && componentRole(id.entity()) != ComponentRole::Computed) {
        components.push_back(id.entity());
      }
    });
    std::ranges::sort(components, {}, [](flecs::entity c) { return c.id(); });
    return components;
  };
  using Kind = TemplateChange::Kind;
  std::unordered_set<flecs::entity_t> placed;
  for (const flecs::entity entity : placedParts(whole, templ)) {
    placed.insert(entity.id());
  }
  const auto fromTemplate = [&map](flecs::entity entity) {
    const InstanceOf* of = entity.try_get<InstanceOf>();
    const auto at = of != nullptr ? map.find(of->node) : map.end();
    return at != map.end() && at->second == entity;
  };
  const auto visit = [&](this const auto& self, flecs::entity entity) -> void {
    const flecs::entity node = nodeOf(entity);
    if (placed.contains(entity.id())) {
      changes.push_back({.kind = Kind::EntityMoved, .entity = entity});
    }
    for (const flecs::entity component : authored(entity)) {
      if (!node.has(component)) {
        if (!detail::isAsGivenByWidget(entity, component)) {
          changes.push_back({.kind = Kind::ComponentAdded, .entity = entity, .component = component});
        }
        continue;
      }
      if (componentRole(component) != ComponentRole::Editable) {
        continue;
      }
      for (const FieldInfo& field : fieldsOf(component)) {
        if (isOverridden(entity, component, field.name)) {
          changes.push_back({.kind = Kind::Field, .entity = entity, .component = component, .field = field.name});
        }
      }
    }
    for (const flecs::entity component : authored(node)) {
      if (!entity.has(component) && !keptByWidget(entity, component, "")) {
        changes.push_back({.kind = Kind::ComponentRemoved, .entity = entity, .component = component});
      }
    }
    for (const flecs::entity missing : missingChildren(node, map)) {
      changes.push_back({.kind = Kind::EntityRemoved, .entity = entity, .node = missing});
    }
    // What the instance moved into something it has of its own.
    const auto inside = [&](this const auto& look, flecs::entity added) -> void {
      for (const flecs::entity child : childrenOf(added)) {
        fromTemplate(child) ? self(child) : look(child);
      }
    };
    for (const flecs::entity child : childrenOf(entity)) {
      if (fromTemplate(child)) {
        self(child);
        continue;
      }
      if (!child.has<WidgetPart>() && !isMadeAnew(entity, child)) {
        changes.push_back({.kind = Kind::EntityAdded, .entity = child});
      }
      if (!placed.empty()) {
        inside(child);
      }
    }
  };
  visit(instance);
  return changes;
}

}  // namespace plum
