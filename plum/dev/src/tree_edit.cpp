// The Inspector's structure editing; see tree_edit.hpp.
#include "tree_edit.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "plum/ecs/clone.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/theme.hpp"
#include "entity_tree.hpp"

namespace plum::dev {

namespace {

// Deleted entities wait here (with their subtrees) for an undo: outside every window, so
// nothing draws or lays them out. Each in a holder of its own: names are unique among
// siblings, and two deleted entities can have the same.
flecs::entity holder(flecs::world world) {
  const flecs::entity found = world.lookup("plum-dev-deleted");
  return world.entity().child_of(found.is_valid() ? found : world.entity("plum-dev-deleted"));
}

// The children of `parent` in their order, observers included (they are children too and
// keep their places).
std::vector<flecs::entity> childrenOf(flecs::entity parent) {
  std::vector<flecs::entity> found;
  parent.children([&found](flecs::entity child) { found.push_back(child); });
  return found;
}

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
  Presence(flecs::entity entity, flecs::entity parent, int index, bool added, int& writes)
      : entity_(entity), parent_(parent), index_(index), added_(added), writes_(writes) {}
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
    ++writes_;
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
    ++writes_;
  }

 private:
  flecs::entity entity_;
  flecs::entity parent_;
  int index_;
  bool added_;
  int& writes_;
  std::vector<flecs::entity> disabled_;
  flecs::entity holder_;
  bool template_{false};
};

// An entity moved from one place (parent, index) to another.
class Move final : public UndoCommand {
 public:
  struct Place {
    flecs::entity parent;
    int index;
  };
  Move(flecs::entity entity, Place from, Place to, int& writes)
      : entity_(entity), from_(from), to_(to), writes_(writes) {}
  void undo() override { go(from_, to_); }
  void redo() override { go(to_, from_); }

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
    ++writes_;
  }

  flecs::entity entity_;
  Place from_;
  Place to_;
  int& writes_;
};

// A component's value before and after a change (nullopt: the entity had none). The values
// themselves, not their JSON: with the shares of images and fonts given without a path.
template <typename C>
class ValueChange final : public UndoCommand {
 public:
  ValueChange(flecs::entity entity, std::optional<C> before, std::optional<C> after, int& writes)
      : entity_(entity), before_(std::move(before)), after_(std::move(after)), writes_(writes) {}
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
    ++writes_;
  }
  flecs::entity entity_;
  std::optional<C> before_;
  std::optional<C> after_;
  int& writes_;
};

// What the entities of a subtree are instances of, before and after Make template.
class Origins final : public UndoCommand {
 public:
  struct Origin {
    flecs::entity entity;
    std::optional<InstanceOf> of;
    std::optional<TemplateOverrides> overrides;
  };
  static std::vector<Origin> in(flecs::entity entity) {
    std::vector<Origin> found;
    const std::function<void(flecs::entity)> visit = [&](flecs::entity e) {
      const InstanceOf* of = e.try_get<InstanceOf>();
      const TemplateOverrides* overrides = e.try_get<TemplateOverrides>();
      found.push_back({.entity = e, .of = of != nullptr ? std::optional{*of} : std::nullopt,
                       .overrides = overrides != nullptr ? std::optional{*overrides} : std::nullopt});
      e.children(visit);
    };
    visit(entity);
    return found;
  }
  Origins(std::vector<Origin> before, std::vector<Origin> after, int& writes)
      : before_(std::move(before)), after_(std::move(after)), writes_(writes) {}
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
    }
    if (!origins.empty()) {
      templateChanged(origins.front().entity);
    }
    ++writes_;
  }
  std::vector<Origin> before_;
  std::vector<Origin> after_;
  int& writes_;
};

class Rename final : public UndoCommand {
 public:
  Rename(flecs::entity templ, std::string before, std::string after, int& writes)
      : template_(templ), before_(std::move(before)), after_(std::move(after)), writes_(writes) {}
  void undo() override { go(before_); }
  void redo() override { go(after_); }

 private:
  void go(const std::string& name) {
    if (template_.is_alive()) {
      (void)renameTemplate(template_, name);
      ++writes_;
    }
  }
  flecs::entity template_;
  std::string before_;
  std::string after_;
  int& writes_;
};

// An instance's field given back to the template.
class Revert final : public UndoCommand {
 public:
  Revert(flecs::entity entity, flecs::entity component, std::string field, int& writes)
      : entity_(entity), component_(component), field_(std::move(field)), writes_(writes),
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
    ++writes_;
  }
  void redo() override {
    (void)revertOverride(entity_, component_, field_);
    ++writes_;
  }

 private:
  flecs::entity entity_;
  flecs::entity component_;
  std::string field_;
  int& writes_;
  std::optional<std::string> value_;
  std::optional<TemplateOverrides> overrides_;
};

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

std::string freeTemplateName(flecs::world world, const std::string& name) {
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

bool isSetAside(flecs::entity entity) { return entity.is_valid() && entity.is_alive() && insideDeleted(entity); }

namespace {
// The menu's rows: index in the menu -> command (separators are -1).
constexpr std::array<int, 15> kMenuRows{static_cast<int>(TreeMenu::AddChild),
                                        static_cast<int>(TreeMenu::AddInstance), -1,
                                        static_cast<int>(TreeMenu::Duplicate), static_cast<int>(TreeMenu::Copy),
                                        static_cast<int>(TreeMenu::Cut), static_cast<int>(TreeMenu::Paste), -1,
                                        static_cast<int>(TreeMenu::MoveUp), static_cast<int>(TreeMenu::MoveDown), -1,
                                        static_cast<int>(TreeMenu::MakeTemplate),
                                        static_cast<int>(TreeMenu::EditTemplate), -1,
                                        static_cast<int>(TreeMenu::Delete)};
constexpr std::array<const char*, 6> kNewNames{"Empty", "Box", "Text", "Row", "Column", "Button"};
}  // namespace

std::vector<MenuItem> treeMenuItems(flecs::entity selected, flecs::entity clipboard) {
  const bool movable = StructureEditor::canMove(selected);
  const bool isTemplate = selected.is_valid() && selected.is_alive() && selected.has<Template>();
  std::vector<MenuItem> templates;
  if (selected.is_valid() && selected.is_alive()) {
    flecs::world app = selected.world();
    const flecs::entity inside = templateHolding(selected);
    for (const flecs::entity templ : templatesOf(app)) {
      const bool fits = !inside.is_valid() || !usesTemplate(templ, inside);
      templates.push_back({.label = templ.name().c_str(), .enabled = fits});
    }
  }
  const bool holds = StructureEditor::canHoldChildren(selected);
  std::vector<MenuItem> kinds;
  for (const char* name : kNewNames) {
    kinds.push_back({.label = name, .enabled = holds});
  }
  const auto row = [](const char* label, bool enabled) { return MenuItem{.label = label, .enabled = enabled}; };
  return {MenuItem{.label = "Add child", .enabled = holds, .submenu = std::move(kinds)},
          MenuItem{.label = "Add instance", .enabled = holds && !templates.empty(), .submenu = std::move(templates)},
          MenuItem{.separator = true},
          row("Duplicate", movable || isTemplate),
          row("Copy", movable || isTemplate),
          row("Cut", movable),
          row("Paste", holds && StructureEditor::canCopy(clipboard)),
          MenuItem{.separator = true},
          row("Move up", movable),
          row("Move down", movable),
          MenuItem{.separator = true},
          row("Make template", movable),
          row("Edit template", templateOf(selected).is_valid()),
          MenuItem{.separator = true},
          row("Delete", movable || isTemplate)};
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
  if (path.size() < 2 || path[1] < 0 || path[1] >= static_cast<int>(kNewNames.size())) {
    return std::nullopt;
  }
  return TreeCommand{.command = command, .kind = static_cast<NewEntity>(path[1])};
}

bool StructureEditor::canMove(flecs::entity entity) {
  return entity.is_valid() && entity.is_alive() && !isRoot(entity) && !entity.has<WidgetPart>() &&
         !entity.has(flecs::Observer) && !insideDeleted(entity);
}

bool StructureEditor::canCopy(flecs::entity entity) {
  return canMove(entity) || (entity.is_valid() && entity.is_alive() && entity.has<Template>());
}

bool StructureEditor::canHoldChildren(flecs::entity entity) {
  return entity.is_valid() && entity.is_alive() && !entity.has<WidgetPart>() && !entity.has(flecs::Observer) &&
         !insideDeleted(entity);
}

bool StructureEditor::canMoveTo(flecs::entity entity, flecs::entity target, TreeDropPlace place) {
  if (!canMove(entity) || !target.is_valid() || !target.is_alive() || target == entity) {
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
  }
  markLayoutDirty(parent);
  templateChanged(parent);
  ++writes_;
  history_.push("Add " + entityShortLabel(made),
                std::make_unique<Presence>(made, parent, indexIn(parent, made), true, writes_));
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
                     std::make_unique<ValueChange<ImageVisual>>(entity, before, image, writes_));
    return true;
  }
  const TextVisual before = entity.get<TextVisual>();
  TextVisual text = before;
  text.fontPath = path;
  history_.perform("Change font of " + entityShortLabel(entity),
                   std::make_unique<ValueChange<TextVisual>>(entity, before, text, writes_));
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
                std::make_unique<Presence>(made, parent, indexIn(parent, made), true, writes_));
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
                std::make_unique<Presence>(made, parent, indexIn(parent, made), true, writes_));
  return made;
}

flecs::entity StructureEditor::addTemplate(flecs::world app) {
  const flecs::entity made =
      plum::makeTemplate(app, freeTemplateName(app, "Template"),
                         LayoutContainer{.direction = LayoutDirection::Column, .gap = 6.0F});
  ++writes_;
  const flecs::entity scope = made.parent();
  history_.push("Add template",
                std::make_unique<Presence>(made, scope, indexIn(scope, made), true, writes_));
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
  history_.push(label, std::make_unique<Presence>(made, scope, indexIn(scope, made), true, writes_));
  history_.push(label, std::make_unique<Origins>(std::move(before), Origins::in(entity), writes_));
  history_.endGroup();
  return made;
}

bool StructureEditor::rename(flecs::entity templ, const std::string& name) {
  const std::string before = templ.is_valid() && templ.is_alive() ? templ.name().c_str() : "";
  // What a path and a file's name can hold.
  const bool plain = !name.empty() && std::ranges::all_of(name, [](char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
  }) && std::isdigit(static_cast<unsigned char>(name.front())) == 0;
  if (!plain || !renameTemplate(templ, name)) {
    return false;
  }
  ++writes_;
  history_.push("Rename " + before, std::make_unique<Rename>(templ, before, name, writes_));
  return true;
}

flecs::entity StructureEditor::userOf(flecs::entity templ) {
  flecs::world app = templ.world();
  for (const flecs::entity other : templatesOf(app)) {
    if (other != templ && usesTemplate(other, templ)) {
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
                   std::make_unique<Revert>(entity, component, field, writes_));
  return true;
}

flecs::entity StructureEditor::duplicate(flecs::entity entity) {
  if (entity.is_valid() && entity.is_alive() && entity.has<Template>()) {
    const flecs::entity twin = makeTemplateFrom(entity, freeTemplateName(entity.world(), entity.name().c_str()));
    if (twin.is_valid()) {
      ++writes_;
      history_.push("Duplicate " + std::string{entity.name().c_str()},
                    std::make_unique<Presence>(twin, twin.parent(), indexIn(twin.parent(), twin), true, writes_));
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
                std::make_unique<Presence>(made, parent, indexIn(parent, made), true, writes_));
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
                std::make_unique<Presence>(made, parent, indexIn(parent, made), true, writes_));
  return made;
}

bool StructureEditor::remove(flecs::entity entity) {
  const bool unusedTemplate =
      entity.is_valid() && entity.is_alive() && entity.has<Template>() && !userOf(entity).is_valid();
  if (!canMove(entity) && !unusedTemplate) {
    return false;
  }
  const flecs::entity parent = entity.parent();
  auto command = std::make_unique<Presence>(entity, parent, indexIn(parent, entity), false, writes_);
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
  history_.perform("Move " + entityShortLabel(entity), std::make_unique<Move>(entity, from, to, writes_));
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

}  // namespace plum::dev
