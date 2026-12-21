// The Inspector's structure editing; see tree_edit.hpp.
#include "tree_edit.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

#include "plum/ecs/clone.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "entity_tree.hpp"

namespace plum::dev {

namespace {

// Deleted entities wait here (with their subtrees) for an undo: outside every window, so
// nothing draws or lays them out.
flecs::entity holder(flecs::world world) {
  const flecs::entity found = world.lookup("plum-dev-deleted");
  return found.is_valid() ? found : world.entity("plum-dev-deleted");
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

// Puts `entity` under `parent` at `index` among its children (the end when past it).
void placeAt(flecs::entity entity, flecs::entity parent, int index) {
  if (entity.parent() != parent) {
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
  return entity.parent().id() == 0 || entity.has<NativeWindow>();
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
    placeAt(entity_, holder(entity_.world()), 0);
    markLayoutDirty(parent_);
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
    markLayoutDirty(entity_);
    ++writes_;
  }

 private:
  flecs::entity entity_;
  flecs::entity parent_;
  int index_;
  bool added_;
  int& writes_;
  std::vector<flecs::entity> disabled_;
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
    }
    markLayoutDirty(entity_);
    ++writes_;
  }

  flecs::entity entity_;
  Place from_;
  Place to_;
  int& writes_;
};

}  // namespace

bool isSetAside(flecs::entity entity) { return entity.is_valid() && entity.is_alive() && insideDeleted(entity); }

namespace {
// The menu's rows: index in the menu -> command (separators are -1).
constexpr std::array<int, 11> kMenuRows{static_cast<int>(TreeMenu::AddChild), -1,
                                        static_cast<int>(TreeMenu::Duplicate), static_cast<int>(TreeMenu::Copy),
                                        static_cast<int>(TreeMenu::Cut), static_cast<int>(TreeMenu::Paste), -1,
                                        static_cast<int>(TreeMenu::MoveUp), static_cast<int>(TreeMenu::MoveDown), -1,
                                        static_cast<int>(TreeMenu::Delete)};
constexpr std::array<const char*, 6> kNewNames{"Empty", "Box", "Text", "Row", "Column", "Button"};
}  // namespace

std::vector<MenuItem> treeMenuItems(flecs::entity selected, flecs::entity clipboard) {
  const bool movable = StructureEditor::canMove(selected);
  const bool holds = StructureEditor::canHoldChildren(selected);
  std::vector<MenuItem> kinds;
  for (const char* name : kNewNames) {
    kinds.push_back({.label = name, .enabled = holds});
  }
  const auto row = [](const char* label, bool enabled) { return MenuItem{.label = label, .enabled = enabled}; };
  return {MenuItem{.label = "Add child", .enabled = holds, .submenu = std::move(kinds)},
          MenuItem{.separator = true},
          row("Duplicate", movable),
          row("Copy", movable),
          row("Cut", movable),
          row("Paste", holds && StructureEditor::canMove(clipboard)),
          MenuItem{.separator = true},
          row("Move up", movable),
          row("Move down", movable),
          MenuItem{.separator = true},
          row("Delete", movable)};
}

std::optional<std::pair<TreeMenu, NewEntity>> treeMenuCommand(const std::vector<int>& path) {
  if (path.empty() || path.front() < 0 || path.front() >= static_cast<int>(kMenuRows.size()) ||
      kMenuRows[static_cast<std::size_t>(path.front())] < 0) {
    return std::nullopt;
  }
  const auto command = static_cast<TreeMenu>(kMenuRows[static_cast<std::size_t>(path.front())]);
  if (command != TreeMenu::AddChild) {
    return std::pair{command, NewEntity::Empty};
  }
  if (path.size() < 2 || path[1] < 0 || path[1] >= static_cast<int>(kNewNames.size())) {
    return std::nullopt;
  }
  return std::pair{command, static_cast<NewEntity>(path[1])};
}

bool StructureEditor::canMove(flecs::entity entity) {
  return entity.is_valid() && entity.is_alive() && !isRoot(entity) && !entity.has<WidgetPart>() &&
         !entity.has(flecs::Observer) && !insideDeleted(entity);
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
  ++writes_;
  history_.push("Add " + entityShortLabel(made),
                std::make_unique<Presence>(made, parent, indexIn(parent, made), true, writes_));
  return made;
}

flecs::entity StructureEditor::duplicate(flecs::entity entity) {
  if (!canMove(entity)) {
    return {};
  }
  const flecs::entity parent = entity.parent();
  const flecs::entity made = cloneSubtree(entity, parent);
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
  if (!canMove(source) || !canHoldChildren(parent)) {
    return {};
  }
  const flecs::entity made = cloneSubtree(source, parent);
  if (!made.is_valid()) {
    return {};
  }
  ++writes_;
  history_.push("Paste " + entityShortLabel(source),
                std::make_unique<Presence>(made, parent, indexIn(parent, made), true, writes_));
  return made;
}

bool StructureEditor::remove(flecs::entity entity) {
  if (!canMove(entity)) {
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
