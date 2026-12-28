// SPDX-License-Identifier: MPL-2.0
// The Inspector's structure editing; see tree_edit.hpp.
#include "tree_edit.hpp"
#include "counted_step.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "plum/ecs/clone.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/template_groups.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "entity_tree.hpp"
#include "entity_tree_walk.hpp"
#include "template_apply.hpp"
#include "template_nodes.hpp"
#include "template_places.hpp"
#include "value_json.hpp"
#include "template_versions.hpp"

namespace plum::dev {

namespace {

// Deleted entities wait here (with their subtrees) for an undo: outside every window, so
// nothing draws or lays them out. Each in a holder of its own: names are unique among
// siblings, and two deleted entities can have the same.
flecs::entity holder(const flecs::world& world) {
  const flecs::entity found = world.lookup("plum-dev-deleted");
  return world.entity().child_of(found.is_valid() ? found : world.entity("plum-dev-deleted"));
}

using detail::childrenOf;

int indexIn(flecs::entity parent, flecs::entity entity) {
  const std::vector<flecs::entity> children = childrenOf(parent);
  const auto at = std::ranges::find(children, entity);
  return at == children.end() ? -1 : static_cast<int>(at - children.begin());
}

// `name`, or with the first number that is not taken: "Card2".
template <typename Taken>
std::string freeName(const std::string& name, const Taken& taken) {
  std::string free = name;
  for (int number = 2; taken(free); ++number) {
    free = name + std::to_string(number);
  }
  return free;
}

// Puts `entity` under `parent` at `index` among its children (the end when past it).
void placeAt(flecs::entity entity, flecs::entity parent, int index) {
  if (entity.parent() != parent) {
    const std::string name = entity.name().c_str();
    if (!name.empty() && parent.lookup(name.c_str()).is_valid()) {
      entity.set_name(freeName(name, [&](const std::string& n) { return parent.lookup(n.c_str()).is_valid(); }).c_str());
    }
    entity.child_of(parent);
  }
  if (!parent.has(flecs::OrderedChildren)) {
    parent.add(flecs::OrderedChildren);  // takes the order it has now
  }
  std::vector<flecs::entity_t> order;
  for (const flecs::entity child : childrenOf(parent)) {
    if (child != entity) {
      order.push_back(child.id());
    }
  }
  const auto at = std::min(static_cast<std::size_t>(std::max(index, 0)), order.size());
  order.insert(order.begin() + static_cast<std::ptrdiff_t>(at), entity.id());
  const flecs::world world = parent.world().get_world();
  ecs_set_child_order(world.c_ptr(), parent.id(), order.data(), static_cast<std::int32_t>(order.size()));
  markLayoutDirty(parent);
}

bool isRoot(flecs::entity entity) {
  return entity.parent().id() == 0 || entity.has<NativeWindow>() || entity.has<Template>();
}

bool insideDeleted(flecs::entity entity) {
  for (flecs::entity e = entity; e.id() != 0; e = e.parent()) {
    if (e.name() == "plum-dev-deleted" && e.parent().id() == 0) {
      return true;
    }
  }
  return false;
}

// An entity in the scene or set aside (deleted): undo and redo move it between the two.
// Entities of the subtree that were not disabled before are disabled while it is set aside.
class Presence final : public UndoCommand {
 public:
  Presence(flecs::entity entity, flecs::entity parent, int index, bool added)
      : entity_(entity), parent_(parent), index_(index), added_(added) {}
  void undo() override { added_ ? setAside() : bringBack(); }
  void redo() override { added_ ? bringBack() : setAside(); }

  void setAside() {
    if (!entity_.is_alive() || !parent_.is_alive()) {
      return;
    }
    disabled_.clear();
    const std::function<void(flecs::entity)> disable = [&](flecs::entity e) {
      if (!e.has(flecs::Disabled)) {
        e.add(flecs::Disabled);
        disabled_.push_back(e);
      }
      e.children(disable);
    };
    disable(entity_);
    template_ = entity_.has<Template>();
    if (template_) {
      entity_.remove<Template>();  // its instances are plain entities, and its name is free
    }
    holder_ = holder(entity_.world());
    placeAt(entity_, holder_, 0);
    markLayoutDirty(parent_);
    templateChanged(parent_);
    lookAtGroups();
  }
  void bringBack() {
    if (!entity_.is_alive() || !parent_.is_alive()) {
      return;
    }
    placeAt(entity_, parent_, index_);
    for (const flecs::entity e : disabled_) {
      if (e.is_alive()) {
        e.remove(flecs::Disabled);
      }
    }
    disabled_.clear();
    if (template_) {
      entity_.add<Template>();
    }
    if (holder_.is_alive()) {
      holder_.destruct();
    }
    markLayoutDirty(entity_);
    templateChanged(parent_);
    lookAtGroups();
  }

 private:
  void lookAtGroups() const {
    if (entity_.has<TemplateGroup>()) {
      detail::instancesInTemplatesChanged(entity_.world());
    }
  }
  flecs::entity entity_;
  flecs::entity parent_;
  int index_;
  bool added_;
  std::vector<flecs::entity> disabled_;
  flecs::entity holder_;
  bool template_{false};
};

// An entity moved from one place (parent, index) to another. For one that an instance has from its
// template: whether the place is recorded as the instance's own.
class Move final : public UndoCommand {
 public:
  struct Place {
    flecs::entity parent;
    int index;
  };
  Move(flecs::entity entity, Place from, Place to)
      : entity_(entity), from_(from), to_(to), owned_(detail::ownsPlace(entity)) {}
  /// Back to where the template has it, which was done already.
  Move(flecs::entity entity, Place from, bool owned)
      : entity_(entity), from_(from), to_{.parent = entity.parent(), .index = indexIn(entity.parent(), entity)}, owned_(owned) {}
  void undo() override {
    go(from_, to_);
    if (entity_.is_alive()) {
      owned_ ? detail::recordPlace(entity_) : detail::forgetPlace(entity_);
    }
  }
  void redo() override {
    go(to_, from_);
    if (entity_.is_alive()) {
      detail::notePlace(entity_);
    }
  }

 private:
  void go(Place there, Place left) {
    if (!entity_.is_alive() || !there.parent.is_alive()) {
      return;
    }
    placeAt(entity_, there.parent, there.index);
    if (left.parent.is_alive()) {
      markLayoutDirty(left.parent);
      templateChanged(left.parent);
    }
    markLayoutDirty(entity_);
    templateChanged(there.parent);
  }

  flecs::entity entity_;
  Place from_;
  Place to_;
  bool owned_;  // before
};

// A component's value before and after a change (nullopt: the entity had none). The values
// themselves, not their JSON: with the shares of images and fonts given without a path.
template <typename C>
class ValueChange final : public UndoCommand {
 public:
  ValueChange(flecs::entity entity, std::optional<C> before, std::optional<C> after)
      : entity_(entity), before_(std::move(before)), after_(std::move(after)) {}
  void undo() override { put(before_); }
  void redo() override { put(after_); }

 private:
  void put(const std::optional<C>& value) {
    if (!entity_.is_alive()) {
      return;
    }
    if (value) {
      entity_.set<C>(*value);
    } else {
      entity_.remove<C>();
    }
    markLayoutDirty(entity_);
    templateChanged(entity_);
  }
  flecs::entity entity_;
  std::optional<C> before_;
  std::optional<C> after_;
};

// What the entities of a subtree are instances of, before and after Make template, and their
// names there.
class Origins final : public UndoCommand {
 public:
  struct Origin {
    flecs::entity entity;
    std::optional<InstanceOf> of;
    std::optional<TemplateOverrides> overrides;
    std::optional<Part> part;
  };
  static std::vector<Origin> in(flecs::entity entity) {
    std::vector<Origin> found;
    const std::function<void(flecs::entity)> visit = [&](flecs::entity e) {
      const InstanceOf* of = e.try_get<InstanceOf>();
      const TemplateOverrides* overrides = e.try_get<TemplateOverrides>();
      const Part* part = e.try_get<Part>();
      found.push_back({.entity = e, .of = of != nullptr ? std::optional{*of} : std::nullopt, .overrides = overrides != nullptr ? std::optional{*overrides} : std::nullopt, .part = part != nullptr ? std::optional{*part} : std::nullopt});
      e.children(visit);
    };
    visit(entity);
    return found;
  }
  Origins(std::vector<Origin> before, std::vector<Origin> after)
      : before_(std::move(before)), after_(std::move(after)) {}
  void undo() override { put(before_); }
  void redo() override { put(after_); }

 private:
  void put(const std::vector<Origin>& origins) {
    for (const Origin& origin : origins) {
      if (!origin.entity.is_alive()) {
        continue;
      }
      origin.of ? origin.entity.set<InstanceOf>(*origin.of) : origin.entity.remove<InstanceOf>();
      origin.overrides ? origin.entity.set<TemplateOverrides>(*origin.overrides)
                       : origin.entity.remove<TemplateOverrides>();
      if (const Part* now = origin.entity.try_get<Part>(); now != nullptr && origin.part && now->name != origin.part->name) {
        origin.entity.set<Part>(*origin.part);
      }
    }
    if (!origins.empty()) {
      templateChanged(origins.front().entity);
    }
  }
  std::vector<Origin> before_;
  std::vector<Origin> after_;
};

bool hasData(flecs::entity component) {
  const flecs::Component* info = component.try_get<flecs::Component>();
  return info != nullptr && info->size > 0;
}

void putComponent(flecs::entity entity, flecs::entity component, const std::optional<std::string>& value) {
  if (!entity.is_alive() || entity.has(component)) {
    return;
  }
  entity.add(component);
  if (value && !value->empty()) {
    (void)writeField(entity, component, "", *value);  // also counts as modified, lays out
    return;
  }
  if (hasData(component)) {
    entity.modified(component);
  }
  markLayoutDirty(entity);
  templateChanged(entity);
}

void takeComponent(flecs::entity entity, flecs::entity component) {
  if (!entity.is_alive() || !entity.has(component)) {
    return;
  }
  entity.remove(component);
  markLayoutDirty(entity);
  templateChanged(entity);
}

// A component added to (or removed from) an entity, with its value.
class ComponentPresence final : public UndoCommand {
 public:
  ComponentPresence(flecs::entity entity, flecs::entity component, bool added, std::optional<std::string> value)
      : entity_(entity), component_(component), added_(added), value_(std::move(value)) {}
  void undo() override { added_ ? takeComponent(entity_, component_) : putComponent(entity_, component_, value_); }
  void redo() override { added_ ? putComponent(entity_, component_, value_) : takeComponent(entity_, component_); }

 private:
  flecs::entity entity_;
  flecs::entity component_;
  bool added_;
  std::optional<std::string> value_;
};

// A component an instance had removed, there again with its template's value.
class RestoredComponent final : public UndoCommand {
 public:
  RestoredComponent(flecs::entity entity, flecs::entity component) : entity_(entity), component_(component) {}
  void undo() override { takeComponent(entity_, component_); }
  void redo() override {
    if (entity_.is_alive() && !entity_.has(component_) && revertOverride(entity_, component_, "")) {
      markLayoutDirty(entity_);
      templateChanged(entity_);
    }
  }

 private:
  flecs::entity entity_;
  flecs::entity component_;
};

class Rename final : public UndoCommand {
 public:
  Rename(flecs::entity templ, std::string before, std::string after)
      : template_(templ), before_(std::move(before)), after_(std::move(after)) {}
  void undo() override { go(before_); }
  void redo() override { go(after_); }

 private:
  void go(const std::string& name) {
    if (template_.is_alive()) {
      (void)renameTemplate(template_, name);
    }
  }
  flecs::entity template_;
  std::string before_;
  std::string after_;
};

class GroupRename final : public UndoCommand {
 public:
  GroupRename(flecs::entity group, std::string before, std::string after)
      : group_(group), before_(std::move(before)), after_(std::move(after)) {}
  void undo() override { (void)renameTemplateGroup(group_, before_); }
  void redo() override { (void)renameTemplateGroup(group_, after_); }

 private:
  flecs::entity group_;
  std::string before_;
  std::string after_;
};

class VersionGroups final : public UndoCommand {
 public:
  VersionGroups(flecs::entity version, std::vector<flecs::entity> before, std::vector<flecs::entity> after)
      : version_(version), before_(std::move(before)), after_(std::move(after)) {}
  void undo() override { (void)setGroupsOfTemplate(version_, before_); }
  void redo() override { (void)setGroupsOfTemplate(version_, after_); }

 private:
  flecs::entity version_;
  std::vector<flecs::entity> before_;
  std::vector<flecs::entity> after_;
};

// What a group is set to. Consecutive changes of its priority merge.
class GroupChange final : public UndoCommand {
 public:
  GroupChange(flecs::entity group, TemplateGroup before, TemplateGroup after)
      : group_(group), before_(before), after_(after) {}
  void undo() override { put(before_); }
  void redo() override { put(after_); }
  bool absorb(UndoCommand& next) override {
    const auto* same = dynamic_cast<GroupChange*>(&next);
    if (same == nullptr || same->group_ != group_ || same->before_.enabled != same->after_.enabled ||
        before_.enabled != after_.enabled) {
      return false;
    }
    after_ = same->after_;
    return true;
  }

 private:
  void put(const TemplateGroup& to) const {
    enableTemplateGroup(group_, to.enabled);
    setTemplateGroupPriority(group_, to.priority);
  }
  flecs::entity group_;
  TemplateGroup before_;
  TemplateGroup after_;
};

// An instance's field given back to the template.
class Revert final : public UndoCommand {
 public:
  Revert(flecs::entity entity, flecs::entity component, std::string field)
      : entity_(entity), component_(component), field_(std::move(field)),
        value_(readField(entity, component, field_)) {
    if (const TemplateOverrides* overrides = entity.try_get<TemplateOverrides>()) {
      overrides_ = *overrides;
    }
  }
  void undo() override {
    if (!entity_.is_alive() || !entity_.has(component_) || !value_) {
      return;
    }
    (void)writeField(entity_, component_, field_, *value_);
    if (overrides_) {
      entity_.set<TemplateOverrides>(*overrides_);
    }
  }
  void redo() override {
    (void)revertOverride(entity_, component_, field_);
  }

 private:
  flecs::entity entity_;
  flecs::entity component_;
  std::string field_;
  std::optional<std::string> value_;
  std::optional<TemplateOverrides> overrides_;
};

// A value or a component an instance gave to its template, or took from it, by being without.
class AppliedValue final : public UndoCommand {
 public:
  explicit AppliedValue(const TemplateChange& change)
      : change_(change), instance_(detail::changedInstance(change)), node_(change.entity.world().entity(change.entity.get<InstanceOf>().node)) {
    if (const std::optional<detail::ValueLocation> value = detail::valueOf(node_, change.component, change.field)) {
      before_ = std::make_unique<detail::ScratchValue>(node_.world(), *value);
    }
    if (const TemplateOverrides* overrides = change.entity.try_get<TemplateOverrides>()) {
      overrides_ = *overrides;
    }
  }
  void undo() override {
    if (!change_.entity.is_alive() || !instance_.is_alive() || !node_.is_alive()) {
      return;
    }
    const flecs::world world = node_.world();
    syncTemplates(world);
    if (overrides_) {
      change_.entity.set<TemplateOverrides>(*overrides_);
    }
    if (change_.kind == TemplateChange::Kind::ComponentAdded) {
      node_.remove(change_.component);
    } else if (before_ == nullptr) {
      node_.add(change_.component);  // a tag
    } else if (const auto value = detail::valueOf(node_, change_.component, change_.field)) {
      before_->copyTo(value->pointer);
      node_.modified(change_.component);
    } else {
      ecs_set_id(world, node_, change_.component,
                 static_cast<std::size_t>(ecs_get_type_info(world, change_.component)->size), before_->get());
    }
    templateChanged(node_);
    detail::syncTemplatesExcept(world, instance_);  // which keeps what it did differently
  }
  void redo() override { (void)applyChange(change_); }

 private:
  TemplateChange change_;
  flecs::entity instance_;
  flecs::entity node_;
  std::unique_ptr<detail::ScratchValue> before_;  // the template's
  std::optional<TemplateOverrides> overrides_;
};

// An entity a template got from an instance (`origins`: the instance's becomes one made from
// it), or lost because the instance is without it.
class AppliedEntity final : public UndoCommand {
 public:
  AppliedEntity(flecs::entity instance, std::unique_ptr<Presence> presence, std::unique_ptr<Origins> origins)
      : instance_(instance), presence_(std::move(presence)), origins_(std::move(origins)) {}
  void undo() override {
    apart([this] {
      if (origins_) {
        origins_->undo();
      }
      presence_->undo();
    });
  }
  void redo() override {
    apart([this] {
      presence_->redo();
      if (origins_) {
        origins_->redo();
      }
    });
  }

 private:
  // Every other instance follows; this one is like that already, or stays as it is.
  template <typename Change>
  void apart(const Change& change) {
    if (!instance_.is_alive()) {
      return;
    }
    const flecs::world world = instance_.world();
    syncTemplates(world);
    change();
    detail::syncTemplatesExcept(world, instance_);
  }
  flecs::entity instance_;
  std::unique_ptr<Presence> presence_;
  std::unique_ptr<Origins> origins_;  // none: the instance is without the entity
};

// The place an instance gave an entity of its template, given to the template's.
class AppliedMove final : public UndoCommand {
 public:
  explicit AppliedMove(const TemplateChange& change)
      : change_(change), instance_(detail::changedInstance(change)), node_(detail::nodeOf(change.entity)), from_(node_.parent()) {
    index_ = indexIn(from_, node_);
    nodeOwned_ = detail::ownsPlace(node_);
    owned_ = detail::ownsPlace(change.entity);
  }
  void undo() override {
    if (!change_.entity.is_alive() || !instance_.is_alive() || !node_.is_alive() || !from_.is_alive()) {
      return;
    }
    const flecs::world world = node_.world();
    syncTemplates(world);
    templateChanged(node_);
    placeAt(node_, from_, index_);
    if (!nodeOwned_) {
      detail::forgetPlace(node_);
    }
    if (owned_) {
      detail::recordPlace(change_.entity);
    }
    detail::syncTemplatesExcept(world, instance_);
  }
  void redo() override { (void)applyChange(change_); }

 private:
  TemplateChange change_;
  flecs::entity instance_;
  flecs::entity node_;
  flecs::entity from_;  // the template's
  int index_{0};
  bool nodeOwned_{false};
  bool owned_{false};
};

// An entity without a name can be a tag too: its index then.
std::string componentName(flecs::entity component) {
  const std::string name = component.name().c_str();
  return name.empty() ? "#" + std::to_string(static_cast<std::uint32_t>(component.id())) : name;
}

// Whether putting `entity` into `templ` would put the template into itself.
bool wouldNest(flecs::entity entity, flecs::entity templ) {
  bool found = usesTemplate(templateOf(entity), templ);
  entity.children([&](flecs::entity child) { found = found || wouldNest(child, templ); });
  return found;
}

// A name for the template made from `entity`: its name, its part name or what it is, in the
// letters a template file's name and a path can have, starting with a capital.
std::string templateNameFor(flecs::entity entity) {
  const Part* part = entity.try_get<Part>();
  const std::string from = entity.name().length() == 0 && part != nullptr && !part->name.empty()
                               ? part->name
                               : entityShortLabel(entity);
  std::string name;
  bool capital = true;
  for (const char c : from) {
    const auto u = static_cast<unsigned char>(c);
    if (std::isalnum(u) == 0 || (name.empty() && std::isdigit(u) != 0)) {
      capital = true;
      continue;
    }
    name += capital ? static_cast<char>(std::toupper(u)) : c;
    capital = false;
  }
  return name.empty() ? "Template" : name;
}

// A part name for an entity without one: the first words of its text, else what it is;
// "deleteFile", "scrollContainer".
std::string partNameFor(flecs::entity entity) {
  const Button* button = entity.try_get<Button>();
  const flecs::entity label = button != nullptr && button->label.is_alive() ? button->label : entity;
  const TextVisual* visual = label.try_get<TextVisual>();
  const auto wordsOf = [](std::string_view text) {
    constexpr std::size_t kLongest = 24;
    std::string name;
    bool capital = false;
    for (const char c : text) {
      const auto u = static_cast<unsigned char>(c);
      if (u >= 0x80) {
        return std::string{};  // half of a word says nothing
      }
      if (std::isalnum(u) == 0 || (name.empty() && std::isdigit(u) != 0)) {
        if (name.size() >= kLongest) {
          break;
        }
        capital = !name.empty();
        continue;
      }
      name += static_cast<char>(capital ? std::toupper(u) : name.empty() ? std::tolower(u)
                                                                         : u);
      capital = false;
    }
    return name.size() > 2 * kLongest ? std::string{} : name;  // no words
  };
  std::string name = visual != nullptr ? wordsOf(visual->text) : std::string{};
  if (name.empty()) {
    name = wordsOf(entityShortLabel(entity));
  }
  return name.empty() ? "part" : name;
}

// Letters, digits and _: what a path and a file's name can hold.
bool isPlainName(const std::string& name) {
  return !name.empty() && std::ranges::all_of(name, [](char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
  }) && std::isdigit(static_cast<unsigned char>(name.front())) == 0;
}

std::string freeTemplateName(const flecs::world& world, const std::string& name) {
  const flecs::entity scope = templateScope(world);
  return freeName(name, [&](const std::string& n) { return scope.lookup(n.c_str()).is_valid(); });
}

}  // namespace

flecs::entity templateHolding(flecs::entity entity) {
  for (flecs::entity e = entity; e.is_valid() && e.id() != 0 && e.is_alive(); e = e.parent()) {
    if (e.has<Template>()) {
      return e;
    }
  }
  return {};
}

bool isPreview(flecs::entity entity) {
  for (flecs::entity e = entity; e.is_valid() && e.id() != 0; e = e.parent()) {
    if (e.parent().id() == 0) {
      return e.name() == kPreviewName;
    }
  }
  return false;
}

std::vector<flecs::entity> applicationInstances(flecs::entity templ) {
  std::vector<flecs::entity> found = instancesOf(templ);
  std::erase_if(found, isPreview);
  return found;
}

bool isInherited(flecs::entity entity) {
  const InstanceOf* of = entity.is_valid() && entity.is_alive() ? entity.try_get<InstanceOf>() : nullptr;
  if (of == nullptr || !templateHolding(entity).is_valid()) {
    return false;
  }
  const flecs::entity node = entity.world().entity(of->node);
  return node.is_alive() && !node.has<Template>();
}

std::string leavingProblem(flecs::entity entity, flecs::entity target, TreeDropPlace place) {
  const flecs::entity holding = isInherited(entity) ? detail::instanceHolding(entity) : flecs::entity{};
  if (!holding.is_valid() || !target.is_valid() || !target.is_alive() ||
      detail::canHoldPartsOf(place == TreeDropPlace::Inside ? target : target.parent(), holding)) {
    return {};
  }
  const std::string whole = holding.has<Template>() ? std::string{holding.name().c_str()}
                                                    : "this instance of " + std::string{templateOf(entity).name().c_str()};
  return "It is a part of " + whole + " and stays inside of it. Leave it out here (Delete) and add another.";
}

bool isAddition(flecs::entity entity) {
  if (!entity.is_valid() || !entity.is_alive() || entity.has<Template>() || isInherited(entity) ||
      !templateHolding(entity).is_valid()) {
    return false;
  }
  return templateOf(entity.parent()).is_valid();
}

bool isSetAside(flecs::entity entity) { return entity.is_valid() && entity.is_alive() && insideDeleted(entity); }

namespace {
// The menu's rows: index in the menu -> command (separators are -1).
constexpr std::array<int, 19> kMenuRows{static_cast<int>(TreeMenu::AddChild),
                                        static_cast<int>(TreeMenu::AddInstance), -1,
                                        static_cast<int>(TreeMenu::Duplicate), static_cast<int>(TreeMenu::Copy),
                                        static_cast<int>(TreeMenu::Cut), static_cast<int>(TreeMenu::Paste), -1,
                                        static_cast<int>(TreeMenu::MoveUp), static_cast<int>(TreeMenu::MoveDown), -1,
                                        static_cast<int>(TreeMenu::MakeTemplate),
                                        static_cast<int>(TreeMenu::MakeVariant),
                                        static_cast<int>(TreeMenu::EditTemplate), -1,
                                        static_cast<int>(TreeMenu::PinDetails), static_cast<int>(TreeMenu::PinRender), -1,
                                        static_cast<int>(TreeMenu::Delete)};

struct NewKind {
  const char* label;
  NewEntity kind;
};
constexpr std::array kNewKinds{NewKind{"Empty", NewEntity::Empty}, NewKind{"Box", NewEntity::Box},
                               NewKind{"Text", NewEntity::Text}, NewKind{"Row", NewEntity::Row},
                               NewKind{"Column", NewEntity::Column}, NewKind{"Button", NewEntity::Button}};
constexpr std::array kControls{
    NewKind{"Checkbox", NewEntity::Checkbox}, NewKind{"Switch", NewEntity::Switch},
    NewKind{"Radio buttons", NewEntity::RadioButtons}, NewKind{"Slider", NewEntity::Slider},
    NewKind{"Number field", NewEntity::NumberField}, NewKind{"Text field", NewEntity::TextField},
    NewKind{"Dropdown", NewEntity::Dropdown}, NewKind{"Color picker", NewEntity::ColorPicker},
    NewKind{"Progress bar", NewEntity::ProgressBar}};
constexpr std::array kContainers{NewKind{"Scroll area", NewEntity::ScrollArea}, NewKind{"Tabs", NewEntity::Tabs},
                                 NewKind{"Split pane", NewEntity::SplitPane}};
// The submenus of "Add child", after kNewKinds.
struct NewGroup {
  const char* label;
  std::span<const NewKind> kinds;
};
constexpr std::array kNewGroups{NewGroup{"Controls", kControls}, NewGroup{"Containers", kContainers}};

std::vector<MenuItem> newItems(std::span<const NewKind> kinds, bool enabled) {
  std::vector<MenuItem> items;
  for (const NewKind& kind : kinds) {
    items.push_back({.label = kind.label, .enabled = enabled});
  }
  return items;
}

// The kind at `path`, the part of a chosen item's path inside "Add child".
std::optional<NewEntity> newKindAt(std::span<const int> path) {
  std::span<const NewKind> kinds = kNewKinds;
  if (path.size() == 2) {
    const std::size_t group = static_cast<std::size_t>(path[0]) - kNewKinds.size();
    if (path[0] < 0 || group >= kNewGroups.size()) {
      return std::nullopt;
    }
    kinds = kNewGroups.at(group).kinds;
  } else if (path.size() != 1) {
    return std::nullopt;
  }
  const int at = path.back();
  return at >= 0 && at < static_cast<int>(kinds.size()) ? std::optional{kinds[static_cast<std::size_t>(at)].kind}
                                                        : std::nullopt;
}

// A page of new tabs, or a pane of a new split: a column with a text, so that it can be seen.
flecs::entity makePage(flecs::entity parent, const char* text) {
  const flecs::entity page = spawn(parent, LayoutContainer{.padding = glm::vec4{8.0F}, .gap = 6.0F});
  makeLabel(page, text);
  return page;
}

// A widget with values that show what it is. On a template's entity no widget runs: it gets
// what the program sets, and its instances make the parts.
flecs::entity makeControl(flecs::entity parent, NewEntity kind) {
  constexpr float kWidth = 160.0F;
  const LayoutItem fitted{};  // said, or outside a layout it would fill the window
  flecs::entity made;
  switch (kind) {
    case NewEntity::Checkbox:
      return spawn(parent, Checkbox{.label = "Checkbox"}, fitted);
    case NewEntity::Switch:
      return spawn(parent, ToggleSwitch{.label = "Switch"}, fitted);
    case NewEntity::RadioButtons:
      return spawn(parent, RadioGroup{.options = {"Option 1", "Option 2"}, .selected = 0}, fitted);
    case NewEntity::NumberField:
      return spawn(parent, NumberField{}, fitted);
    case NewEntity::Dropdown:
      return spawn(parent, Dropdown{.options = {"Option 1", "Option 2"}, .selected = 0}, fitted);
    case NewEntity::ColorPicker:
      return spawn(parent, ColorPicker{}, fitted);
    case NewEntity::ScrollArea:
      return spawn(parent, LayoutContainer{.padding = glm::vec4{8.0F}, .gap = 6.0F},
                   LayoutItem{SizeRule::fixed(200.0F), SizeRule::fixed(120.0F)}, ScrollContainer{});
    case NewEntity::Tabs:
      made = spawn(parent, Tabs{.labels = {"Tab 1", "Tab 2"}}, fitted);
      makePage(made, "Page 1");
      makePage(made, "Page 2");
      return made;
    case NewEntity::SplitPane:
      made = spawn(parent, SplitPane{}, LayoutItem{SizeRule::fixed(240.0F), SizeRule::fixed(120.0F)});
      makePage(made, "Pane 1");
      makePage(made, "Pane 2");
      return made;
    case NewEntity::Slider:
      made = spawn(parent, Slider{}, LayoutItem{SizeRule::fixed(kWidth), SizeRule::fixed(6.0F)});
      break;
    case NewEntity::TextField:
      made = spawn(parent, TextField{.placeholder = "Text"}, LayoutItem{SizeRule::fixed(kWidth), SizeRule::fit()});
      break;
    case NewEntity::ProgressBar:
      made = spawn(parent, ProgressBar{.value = 0.5F}, LayoutItem{SizeRule::fixed(kWidth), SizeRule::fixed(6.0F)});
      break;
    default:
      return {};
  }
  if (!parent.has<LayoutContainer>()) {
    // These have no layout of their own, so outside one nothing would give them their size.
    made.set<LayoutContainer>({});
    if (LayoutItem& item = made.ensure<LayoutItem>(); item.height.kind == SizeRule::Kind::Fit) {
      item.height = SizeRule::fixed(28.0F);  // a container fits its children, not its text
    }
  }
  return made;
}
}  // namespace

std::vector<MenuItem> treeMenuItems(flecs::entity selected, flecs::entity clipboard) {
  const bool movable = StructureEditor::canMove(selected);
  const bool isTemplate = selected.is_valid() && selected.is_alive() && selected.has<Template>();
  std::vector<MenuItem> templates;
  if (selected.is_valid() && selected.is_alive()) {
    flecs::world app = selected.world();
    const flecs::entity inside = templateHolding(selected);
    for (const flecs::entity templ : templatesOf(app)) {
      // Nor into another version of itself.
      const bool fits = !inside.is_valid() || (!usesTemplate(templ, inside) && !detail::usesAnyVersion(templ, inside) &&
                                               (groupsOfTemplate(inside).empty() || templ.name() != inside.name()));
      templates.push_back({.label = templ.name().c_str(), .enabled = fits});
    }
  }
  const bool holds = StructureEditor::canHoldChildren(selected);
  std::vector<MenuItem> kinds = newItems(kNewKinds, holds);
  for (const NewGroup& group : kNewGroups) {
    kinds.push_back({.label = group.label, .enabled = holds, .submenu = newItems(group.kinds, holds)});
  }
  const auto row = [](const char* label, bool enabled, const Shortcut& keys = {}) {
    return MenuItem{.label = label, .enabled = enabled, .shortcut = keys};
  };
  // Shown only: the trees take their keys themselves (TreeCommands::onKey, TreeView).
  const auto alt = [](Key key) { return Shortcut{.key = key, .primary = false, .alt = true}; };
  return {MenuItem{.label = "Add child", .enabled = holds, .submenu = std::move(kinds)},
          MenuItem{.label = "Add instance", .enabled = holds && !templates.empty(), .submenu = std::move(templates)},
          MenuItem{.separator = true},
          row("Duplicate", movable || isTemplate, {.key = Key::D}),
          row("Copy", movable || isTemplate, {.key = Key::C}),
          row("Cut", movable, {.key = Key::X}),
          row("Paste", holds && StructureEditor::canCopy(clipboard), {.key = Key::V}),
          MenuItem{.separator = true},
          row("Move up", movable, alt(Key::Up)),
          row("Move down", movable, alt(Key::Down)),
          MenuItem{.separator = true},
          row("Make template", movable),
          row(isTemplate ? "New variant" : "Make variant", StructureEditor::canVary(selected)),
          row("Edit template", templateOf(selected).is_valid()),
          MenuItem{.separator = true},
          row("Pin details", selected.is_valid()),
          row("Pin render view", selected.is_valid()),
          MenuItem{.separator = true},
          row("Delete", movable || isTemplate, {.key = Key::Delete, .primary = false})};
}

std::vector<MenuItem> treeMenuItemsForSeveral(std::span<const flecs::entity> selected) {
  std::vector<MenuItem> items = treeMenuItems({}, {});
  const auto enable = [&](TreeMenu command, bool enabled) {
    const auto at = std::ranges::find(kMenuRows, static_cast<int>(command)) - kMenuRows.begin();
    items[static_cast<std::size_t>(at)].enabled = enabled;
  };
  const bool any = std::ranges::any_of(selected, StructureEditor::canCopy);
  const bool placeable = std::ranges::any_of(selected, StructureEditor::canMove);
  enable(TreeMenu::Duplicate, any);
  enable(TreeMenu::Copy, any);
  enable(TreeMenu::Cut, placeable);
  enable(TreeMenu::MoveUp, placeable);
  enable(TreeMenu::MoveDown, placeable);
  enable(TreeMenu::Delete, any);
  return items;
}

std::optional<TreeCommand> treeMenuCommand(const std::vector<int>& path) {
  if (path.empty() || path.front() < 0 || path.front() >= static_cast<int>(kMenuRows.size()) ||
      kMenuRows[static_cast<std::size_t>(path.front())] < 0) {
    return std::nullopt;
  }
  const auto command = static_cast<TreeMenu>(kMenuRows[static_cast<std::size_t>(path.front())]);
  if (command == TreeMenu::AddInstance) {
    return path.size() < 2 || path[1] < 0
               ? std::nullopt
               : std::optional{TreeCommand{.command = command, .index = static_cast<std::size_t>(path[1])}};
  }
  if (command != TreeMenu::AddChild) {
    return TreeCommand{.command = command};
  }
  const std::optional<NewEntity> kind = newKindAt(std::span{path}.subspan(1));
  return kind ? std::optional{TreeCommand{.command = command, .kind = *kind}} : std::nullopt;
}

bool StructureEditor::canMove(flecs::entity entity) {
  return entity.is_valid() && entity.is_alive() && !isRoot(entity) && !entity.has<WidgetPart>() &&
         !entity.has(flecs::Observer) && !insideDeleted(entity);
}

bool StructureEditor::canVary(flecs::entity entity) {
  if (!entity.is_valid() || !entity.is_alive() || insideDeleted(entity)) {
    return false;
  }
  return entity.has<Template>() ||
         (canMove(entity) && templateOf(entity).is_valid() && instanceRoot(entity) == entity);
}

bool StructureEditor::canCopy(flecs::entity entity) {
  return canMove(entity) || (entity.is_valid() && entity.is_alive() && entity.has<Template>());
}

bool StructureEditor::canHoldChildren(flecs::entity entity) {
  return entity.is_valid() && entity.is_alive() && !entity.has<WidgetPart>() && !entity.has(flecs::Observer) &&
         !insideDeleted(entity);
}

bool StructureEditor::canMoveTo(flecs::entity entity, flecs::entity target, TreeDropPlace place) {
  if (!canMove(entity) || !target.is_valid() || !target.is_alive() || target == entity ||
      !leavingProblem(entity, target, place).empty()) {
    return false;
  }
  for (flecs::entity p = target; p.id() != 0; p = p.parent()) {
    if (p == entity) {
      return false;  // into its own subtree
    }
  }
  // The scene's entities and a template's do not mix (a template's are flecs prefabs).
  const flecs::entity from = templateHolding(entity);
  const flecs::entity into = templateHolding(target);
  if (from.is_valid() != into.is_valid() || (into.is_valid() && from != into && wouldNest(entity, into))) {
    return false;
  }
  if (place == TreeDropPlace::Inside) {
    return canHoldChildren(target);
  }
  return !isRoot(target) && canHoldChildren(target.parent()) && !target.has<WidgetPart>();
}

flecs::entity StructureEditor::add(flecs::entity parent, NewEntity kind) {
  if (!canHoldChildren(parent)) {
    return {};
  }
  flecs::entity made;
  switch (kind) {
    case NewEntity::Empty: made = spawn(parent, Transform2D{}); break;
    case NewEntity::Box:
      made = spawn(parent, Transform2D{}, BoxVisual{.size = {80.0F, 40.0F}},
                   LayoutItem{SizeRule::fixed(80.0F), SizeRule::fixed(40.0F)},
                   Themed{.box = ThemeColor::Raised, .radius = ThemeRadius::Control});
      break;
    case NewEntity::Text: made = makeLabel(parent, "Text"); break;
    case NewEntity::Row:
    case NewEntity::Column:
      made = spawn(parent, Transform2D{},
                   LayoutContainer{.direction = kind == NewEntity::Row ? LayoutDirection::Row : LayoutDirection::Column,
                                   .gap = 6.0F});
      break;
    case NewEntity::Button: made = makeButton(parent, "Button"); break;
    default:
      made = makeControl(parent, kind);
      break;
  }
  markLayoutDirty(parent);
  templateChanged(parent);
  ++writes_;
  history_.push("Add " + entityShortLabel(made),
                counted<Presence>(writes_, made, parent, indexIn(parent, made), true));
  return made;
}

bool StructureEditor::canUseAsset(flecs::entity entity, AssetKind kind) {
  if (!entity.is_valid() || !entity.is_alive() || insideDeleted(entity)) {
    return false;
  }
  return kind == AssetKind::Image || (kind == AssetKind::Font && entity.has<TextVisual>());
}

bool StructureEditor::useAsset(flecs::entity entity, AssetKind kind, const std::string& path) {
  if (!canUseAsset(entity, kind)) {
    return false;
  }
  if (kind == AssetKind::Image) {
    const ImageVisual* had = entity.try_get<ImageVisual>();
    const std::optional<ImageVisual> before = had != nullptr ? std::optional{*had} : std::nullopt;
    ImageVisual image = before.value_or(ImageVisual{});
    if (image.image && image.size == glm::vec2{image.image.size()}) {
      image.size = {};  // its own size: the new image's
    }
    image.path = path;
    history_.perform((before ? "Change image of " : "Add image to ") + entityShortLabel(entity),
                     counted<ValueChange<ImageVisual>>(writes_, entity, before, image));
    return true;
  }
  const TextVisual before = entity.get<TextVisual>();
  TextVisual text = before;
  text.fontPath = path;
  history_.perform("Change font of " + entityShortLabel(entity),
                   counted<ValueChange<TextVisual>>(writes_, entity, before, text));
  return true;
}

flecs::entity StructureEditor::addImage(flecs::entity parent, const std::string& path, glm::vec2 position) {
  if (!canHoldChildren(parent)) {
    return {};
  }
  const bool placed = parent.has<LayoutContainer>();
  const flecs::entity made =
      spawn(parent, Transform2D{.position = placed ? glm::vec2{0.0F} : position}, ImageVisual{.path = path});
  markLayoutDirty(parent);
  templateChanged(parent);
  ++writes_;
  history_.push("Add " + entityShortLabel(made),
                counted<Presence>(writes_, made, parent, indexIn(parent, made), true));
  return made;
}

flecs::entity StructureEditor::addInstance(flecs::entity parent, flecs::entity templ) {
  if (!canHoldChildren(parent)) {
    return {};
  }
  const flecs::entity made = instantiate(parent, templ);
  if (!made.is_valid()) {
    return {};
  }
  ++writes_;
  history_.push("Add " + std::string{templ.name().c_str()},
                counted<Presence>(writes_, made, parent, indexIn(parent, made), true));
  return made;
}

flecs::entity StructureEditor::addTemplate(const flecs::world& app) {
  const flecs::entity made =
      plum::makeTemplate(app, freeTemplateName(app, "Template"),
                         LayoutContainer{.direction = LayoutDirection::Column, .gap = 6.0F});
  ++writes_;
  const flecs::entity scope = made.parent();
  history_.push("Add template",
                counted<Presence>(writes_, made, scope, indexIn(scope, made), true));
  return made;
}

flecs::entity StructureEditor::makeTemplate(flecs::entity entity) {
  if (!canMove(entity)) {
    return {};
  }
  std::vector<Origins::Origin> before = Origins::in(entity);
  const flecs::entity made = makeTemplateFrom(entity, freeTemplateName(entity.world(), templateNameFor(entity)), true);
  if (!made.is_valid()) {
    return {};
  }
  ++writes_;
  const std::string label = "Make template " + std::string{made.name().c_str()};
  const flecs::entity scope = made.parent();
  history_.beginGroup(label);
  history_.push(label, counted<Presence>(writes_, made, scope, indexIn(scope, made), true));
  history_.push(label, counted<Origins>(writes_, std::move(before), Origins::in(entity)));
  history_.endGroup();
  return made;
}

flecs::entity StructureEditor::variant(flecs::entity entity) {
  if (!canVary(entity)) {
    return {};
  }
  flecs::world app = entity.world();
  const bool ofInstance = !entity.has<Template>();
  const flecs::entity base = ofInstance ? templateOf(entity) : entity;
  const std::string name = freeTemplateName(app, std::string{base.name().c_str()} + "Variant");
  std::vector<Origins::Origin> before = ofInstance ? Origins::in(entity) : std::vector<Origins::Origin>{};
  const flecs::entity made = ofInstance ? makeVariantFrom(entity, name) : makeVariant(app, name, base);
  if (!made.is_valid()) {
    return {};
  }
  ++writes_;
  const std::string label = (ofInstance ? "Make variant " : "New variant ") + name;
  const flecs::entity scope = made.parent();
  history_.beginGroup(label);
  history_.push(label, counted<Presence>(writes_, made, scope, indexIn(scope, made), true));
  if (ofInstance) {
    history_.push(label, counted<Origins>(writes_, std::move(before), Origins::in(entity)));
  }
  history_.endGroup();
  return made;
}

bool StructureEditor::rename(flecs::entity templ, const std::string& name) {
  const std::string before = templ.is_valid() && templ.is_alive() ? templ.name().c_str() : "";
  if (!isPlainName(name) || !renameTemplate(templ, name)) {
    return false;
  }
  ++writes_;
  history_.push("Rename " + before, counted<Rename>(writes_, templ, before, name));
  return true;
}

flecs::entity StructureEditor::addGroup(const flecs::world& app) {
  const flecs::entity made =
      makeTemplateGroup(app, freeName("Group", [&](const std::string& n) { return findTemplateGroup(app, n).is_valid(); }));
  if (made.is_valid()) {
    ++writes_;
    history_.push("Add template group",
                  counted<Presence>(writes_, made, made.parent(), indexIn(made.parent(), made), true));
  }
  return made;
}

bool StructureEditor::enableGroup(flecs::entity group, bool enabled) {
  const TemplateGroup before = group.get<TemplateGroup>();
  if (before.enabled == enabled) {
    return false;
  }
  history_.perform((enabled ? "Enable group " : "Disable group ") + std::string{group.name().c_str()},
                   counted<GroupChange>(writes_, group, before, TemplateGroup{before.priority, enabled}));
  return true;
}

bool StructureEditor::setGroupPriority(flecs::entity group, int priority) {
  const TemplateGroup before = group.get<TemplateGroup>();
  if (before.priority == priority) {
    return false;
  }
  setTemplateGroupPriority(group, priority);
  ++writes_;
  history_.push("Change priority of group " + std::string{group.name().c_str()},
                counted<GroupChange>(writes_, group, before, TemplateGroup{priority, before.enabled}), true);
  return true;
}

bool StructureEditor::renameGroup(flecs::entity group, const std::string& name) {
  const std::string before = group.name().c_str();
  // As for templates: it becomes part of files' names.
  if (!isPlainName(name) || !renameTemplateGroup(group, name)) {
    return false;
  }
  ++writes_;
  history_.push("Rename group " + before, counted<GroupRename>(writes_, group, before, name));
  return true;
}

flecs::entity StructureEditor::addVersion(flecs::entity group, flecs::entity templ, bool copy) {
  const std::string name = templ.name().c_str();
  const flecs::entity regular = findTemplate(templ.world(), name);
  if (!regular.is_valid() || findGroupTemplate(group, name).is_valid()) {
    return {};
  }
  flecs::entity made;
  if (copy) {
    const detail::IntoTemplateGroup into{group};
    made = makeTemplateFrom(templ, name);
  } else {
    made = makeGroupVariant(group, regular);
  }
  if (made.is_valid()) {
    ++writes_;
    history_.push("Add " + std::string{group.name().c_str()} + " / " + name,
                  counted<Presence>(writes_, made, group, indexIn(group, made), true));
  }
  return made;
}

bool StructureEditor::setInGroup(flecs::entity version, flecs::entity group, bool in) {
  const std::vector<flecs::entity> before = groupsOfTemplate(version);
  std::vector<flecs::entity> after = before;
  std::erase(after, group);
  if (in) {
    after.push_back(group);
  }
  if ((in && std::ranges::contains(before, group)) || after == before || !setGroupsOfTemplate(version, after)) {
    return false;
  }
  ++writes_;
  history_.push(std::string{version.name().c_str()} + (in ? " also for group " : " no longer for group ") + group.name().c_str(),
                counted<VersionGroups>(writes_, version, before, std::move(after)));
  return true;
}

flecs::entity StructureEditor::userOf(flecs::entity templ, std::span<const flecs::entity> without) {
  flecs::world app = templ.world();
  if (!groupsOfTemplate(templ).empty() && findTemplate(app, templ.name().c_str()).is_valid()) {
    return {};
  }
  for (const flecs::entity other : detail::allTemplatesOf(app)) {
    if (other != templ && !std::ranges::contains(without, other) && (usesTemplate(other, templ) || detail::usesAnyVersion(other, templ))) {
      return other;
    }
  }
  return {};
}

bool StructureEditor::revert(flecs::entity entity, flecs::entity component, const std::string& field) {
  if (!entity.is_alive() || !isOverridden(entity, component, field)) {
    return false;
  }
  history_.perform("Revert " + std::string{component.name().c_str()} + "." + field,
                   counted<Revert>(writes_, entity, component, field));
  return true;
}

bool StructureEditor::putBack(flecs::entity entity) {
  const flecs::entity parent = entity.parent();
  const Move::Place from{.parent = parent, .index = indexIn(parent, entity)};
  const bool owned = detail::ownsPlace(entity);
  if (!restorePlace(entity)) {
    return false;
  }
  ++writes_;
  history_.push("Put back " + entityShortLabel(entity), counted<Move>(writes_, entity, from, owned));
  return true;
}

bool StructureEditor::putBackFrom(flecs::entity added) {
  bool moved = false;
  for (const flecs::entity child : childrenOf(added)) {
    // Of the instance around what was added, not of one that was added.
    const flecs::entity holding = detail::instanceHolding(child);
    const bool outside = holding.is_valid() && !detail::isWithin(holding, added);
    moved = (outside ? putBack(child) : putBackFrom(child)) || moved;
  }
  return moved;
}

bool StructureEditor::revert(const std::vector<TemplateChange>& changes) {
  using Kind = TemplateChange::Kind;
  int done = 0;
  history_.beginGroup(changes.size() == 1 ? "Revert a change" : "Revert " + std::to_string(changes.size()) + " changes");
  // What was moved goes back once what was removed is there to take it, and before what was
  // added goes, which can hold it.
  std::vector<TemplateChange> ordered;
  std::vector<flecs::entity> moved;
  for (const TemplateChange& change : changes) {
    if (change.kind != Kind::EntityMoved) {
      ordered.push_back(change);
    } else if (change.entity.is_valid() && change.entity.is_alive()) {
      moved.push_back(change.entity);
    }
  }
  const auto additions =
      std::ranges::stable_partition(ordered, [](const TemplateChange& change) { return change.kind != Kind::EntityAdded; });
  const auto putMovedBack = [&] {
    // One can be inside of another that has to go back first.
    for (std::size_t count = 1; count > 0;) {
      count = std::erase_if(moved, [this](flecs::entity entity) { return !insideDeleted(entity) && putBack(entity); });
      done += static_cast<int>(count);
    }
  };
  for (auto at = ordered.begin(); at != ordered.end(); ++at) {
    if (at == additions.begin()) {
      putMovedBack();
    }
    const TemplateChange& change = *at;
    if (!change.entity.is_valid() || !change.entity.is_alive() || insideDeleted(change.entity)) {
      continue;  // gone with another one
    }
    bool did = false;
    switch (change.kind) {
      case Kind::EntityMoved:
        break;  // putMovedBack()
      case Kind::Field: did = revert(change.entity, change.component, change.field); break;
      case Kind::ComponentAdded: {
        // A widget somebody added goes with what it gave the entity.
        const std::vector<flecs::entity> with = detail::givenBy(change.entity, change.component);
        const auto given = detail::valueGivenByWidget(change.entity, change.component);
        did = removeComponent(change.entity, change.component);
        // Without what it gave it the widget would not work, and it gives it only once.
        if (did && given) {
          history_.perform("Restore " + componentName(change.component),
                           counted<ComponentPresence>(writes_, change.entity, change.component, true, given));
        }
        for (const flecs::entity component : with) {
          removeComponent(change.entity, component);
        }
        break;
      }
      case Kind::ComponentRemoved:
        did = !change.entity.has(change.component);
        if (did) {
          history_.perform("Restore " + componentName(change.component),
                           counted<RestoredComponent>(writes_, change.entity, change.component));
        }
        break;
      case Kind::EntityAdded:
        (void)putBackFrom(change.entity);
        did = remove(change.entity);
        break;
      case Kind::EntityRemoved:
        if (const flecs::entity made = restorePart(instanceRoot(change.entity), change.node); made.is_valid()) {
          ++writes_;
          const flecs::entity parent = made.parent();
          history_.push("Restore " + entityShortLabel(made),
                        counted<Presence>(writes_, made, parent, indexIn(parent, made), true));
          did = true;
        }
        break;
    }
    done += did ? 1 : 0;
  }
  putMovedBack();  // when nothing was added
  history_.endGroup();
  return done > 0;
}

bool StructureEditor::apply(const TemplateChange& change) {
  using Kind = TemplateChange::Kind;
  const flecs::entity instance = detail::changedInstance(change);
  if (!instance.is_valid()) {
    return false;
  }
  flecs::world app = instance.world();
  syncTemplates(app);  // what waits reaches the instance first
  if (!applyProblem(change).empty()) {
    return false;
  }
  const std::string to = " to " + std::string{templateOf(instance).name().c_str()};
  switch (change.kind) {
    case Kind::EntityAdded: {
      std::vector<Origins::Origin> before = Origins::in(change.entity);
      const flecs::entity made = detail::applyAddition(change);
      detail::syncTemplatesExcept(app, instance);
      ++writes_;
      const flecs::entity parent = made.parent();
      history_.push("Apply " + entityShortLabel(change.entity) + to,
                    counted<AppliedEntity>(
                        writes_, instance, std::make_unique<Presence>(made, parent, indexIn(parent, made), true),
                        std::make_unique<Origins>(std::move(before), Origins::in(change.entity))));
      return true;
    }
    case Kind::EntityMoved:
      history_.perform("Apply the place of " + entityShortLabel(change.entity) + to, counted<AppliedMove>(writes_, change));
      return true;
    case Kind::EntityRemoved: {
      const flecs::entity parent = change.node.parent();
      history_.perform("Remove " + entityShortLabel(change.node) + " from " + templateOf(instance).name().c_str(),
                       counted<AppliedEntity>(writes_, instance,
                                              std::make_unique<Presence>(change.node, parent,
                                                                         indexIn(parent, change.node), false),
                                              nullptr));
      return true;
    }
    case Kind::Field:
    case Kind::ComponentAdded:
    case Kind::ComponentRemoved: {
      const std::string what = componentName(change.component) + (change.field.empty() ? "" : "." + change.field);
      history_.perform(change.kind == Kind::ComponentRemoved
                           ? "Remove " + what + " from " + templateOf(instance).name().c_str()
                           : "Apply " + what + to,
                       counted<AppliedValue>(writes_, change));
      return true;
    }
  }
  return false;
}

std::vector<TemplateChange> StructureEditor::apply(const std::vector<TemplateChange>& changes) {
  if (changes.size() < 2) {
    return changes.empty() || apply(changes.front()) ? std::vector<TemplateChange>{} : changes;
  }
  const flecs::entity instance = detail::changedInstance(changes.front());
  const UndoGroup step{history_, "Apply changes" + (instance.is_valid() ? " to " + std::string{templateOf(instance).name().c_str()} : "")};
  return detail::applyInOrder(changes, [this](const TemplateChange& change) { return apply(change); });
}

void StructureEditor::nameParts(const std::vector<UnnamedPart>& parts) {
  const UndoGroup step{history_, parts.size() == 1 ? "Name a part" : "Name parts"};
  for (const auto& [entity, wanted] : parts) {
    const std::optional<Part> before =
        entity.is_alive() && entity.has<Part>() ? std::optional{entity.get<Part>()} : std::nullopt;
    const flecs::entity templ = entity.is_alive() ? templateHolding(entity) : flecs::entity{};
    if (!templ.is_valid() || (before && !before->name.empty())) {
      continue;
    }
    // An instance that has a name for it already has it under that.
    const bool given = !wanted.empty();
    const std::string name = freeName(given ? wanted : partNameFor(entity), [&](const std::string& n) {
      return std::ranges::any_of(detail::allTemplatesOf(entity.world()), [&](flecs::entity other) {
        return (other == templ || (!given && usesTemplate(other, templ))) && part(other, n).is_valid();
      });
    });
    history_.perform("Name " + entityShortLabel(entity) + " " + name,
                     counted<ValueChange<Part>>(writes_, entity, before, Part{name}));
  }
}

bool StructureEditor::addComponent(flecs::entity entity, flecs::entity component) {
  if (!entity.is_valid() || !entity.is_alive() || entity.has(component)) {
    return false;
  }
  putComponent(entity, component, std::nullopt);
  ++writes_;
  history_.push("Add " + componentName(component),
                counted<ComponentPresence>(writes_, entity, component, true, readField(entity, component, "")));
  return true;
}

bool StructureEditor::removeComponent(flecs::entity entity, flecs::entity component) {
  if (!entity.is_valid() || !entity.is_alive() || !entity.has(component)) {
    return false;
  }
  std::optional<std::string> value = readField(entity, component, "");
  takeComponent(entity, component);
  ++writes_;
  history_.push("Remove " + componentName(component),
                counted<ComponentPresence>(writes_, entity, component, false, std::move(value)));
  return true;
}

flecs::entity StructureEditor::duplicate(flecs::entity entity) {
  if (entity.is_valid() && entity.is_alive() && entity.has<Template>()) {
    const flecs::entity twin = makeTemplateFrom(entity, freeTemplateName(entity.world(), entity.name().c_str()));
    if (twin.is_valid()) {
      ++writes_;
      history_.push("Duplicate " + std::string{entity.name().c_str()},
                    counted<Presence>(writes_, twin, twin.parent(), indexIn(twin.parent(), twin), true));
    }
    return twin;
  }
  if (!canMove(entity)) {
    return {};
  }
  const flecs::entity parent = entity.parent();
  const flecs::entity made =
      templateHolding(parent).is_valid() ? copyIntoTemplate(entity, parent) : cloneSubtree(entity, parent);
  if (!made.is_valid()) {
    return {};
  }
  placeAt(made, parent, indexIn(parent, entity) + 1);
  ++writes_;
  history_.push("Duplicate " + entityShortLabel(entity),
                counted<Presence>(writes_, made, parent, indexIn(parent, made), true));
  return made;
}

flecs::entity StructureEditor::paste(flecs::entity source, flecs::entity parent) {
  if (!canCopy(source) || !canHoldChildren(parent)) {
    return {};
  }
  const flecs::entity made = templateHolding(parent).is_valid() ? copyIntoTemplate(source, parent)
                             : source.has<Template>()           ? instantiate(parent, source)
                                                                : cloneSubtree(source, parent);
  if (!made.is_valid()) {
    return {};
  }
  ++writes_;
  history_.push("Paste " + entityShortLabel(source),
                counted<Presence>(writes_, made, parent, indexIn(parent, made), true));
  return made;
}

bool StructureEditor::remove(flecs::entity entity) {
  const bool unusedTemplate =
      entity.is_valid() && entity.is_alive() && entity.has<Template>() && !userOf(entity).is_valid();
  if (!canMove(entity) && !unusedTemplate) {
    return false;
  }
  const flecs::entity parent = entity.parent();
  auto command = counted<Presence>(writes_, entity, parent, indexIn(parent, entity), false);
  history_.perform("Delete " + entityShortLabel(entity), std::move(command));
  return true;
}

bool StructureEditor::move(flecs::entity entity, flecs::entity target, TreeDropPlace place) {
  if (!canMoveTo(entity, target, place)) {
    return false;
  }
  const Move::Place from{.parent = entity.parent(), .index = indexIn(entity.parent(), entity)};
  Move::Place to{};
  if (place == TreeDropPlace::Inside) {
    to = {.parent = target, .index = static_cast<int>(childrenOf(target).size())};
    if (target == from.parent) {
      to.index -= 1;  // it leaves its place first
    }
  } else {
    to.parent = target.parent();
    int at = indexIn(to.parent, target) + (place == TreeDropPlace::After ? 1 : 0);
    if (to.parent == from.parent && from.index < at) {
      at -= 1;  // it leaves its place before the target first
    }
    to.index = at;
  }
  if (to.parent == from.parent && to.index == from.index) {
    return false;
  }
  history_.perform("Move " + entityShortLabel(entity), counted<Move>(writes_, entity, from, to));
  return true;
}

bool StructureEditor::step(flecs::entity entity, int direction) {
  if (!canMove(entity) || direction == 0) {
    return false;
  }
  // The neighbour the tree shows: not a widget part, not an event handler.
  const std::vector<flecs::entity> siblings = childrenOf(entity.parent());
  const auto at = std::ranges::find(siblings, entity) - siblings.begin();
  for (auto i = at + direction; i >= 0 && i < static_cast<std::ptrdiff_t>(siblings.size()); i += direction) {
    const flecs::entity other = siblings[static_cast<std::size_t>(i)];
    if (!other.has<WidgetPart>() && !other.has(flecs::Observer)) {
      return move(entity, other, direction < 0 ? TreeDropPlace::Before : TreeDropPlace::After);
    }
  }
  return false;
}

// --- Several at once ---

namespace {

std::string countOf(std::size_t count) { return std::to_string(count) + (count == 1 ? " entity" : " entities"); }

// Why `entity` cannot be deleted, copied or moved (canMove()).
std::string fixedProblem(flecs::entity entity) {
  if (!entity.is_valid() || !entity.is_alive() || insideDeleted(entity)) {
    return "One of them is gone.";
  }
  const std::string name = entityShortLabel(entity);
  if (entity.has<WidgetPart>()) {
    return name + " is part of a widget, which makes it.";
  }
  if (entity.has(flecs::Observer)) {
    return name + " is an event handler.";
  }
  return name + (entity.has<Template>()       ? " is a template."
                 : entity.has<NativeWindow>() ? " is a window: only the program opens and closes those."
                                              : " is the root of the tree.");
}

template <typename Allowed>
std::string firstProblem(std::span<const flecs::entity> entities, Allowed allowed) {
  const auto at = std::ranges::find_if_not(entities, allowed);
  return at != entities.end() ? fixedProblem(*at) : std::string{};
}

}  // namespace

std::string StructureEditor::copyProblem(std::span<const flecs::entity> entities) { return firstProblem(entities, canCopy); }

std::string StructureEditor::removeProblem(std::span<const flecs::entity> entities) {
  for (const flecs::entity entity : entities) {
    if (!canCopy(entity)) {
      return fixedProblem(entity);
    }
    if (const flecs::entity user = entity.has<Template>() ? userOf(entity, entities) : flecs::entity{}; user.is_valid()) {
      return std::string{user.name().c_str()} + " uses " + entity.name().c_str() + ": take it out there first, or delete both.";
    }
  }
  return {};
}

std::string StructureEditor::placeProblem(std::span<const flecs::entity> entities) {
  return firstProblem(entities, canMove);
}

std::string StructureEditor::moveProblem(std::span<const flecs::entity> entities, flecs::entity target, TreeDropPlace place) {
  if (std::string problem = placeProblem(entities); !problem.empty()) {
    return problem;
  }
  const auto stays = std::ranges::find_if_not(entities, [&](flecs::entity e) { return canMoveTo(e, target, place); });
  if (stays == entities.end()) {
    return {};
  }
  if (!target.is_valid() || !target.is_alive()) {
    return "The place to move to is gone.";
  }
  if (const std::string problem = leavingProblem(*stays, target, place); !problem.empty()) {
    return entityShortLabel(*stays) + ": " + problem;
  }
  return entityShortLabel(*stays) + " cannot go " + (place == TreeDropPlace::Inside ? "into " : "beside ") + entityShortLabel(target) +
         (templateHolding(*stays).is_valid() != templateHolding(target).is_valid()
              ? ": entities do not move between the scene and a template (copies do)."
              : ".");
}

std::string StructureEditor::pasteProblem(std::span<const flecs::entity> sources, flecs::entity parent) {
  if (std::string problem = copyProblem(sources); !problem.empty()) {
    return problem;
  }
  if (!canHoldChildren(parent)) {
    return parent.is_valid() && parent.is_alive() ? entityShortLabel(parent) + " cannot have others inside." : "Select where to paste.";
  }
  const flecs::entity into = templateHolding(parent);
  for (const flecs::entity source : sources) {
    bool inside = false;
    for (flecs::entity p = parent; p.id() != 0; p = p.parent()) {
      inside = inside || p == source;
    }
    if (inside || (into.is_valid() && (source == into || usesTemplate(source, into) || wouldNest(source, into)))) {
      return entityShortLabel(source) + " cannot go into itself.";
    }
  }
  return {};
}

std::vector<flecs::entity> StructureEditor::duplicate(std::span<const flecs::entity> entities) {
  std::vector<flecs::entity> made;
  if (!copyProblem(entities).empty()) {
    return made;
  }
  const UndoGroup step{history_, "Duplicate " + countOf(entities.size())};
  for (const flecs::entity entity : entities) {
    if (const flecs::entity copy = duplicate(entity); copy.is_valid()) {
      made.push_back(copy);
    }
  }
  return made;
}

std::vector<flecs::entity> StructureEditor::paste(std::span<const flecs::entity> sources, flecs::entity parent) {
  std::vector<flecs::entity> made;
  if (!pasteProblem(sources, parent).empty()) {
    return made;
  }
  const UndoGroup step{history_, "Paste " + countOf(sources.size())};
  for (const flecs::entity source : sources) {
    if (const flecs::entity copy = paste(source, parent); copy.is_valid()) {
      made.push_back(copy);
    }
  }
  return made;
}

bool StructureEditor::remove(std::span<const flecs::entity> entities) {
  if (entities.empty() || !removeProblem(entities).empty()) {
    return false;
  }
  const UndoGroup step{history_, "Delete " + countOf(entities.size())};
  // A template goes after those that use it.
  std::vector<flecs::entity> left{entities.begin(), entities.end()};
  while (!left.empty()) {
    const auto next = std::ranges::find_if(left, [](flecs::entity e) { return e.is_alive() && (!e.has<Template>() || !userOf(e).is_valid()); });
    if (next == left.end()) {
      break;  // what is left went with another one
    }
    const flecs::entity entity = *next;
    left.erase(next);
    (void)remove(entity);
  }
  return true;
}

bool StructureEditor::move(std::span<const flecs::entity> entities, flecs::entity target, TreeDropPlace place) {
  if (entities.empty() || !moveProblem(entities, target, place).empty()) {
    return false;
  }
  const UndoGroup step{history_, "Move " + countOf(entities.size())};
  bool moved = false;
  flecs::entity beside = target;
  for (const flecs::entity entity : entities) {
    moved = move(entity, beside, place) || moved;
    if (place == TreeDropPlace::After) {
      beside = entity;
    }
  }
  return moved;
}

bool StructureEditor::step(std::span<const flecs::entity> entities, int direction) {
  if (direction == 0 || !placeProblem(entities).empty()) {
    return false;
  }
  const UndoGroup group{history_, "Move " + countOf(entities.size())};
  std::vector<flecs::entity> order{entities.begin(), entities.end()};
  if (direction > 0) {
    std::ranges::reverse(order);  // the last one makes room for the one before it
  }
  bool moved = false;
  std::vector<flecs::entity> stay;  // at the end, or behind one that is
  for (const flecs::entity entity : order) {
    const std::vector<flecs::entity> siblings = childrenOf(entity.parent());
    flecs::entity next;
    auto at = std::ranges::find(siblings, entity) - siblings.begin() + direction;
    for (; at >= 0 && at < static_cast<std::ptrdiff_t>(siblings.size()) && !next.is_valid(); at += direction) {
      const flecs::entity other = siblings[static_cast<std::size_t>(at)];
      next = other.has<WidgetPart>() || other.has(flecs::Observer) ? flecs::entity{} : other;
    }
    if (std::ranges::contains(stay, next) || !step(entity, direction)) {
      stay.push_back(entity);
    } else {
      moved = true;
    }
  }
  return moved;
}

bool StructureEditor::addComponent(std::span<const flecs::entity> entities, flecs::entity component) {
  if (entities.size() == 1) {
    return addComponent(entities.front(), component);
  }
  const UndoGroup step{history_, "Add " + componentName(component) + " to " + countOf(entities.size())};
  bool added = false;
  for (const flecs::entity entity : entities) {
    added = addComponent(entity, component) || added;
  }
  return added;
}

bool StructureEditor::removeComponent(std::span<const flecs::entity> entities, flecs::entity component) {
  if (entities.size() == 1) {
    return removeComponent(entities.front(), component);
  }
  const UndoGroup step{history_, "Remove " + componentName(component) + " from " + countOf(entities.size())};
  bool removed = false;
  for (const flecs::entity entity : entities) {
    removed = removeComponent(entity, component) || removed;
  }
  return removed;
}

}  // namespace plum::dev
