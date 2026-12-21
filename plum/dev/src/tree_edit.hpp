#pragma once

// The Inspector's structure editing (design note, part E): adding entities to the
// application's tree, deleting, duplicating, copying, cutting and pasting them, and moving
// them under other parents or among their siblings. Every change is an undo step.
//
// Deleting keeps the entity: it moves, with its subtree, under a holder outside the scene
// and is disabled there (flecs' Disabled, so queries and observers skip it), so undo
// brings it back with everything on it, also its event handlers. Copies have no event
// handlers (cloneSubtree). Moves keep the entity's own Transform2D (local), not where it
// was on screen.

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <flecs.h>

#include "plum/core/undo.hpp"
#include "plum/ecs/widgets.hpp"

namespace plum::dev {

/// What "Add child" makes.
enum class NewEntity : std::uint8_t { Empty, Box, Text, Row, Column, Button };

class StructureEditor {
 public:
  /// `writes` is counted up for every change (the Inspector lays the application out again).
  StructureEditor(UndoStack& history, int& writes) : history_(history), writes_(writes) {}

  /// Whether `entity` may be deleted, moved, cut or copied: not a root of the tree (the
  /// application's root, a window), not a native window, not a widget's part.
  [[nodiscard]] static bool canMove(flecs::entity entity);
  /// Whether entities may be added under `entity` (not a widget's part, not disabled).
  [[nodiscard]] static bool canHoldChildren(flecs::entity entity);
  /// Whether `entity` may go `place` of `target` (TreeView terms): allowed entities, not
  /// into its own subtree, Before/After only beside a target that is not a root.
  [[nodiscard]] static bool canMoveTo(flecs::entity entity, flecs::entity target, TreeDropPlace place);

  /// A new entity of `kind` as the last child of `parent`; invalid when not allowed.
  flecs::entity add(flecs::entity parent, NewEntity kind);
  /// A copy of `entity` right after it; invalid when not allowed.
  flecs::entity duplicate(flecs::entity entity);
  /// A copy of `source` as the last child of `parent`; invalid when not allowed.
  flecs::entity paste(flecs::entity source, flecs::entity parent);
  /// Deletes `entity` (see above); false when not allowed.
  bool remove(flecs::entity entity);
  /// Moves `entity` `place` of `target`; false when not allowed or nothing changes.
  bool move(flecs::entity entity, flecs::entity target, TreeDropPlace place);
  /// Moves `entity` one place up (-1) or down (+1) among its siblings that the tree shows
  /// (widget parts and event handlers are passed over); false at the end.
  bool step(flecs::entity entity, int direction);

 private:
  UndoStack& history_;
  int& writes_;
};

/// Whether `entity` was deleted by the Inspector and waits for an undo.
[[nodiscard]] bool isSetAside(flecs::entity entity);

/// The items of the entity tree's context menu, in the order StructureEditor's callers
/// read MenuChosen::path: Add child (submenu in NewEntity's order), Duplicate, Copy, Cut,
/// Paste, Move up, Move down, Delete (separators between groups).
enum class TreeMenu : std::uint8_t { AddChild, Duplicate, Copy, Cut, Paste, MoveUp, MoveDown, Delete };
[[nodiscard]] std::vector<MenuItem> treeMenuItems(flecs::entity selected, flecs::entity clipboard);
/// The command of a chosen item's path, with the kind for Add child; nullopt for none.
[[nodiscard]] std::optional<std::pair<TreeMenu, NewEntity>> treeMenuCommand(const std::vector<int>& path);

}  // namespace plum::dev
