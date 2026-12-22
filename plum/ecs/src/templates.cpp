// SPDX-License-Identifier: MPL-2.0
// Templates: see templates.hpp. ALGORITHMS.md ("Template sync") describes the sync.
#include "plum/ecs/templates.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "behaviors_detail.hpp"
#include "clone_detail.hpp"
#include "entity_tree_walk.hpp"
#include "template_nodes.hpp"
#include "plum/core/profiling.hpp"
#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/reflection.hpp"
#include "template_types.hpp"

namespace plum {

namespace detail {

// What a template looked like when its instances were last brought up to date.
struct FieldSnapshot {
  std::string name;
  std::string json;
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

// Singleton: the snapshots and the templates marked changed.
struct TemplateRegistry {
  std::unordered_map<flecs::entity_t, TemplateSnapshot> snapshots;
  std::vector<flecs::entity_t> changed;
};

}  // namespace detail

namespace {

using detail::childrenOf;
using detail::ComponentSnapshot;
using detail::FieldSnapshot;
using detail::isInstanceRoot;
using detail::nodeOf;
using detail::NodeSnapshot;
using detail::TemplateRegistry;
using detail::TemplateSnapshot;

// The template root holding `entity`, or an invalid entity.
flecs::entity templateRootOf(flecs::entity entity) {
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

ComponentSnapshot snapshotComponent(flecs::entity node, flecs::entity component) {
  ComponentSnapshot snapshot{.id = component.id(), .described = false, .fields = {}};
  if (componentRole(component) != ComponentRole::Editable) {
    return snapshot;
  }
  for (const FieldInfo& field : fieldsOf(component)) {
    if (std::optional<std::string> json = readField(node, component, field.name)) {
      snapshot.fields.push_back({.name = field.name, .json = std::move(*json)});
    }
  }
  snapshot.described = !snapshot.fields.empty();
  return snapshot;
}

void snapshotNode(flecs::entity node, flecs::entity_t parent, TemplateSnapshot& out) {
  NodeSnapshot snapshot{.node = node.id(), .parent = parent, .name = node.name().c_str(), .children = {},
                        .components = {}};
  node.each([&](flecs::id id) {
    if (!id.is_pair() && isTemplateData(id.entity())) {
      snapshot.components.push_back(snapshotComponent(node, id.entity()));
    }
  });
  std::ranges::sort(snapshot.components, {}, &ComponentSnapshot::id);
  const std::vector<flecs::entity> children = childrenOf(node);
  for (const flecs::entity child : children) {
    snapshot.children.push_back(child.id());
  }
  out.nodes.push_back(std::move(snapshot));
  for (const flecs::entity child : children) {
    snapshotNode(child, node.id(), out);
  }
}

TemplateSnapshot snapshotOf(flecs::entity root) {
  TemplateSnapshot snapshot;
  snapshotNode(root, 0, snapshot);
  return snapshot;
}

TemplateRegistry& registry(flecs::world& world) { return world.ensure<TemplateRegistry>(); }

// The snapshot of `root`, taken now when there is none.
void ensureSnapshot(flecs::world& world, flecs::entity root) {
  TemplateRegistry& reg = registry(world);
  if (!reg.snapshots.contains(root.id())) {
    reg.snapshots.emplace(root.id(), snapshotOf(root));
  }
}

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

// The entities of one instance by the template entity each was made from.
using InstanceMap = std::unordered_map<flecs::entity_t, flecs::entity>;

InstanceMap mapInstance(flecs::entity instance, flecs::entity root,
                        const std::unordered_set<flecs::entity_t>& nodes) {
  InstanceMap map;
  map.emplace(root.id(), instance);
  const auto visit = [&](this const auto& self, flecs::entity entity) -> void {
    entity.children([&](flecs::entity child) {
      const InstanceOf* of = child.try_get<InstanceOf>();
      if (of != nullptr && of->node == root.id()) {
        return;  // another instance of the same template, inside this one
      }
      if (of != nullptr && nodes.contains(of->node) && !map.contains(of->node)) {
        map.emplace(of->node, child);
      }
      self(child);
    });
  };
  visit(instance);
  return map;
}

// The instances of `root`: entities made from it, in templates too, enabled ones.
std::vector<flecs::entity> allInstancesOf(flecs::world& world, flecs::entity root) {
  std::vector<flecs::entity> instances;
  world.query_builder<const InstanceOf>()
      .query_flags(EcsQueryMatchPrefab)
      .build()
      .each([&](flecs::entity entity, const InstanceOf& of) {
        if (of.node == root.id()) {
          instances.push_back(entity);
        }
      });
  return instances;
}

// JSON with the template's entity paths replaced by the instance's (entity references
// inside a template point into the same instance).
class PathMapper {
 public:
  PathMapper(flecs::entity root, const InstanceMap& map) : map_{&map} {
    prefix_ = "\"" + std::string{root.path(".", "").c_str()};
  }
  [[nodiscard]] std::string operator()(std::string json) {
    // Entities without a name (or below one) have the path "#id".
    if (json.find(prefix_) == std::string::npos && json.find("\"#") == std::string::npos) {
      return json;
    }
    if (paths_.empty()) {
      const flecs::world world = map_->begin()->second.world();
      for (const auto& [node, entity] : *map_) {
        paths_.emplace_back("\"" + std::string{world.entity(node).path(".", "").c_str()} + "\"",
                            "\"" + std::string{entity.path(".", "").c_str()} + "\"");
      }
      // Longer paths first, so a parent's path does not replace part of a child's.
      std::ranges::sort(paths_, std::ranges::greater{}, [](const auto& p) { return p.first.size(); });
    }
    for (const auto& [from, to] : paths_) {
      for (std::size_t at = json.find(from); at != std::string::npos; at = json.find(from, at + to.size())) {
        json.replace(at, from.size(), to);
      }
    }
    return json;
  }

 private:
  const InstanceMap* map_;
  std::string prefix_;
  std::vector<std::pair<std::string, std::string>> paths_;
};

// Whether layout writes the entity's position: it says nothing about the template.
bool laidOut(flecs::entity entity) {
  const flecs::entity parent = entity.parent();
  return !entity.has(flecs::Prefab) && parent.is_valid() && parent.id() != 0 && parent.has<LayoutContainer>() &&
         isLayoutItem(entity);
}
bool writtenByLayout(flecs::entity entity, flecs::entity_t component, std::string_view field) {
  return component == entity.world().component<Transform2D>().id() && field == "position" && laidOut(entity);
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

void dropOverrides(flecs::entity entity, flecs::entity_t component, std::string_view field = {}) {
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

void copyValue(flecs::world& world, flecs::entity from, flecs::entity to, flecs::entity_t id) {
  const ecs_type_info_t* info = ecs_get_type_info(world, id);
  if (info != nullptr && info->size > 0) {
    ecs_set_id(world, to, id, static_cast<std::size_t>(info->size), ecs_get_id(world, from, id));
  } else {
    ecs_add_id(world, to, id);
  }
}

// An instance copy of `node`'s subtree under `parent`: every copy gets InstanceOf and no
// overrides (those of a nested instance belong to the template it sits in). `include`
// picks children; `map` gets the copies.
flecs::entity copyNode(flecs::entity node, flecs::entity parent, const std::function<bool(flecs::entity)>& include,
                       InstanceMap& map, bool nameRoot) {
  std::vector<std::pair<flecs::entity, flecs::entity>> copies;
  detail::SubtreeCopy options{
      .nameRoot = nameRoot,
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

// Puts the instance's children made from the template's children of `node` in the
// template's order, in the places they hold among the instance's children (children the
// application added keep theirs).
bool reorder(flecs::entity parent, const std::vector<flecs::entity_t>& templateChildren, const InstanceMap& map) {
  std::vector<flecs::entity> children = childrenOf(parent);
  std::vector<std::size_t> slots;
  for (std::size_t i = 0; i < children.size(); ++i) {
    const InstanceOf* of = children[i].try_get<InstanceOf>();
    if (of != nullptr && std::ranges::contains(templateChildren, of->node)) {
      slots.push_back(i);
    }
  }
  std::vector<flecs::entity> wanted;
  for (const flecs::entity_t node : templateChildren) {
    const auto at = map.find(node);
    if (at != map.end() && at->second.is_alive() && at->second.parent() == parent) {
      wanted.push_back(at->second);
    }
  }
  if (wanted.size() != slots.size()) {
    return false;
  }
  bool changed = false;
  for (std::size_t i = 0; i < slots.size(); ++i) {
    changed = changed || children[slots[i]] != wanted[i];
    children[slots[i]] = wanted[i];
  }
  if (!changed) {
    return false;
  }
  if (!parent.has(flecs::OrderedChildren)) {
    parent.add(flecs::OrderedChildren);
  }
  std::vector<flecs::entity_t> order;
  order.reserve(children.size());
  for (const flecs::entity child : children) {
    order.push_back(child.id());
  }
  const flecs::world world = parent.world().get_world();
  ecs_set_child_order(world.c_ptr(), parent.id(), order.data(), static_cast<std::int32_t>(order.size()));
  return true;
}

const NodeSnapshot* findNode(const TemplateSnapshot& snapshot, flecs::entity_t node) {
  const auto at = std::ranges::find(snapshot.nodes, node, &NodeSnapshot::node);
  return at == snapshot.nodes.end() ? nullptr : &*at;
}

const ComponentSnapshot* findComponent(const NodeSnapshot& node, flecs::entity_t id) {
  const auto at = std::ranges::find(node.components, id, &ComponentSnapshot::id);
  return at == node.components.end() ? nullptr : &*at;
}

const FieldSnapshot* findField(const ComponentSnapshot& component, std::string_view name) {
  const auto at = std::ranges::find(component.fields, name, &FieldSnapshot::name);
  return at == component.fields.end() ? nullptr : &*at;
}

// The component changes of one template entity into its instance entity.
bool applyComponents(flecs::world& world, const NodeSnapshot& before, const NodeSnapshot& now, flecs::entity node,
                     flecs::entity entity, PathMapper& paths) {
  bool changed = false;
  for (const ComponentSnapshot& component : now.components) {
    const flecs::entity type = world.entity(component.id);
    const ComponentSnapshot* old = findComponent(before, component.id);
    if (old == nullptr) {
      if (!entity.has(type)) {
        copyValue(world, node, entity, component.id);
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
      if (oldField != nullptr && oldField->json == field.json) {
        continue;
      }
      if (hasOverride(entity, component.id, field.name) || writtenByLayout(entity, component.id, field.name)) {
        continue;
      }
      const std::optional<std::string> current = readField(entity, type, field.name);
      const std::string wanted = paths(field.json);
      if (!current || *current == wanted) {
        continue;
      }
      const bool filledIn = pixelSize && field.name == "size" && oldField != nullptr && oldField->json == kNoSize;
      if (filledIn || (oldField != nullptr && *current == paths(oldField->json))) {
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
  for (const ComponentSnapshot& old : before.components) {
    if (findComponent(now, old.id) == nullptr && entity.has(world.entity(old.id))) {
      entity.remove(world.entity(old.id));
      dropOverrides(entity, old.id);
      changed = true;
    }
  }
  return changed;
}

// Brings one instance from `before` to `now`.
bool applyToInstance(flecs::world& world, flecs::entity root, const TemplateSnapshot& before,
                     const TemplateSnapshot& now, flecs::entity instance) {
  std::unordered_set<flecs::entity_t> nodes;
  for (const NodeSnapshot& n : before.nodes) {
    nodes.insert(n.node);
  }
  for (const NodeSnapshot& n : now.nodes) {
    nodes.insert(n.node);
  }
  InstanceMap map = mapInstance(instance, root, nodes);
  bool changed = false;
  // Removed template entities: their copies go (with what the application put into them).
  for (const NodeSnapshot& old : before.nodes) {
    if (findNode(now, old.node) != nullptr) {
      continue;
    }
    const auto at = map.find(old.node);
    if (at != map.end() && at->second.is_alive() && at->second != instance) {
      at->second.destruct();
      changed = true;
    }
    map.erase(old.node);
  }
  // Added ones: copied with their new descendants (those that existed are moved below).
  for (const NodeSnapshot& added : now.nodes) {
    if (findNode(before, added.node) != nullptr || map.contains(added.node)) {
      continue;
    }
    const auto parent = map.find(added.parent);
    if (parent == map.end() || !parent->second.is_alive()) {
      continue;
    }
    copyNode(
        world.entity(added.node), parent->second,
        [&](flecs::entity child) { return findNode(before, child.id()) == nullptr; }, map, true);
    changed = true;
  }
  // Moved ones, renamed ones and component changes.
  PathMapper paths{root, map};
  for (const NodeSnapshot& n : now.nodes) {
    const NodeSnapshot* old = findNode(before, n.node);
    const auto at = map.find(n.node);
    if (old == nullptr || at == map.end() || !at->second.is_alive()) {
      continue;
    }
    const flecs::entity entity = at->second;
    if (old->parent != n.parent) {
      const auto parent = map.find(n.parent);
      if (parent != map.end() && parent->second.is_alive()) {
        entity.child_of(parent->second);
        changed = true;
      }
    }
    if (old->name != n.name && entity != instance && !n.name.empty() &&
        !entity.parent().lookup(n.name.c_str()).is_valid()) {
      entity.set_name(n.name.c_str());
      changed = true;
    }
    changed = applyComponents(world, *old, n, world.entity(n.node), entity, paths) || changed;
  }
  // Child order, where the template's changed.
  for (const NodeSnapshot& n : now.nodes) {
    const NodeSnapshot* old = findNode(before, n.node);
    const auto at = map.find(n.node);
    if ((old != nullptr && old->children == n.children) || at == map.end() || !at->second.is_alive()) {
      continue;
    }
    changed = reorder(at->second, n.children, map) || changed;
  }
  if (changed) {
    markLayoutDirty(instance);
    if (instance.has(flecs::Prefab)) {
      templateChanged(instance);  // an instance inside another template: that one changed
    }
  }
  return changed;
}

bool syncTemplate(flecs::world& world, flecs::entity root) {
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
  at->second = now;
  bool changed = false;
  for (const flecs::entity instance : allInstancesOf(world, root)) {
    changed = applyToInstance(world, root, before, now, instance) || changed;
  }
  return changed;
}

}  // namespace

void registerTemplateComponents(flecs::world& world) {
  world.component<Template>();
  world.component<InstanceOf>();
  world.component<Part>();
  world.component<OverriddenField>();
  world.component<TemplateOverrides>();
  world.component<TemplateSource>();
  world.component<TemplateRegistry>();
}

bool detail::templateUses(flecs::entity templ, flecs::entity target) {
  std::unordered_set<flecs::entity_t> seen;
  return templ == target || contains(templ, target, seen);
}

void detail::dropTemplate(flecs::entity templ) {
  flecs::world world = templ.world();
  TemplateRegistry& reg = registry(world);
  reg.snapshots.erase(templ.id());
  std::erase(reg.changed, templ.id());
  templ.destruct();
}

flecs::entity templateScope(flecs::world& world) {
  registerTemplateComponents(world);
  // Ordered: templatesOf() gives them in the order they were made.
  return world.entity("plum::templates").add(flecs::OrderedChildren);
}

flecs::entity detail::newTemplate(flecs::world& world, std::string_view name) {
  const flecs::entity scope = templateScope(world);
  const std::string text{name};
  if (text.empty() || scope.lookup(text.c_str()).is_valid()) {
    return {};
  }
  registerReflection(world);  // fields are compared and copied through it
  // Ordered: its children keep their order also without a Transform2D (see scene.hpp).
  return world.prefab().child_of(scope).set_name(text.c_str()).add<Template>().add(flecs::OrderedChildren);
}

flecs::entity findTemplate(flecs::world& world, std::string_view name) {
  const std::string text{name};
  const flecs::entity found = templateScope(world).lookup(text.c_str());
  return found.is_valid() && found.has<Template>() ? found : flecs::entity{};
}

std::vector<flecs::entity> templatesOf(flecs::world& world) {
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
  flecs::world world = templ.world();
  registerTemplateComponents(world);
  const flecs::entity outer = templateRootOf(parent);
  if (outer.is_valid()) {
    std::unordered_set<flecs::entity_t> seen;
    if (outer == templ || contains(templ, outer, seen)) {
      return {};  // the template would contain itself
    }
  }
  syncTemplates(world);  // instances made now start from the template as it is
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
    for (flecs::entity a = entity; a != source || sourceCounts; a = a.parent()) {
      const flecs::entity node = nodeAt(a, level);
      if (!node.is_valid()) {
        break;
      }
      if (node.has<Template>()) {
        return {nodeAt(entity, level), level};
      }
      if (a == source) {
        break;
      }
    }
  }
  return {};
}

using Copies = std::vector<std::pair<flecs::entity, flecs::entity>>;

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

}  // namespace

flecs::entity makeTemplateFrom(flecs::entity source, std::string_view name, bool makeInstance) {
  if (!source.is_valid() || !source.is_alive()) {
    return {};
  }
  flecs::world world = source.world();
  const flecs::entity scope = templateScope(world);
  const std::string text{name};
  if (text.empty() || scope.lookup(text.c_str()).is_valid()) {
    return {};
  }
  syncTemplates(world);  // what is copied is up to date
  Copies copies;
  detail::SubtreeCopy options{.prefab = true, .nameRoot = false, .includeChild = {}, .copied = [&](flecs::entity from, flecs::entity to) {
                                copies.emplace_back(from, to);
                              }};
  const flecs::entity made = detail::copySubtree(source, scope, options);
  settleCopies(copies, source, false);
  made.set_name(text.c_str()).add<Template>().add(flecs::OrderedChildren);
  if (makeInstance && !source.has<Template>()) {
    for (const auto& [from, to] : copies) {
      from.remove<TemplateOverrides>();
      from.set<InstanceOf>({to.id()});
    }
    templateChanged(source);  // inside a template: a nested instance now
    detail::checkAllBehaviors(world);
  }
  ensureSnapshot(world, made);
  return made;
}

flecs::entity copyIntoTemplate(flecs::entity source, flecs::entity parent) {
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
  bool cycle = false;
  const auto check = [&](this const auto& self, flecs::entity entity) -> void {
    const flecs::entity node = nestedNode(entity, source, true).first;
    const flecs::entity used = node.is_valid() ? templateRootOf(node) : flecs::entity{};
    cycle = cycle || (used.is_valid() && detail::templateUses(used, into));
    entity.children([&](flecs::entity child) { self(child); });
  };
  check(source);
  if (cycle) {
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
  Copies copies;
  detail::SubtreeCopy options{.prefab = false, .nameRoot = false, .includeChild = {}, .copied = [&](flecs::entity from, flecs::entity to) {
                                copies.emplace_back(from, to);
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
  if (!templ.is_valid() || !templ.is_alive() || !templ.has<Template>()) {
    return false;
  }
  flecs::world world = templ.world();
  const std::string text{name};
  if (text.empty() || templateScope(world).lookup(text.c_str()).is_valid()) {
    return false;
  }
  templ.set_name(text.c_str());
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
  flecs::world world = entity.world();
  std::vector<flecs::entity_t>& changed = registry(world).changed;
  if (!std::ranges::contains(changed, root.id())) {
    changed.push_back(root.id());
  }
}

bool syncTemplates(flecs::world& world) {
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
    for (const flecs::entity_t id : pending) {
      const flecs::entity root = world.entity(id);
      if (!root.is_alive()) {
        world.get_mut<TemplateRegistry>().snapshots.erase(id);
        continue;
      }
      changed = syncTemplate(world, root) || changed;
    }
  }
  if (changed) {
    detail::checkAllBehaviors(world);  // instances may have got or lost parts
  }
  return changed;
}

bool isTemplateEntity(flecs::entity entity) {
  return entity.is_valid() && entity.is_alive() && templateRootOf(entity).is_valid();
}

flecs::entity templateOf(flecs::entity entity) {
  const flecs::entity node = entity.is_valid() && entity.is_alive() ? nodeOf(entity) : flecs::entity{};
  return node.is_valid() ? templateRootOf(node) : flecs::entity{};
}

flecs::entity instanceRoot(flecs::entity entity) {
  for (flecs::entity e = entity; e.is_valid() && e.id() != 0 && e.is_alive(); e = e.parent()) {
    const flecs::entity node = nodeOf(e);
    if (!node.is_valid()) {
      return {};
    }
    if (node.has<Template>()) {
      return e;
    }
  }
  return {};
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

namespace {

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
  std::unordered_set<flecs::entity_t> nodes;
  for (const NodeSnapshot& n : snapshotOf(root).nodes) {
    nodes.insert(n.node);
  }
  const InstanceMap map = mapInstance(instance, root, nodes);
  PathMapper paths{root, map};
  return paths(std::move(*value));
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
  if (writtenByLayout(entity, component.id(), field)) {
    return false;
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
  flecs::world world = entity.world();
  if (!entity.has(component)) {
    copyValue(world, node, entity, component.id());
    return true;
  }
  if (const std::optional<std::string> value = templateValue(entity, node, component, field)) {
    writeField(entity, component, field, *value);
  }
  return true;
}

}  // namespace plum
