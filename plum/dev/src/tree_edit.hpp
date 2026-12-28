// SPDX-License-Identifier: MPL-2.0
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
//
// Templates (plum/ecs/templates.hpp) are edited the same way: their entities are added,
// moved and deleted like the scene's, and every instance follows. Entities do not move
// between the scene and a template (copies do), and no template gets into itself. A deleted
// template is set aside like an entity; its instances stay as plain entities.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <flecs.h>

#include "plum/core/undo.hpp"
#include "plum/ecs/template_file.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/widgets.hpp"
#include "asset_browser.hpp"

namespace plum::dev {

/// The template whose entity `entity` is, itself for a root; invalid for the scene's.
[[nodiscard]] flecs::entity templateHolding(flecs::entity entity);
/// The name of the Inspector's own entity that holds the preview of a template.
inline constexpr const char* kPreviewName = "plum-dev-preview";
[[nodiscard]] bool isPreview(flecs::entity entity);
/// The instances of `templ` in the application, without the preview.
[[nodiscard]] std::vector<flecs::entity> applicationInstances(flecs::entity templ);

/// What "Add child" makes: its first items, then those of its submenus Controls and
/// Containers (tree_edit.cpp has the menu). Lists and tables are missing: their rows come
/// from code.
enum class NewEntity : std::uint8_t { Empty,
                                      Box,
                                      Text,
                                      Row,
                                      Column,
                                      Button,
                                      Checkbox,
                                      Switch,
                                      RadioButtons,
                                      Slider,
                                      NumberField,
                                      TextField,
                                      Dropdown,
                                      ColorPicker,
                                      ProgressBar,
                                      ScrollArea,
                                      Tabs,
                                      SplitPane };

class StructureEditor {
 public:
  /// `writes` is counted up for every change (the Inspector lays the application out again).
  StructureEditor(UndoStack& history, int& writes) : history_(history), writes_(writes) {}

  /// Whether `entity` may be deleted, moved, cut or copied: not a root of the tree (the
  /// application's root, a window), not a native window, not a widget's part.
  [[nodiscard]] static bool canMove(flecs::entity entity);
  /// Whether `entity` may be copied or duplicated: what may be moved, and templates.
  [[nodiscard]] static bool canCopy(flecs::entity entity);
  /// Whether entities may be added under `entity` (not a widget's part, not disabled).
  [[nodiscard]] static bool canHoldChildren(flecs::entity entity);
  /// Whether `entity` may go `place` of `target` (TreeView terms): allowed entities, not
  /// into its own subtree, Before/After only beside a target that is not a root, what an
  /// instance or a variant in a template has from its own only inside of that.
  [[nodiscard]] static bool canMoveTo(flecs::entity entity, flecs::entity target, TreeDropPlace place);

  /// A new entity of `kind` as the last child of `parent`; invalid when not allowed.
  flecs::entity add(flecs::entity parent, NewEntity kind);
  /// A copy of `entity` right after it; invalid when not allowed.
  flecs::entity duplicate(flecs::entity entity);
  /// A copy of `source` as the last child of `parent`; invalid when not allowed.
  flecs::entity paste(flecs::entity source, flecs::entity parent);
  /// Deletes `entity` (see above), also a template no other one uses; false when not allowed.
  bool remove(flecs::entity entity);
  /// Moves `entity` `place` of `target`; false when not allowed or nothing changes.
  bool move(flecs::entity entity, flecs::entity target, TreeDropPlace place);
  /// Moves `entity` one place up (-1) or down (+1) among its siblings that the tree shows
  /// (widget parts and event handlers are passed over); false at the end.
  bool step(flecs::entity entity, int direction);

  // The same for several entities (outermostInOrder(): in the order of the tree, none inside
  // another), as one undo step. All of them or none: the ...Problem() functions say what keeps
  // it from being done, "" for nothing.

  [[nodiscard]] static std::string copyProblem(std::span<const flecs::entity> entities);
  [[nodiscard]] static std::string removeProblem(std::span<const flecs::entity> entities);
  [[nodiscard]] static std::string pasteProblem(std::span<const flecs::entity> sources, flecs::entity parent);
  /// About leaving their places; moveProblem() is about where they go too.
  [[nodiscard]] static std::string placeProblem(std::span<const flecs::entity> entities);
  [[nodiscard]] static std::string moveProblem(std::span<const flecs::entity> entities, flecs::entity target, TreeDropPlace place);
  /// A copy of each right after it.
  std::vector<flecs::entity> duplicate(std::span<const flecs::entity> entities);
  std::vector<flecs::entity> paste(std::span<const flecs::entity> sources, flecs::entity parent);
  bool remove(std::span<const flecs::entity> entities);
  /// They keep their order and end up side by side.
  bool move(std::span<const flecs::entity> entities, flecs::entity target, TreeDropPlace place);
  /// Each past the next sibling that is not one of them; those at the end stay.
  bool step(std::span<const flecs::entity> entities, int direction);

  /// An instance of `templ` as the last child of `parent` (an entity of the scene or of a
  /// template); invalid when not allowed.
  flecs::entity addInstance(flecs::entity parent, flecs::entity templ);
  /// A new, empty template.
  flecs::entity addTemplate(const flecs::world& app);
  /// A template from `entity`'s subtree, whose first instance `entity` becomes; named after
  /// it. Invalid when not allowed.
  flecs::entity makeTemplate(flecs::entity entity);
  /// Whether variant() makes one from `entity`: a template, or an instance's root in the scene.
  [[nodiscard]] static bool canVary(flecs::entity entity);
  /// A new variant: of the template `entity`, or of the template of the instance `entity`,
  /// which takes its changes and becomes its first instance. Invalid when not allowed.
  flecs::entity variant(flecs::entity entity);
  /// Renames a template; false when the name cannot be used.
  bool rename(flecs::entity templ, const std::string& name);
  /// A new template group, not enabled, named "Group" or so.
  flecs::entity addGroup(const flecs::world& app);
  /// Enables a group as the program would, or takes that back; false when it is so already.
  bool enableGroup(flecs::entity group, bool enabled);
  /// False when the group has this priority.
  bool setGroupPriority(flecs::entity group, int priority);
  /// False when the name cannot be used.
  bool renameGroup(flecs::entity group, const std::string& name);
  /// The group's version of `templ` (any version of it): a variant of the regular one, or a
  /// copy of `templ` that follows nothing. Invalid when the group has one or there is no
  /// regular one.
  flecs::entity addVersion(flecs::entity group, flecs::entity templ, bool copy);
  /// Makes a group's version one for `group` too, or no longer; false when it cannot be: the
  /// group has another one, or it is its only group.
  bool setInGroup(flecs::entity version, flecs::entity group, bool in);
  /// The template that keeps `templ` from being deleted by using it, or an invalid entity. A
  /// group's version is used by none: without it the regular one is shown.
  /// `without`: templates that do not count.
  [[nodiscard]] static flecs::entity userOf(flecs::entity templ, std::span<const flecs::entity> without = {});
  /// Gives a field of an instance its template's value again; false when it has it.
  bool revert(flecs::entity entity, flecs::entity component, const std::string& field);

  /// Undoes what an instance or a variant does differently (changesOf()), as one step: gives
  /// fields their template's value, takes away what was added, brings back what was removed.
  /// False when nothing is left to undo.
  bool revert(const std::vector<TemplateChange>& changes);

  /// Passes something an instance or a variant does differently on to its template
  /// (applyChange()), as a step; false when it cannot be applied (applyProblem()).
  bool apply(const TemplateChange& change);
  /// All of `changes` as one step; returns those that could not be applied.
  std::vector<TemplateChange> apply(const std::vector<TemplateChange>& changes);

  /// Gives entities of templates a part name, as one step: the one that comes with it, else
  /// one after its text or what it is, which is free in every template that has the entity.
  /// Those that have a name keep it.
  void nameParts(const std::vector<UnnamedPart>& parts);

  /// Adds a component with its default value; false when the entity has it.
  bool addComponent(flecs::entity entity, flecs::entity component);
  /// Takes a component away; false when the entity has none.
  bool removeComponent(flecs::entity entity, flecs::entity component);
  /// The same for all of `entities` that lack it, or have it, as one step.
  bool addComponent(std::span<const flecs::entity> entities, flecs::entity component);
  bool removeComponent(std::span<const flecs::entity> entities, flecs::entity component);

  /// Whether `entity` can use a file of `kind`: an image anything, a font what has a text.
  [[nodiscard]] static bool canUseAsset(flecs::entity entity, AssetKind kind);
  /// Gives `entity` an image (its ImageVisual, added when it has none; an image shown in
  /// its own size takes the new one's) or its text a font, by the asset path; false when
  /// it cannot use it.
  bool useAsset(flecs::entity entity, AssetKind kind, const std::string& path);
  /// A new last child of `parent` that shows an image, at `position` (its center, in the
  /// parent's coordinates) unless layout places it; invalid when not allowed.
  flecs::entity addImage(flecs::entity parent, const std::string& path, glm::vec2 position);

 private:
  /// Puts what an instance moved where the template has it; false when it cannot go there.
  bool putBack(flecs::entity entity);
  /// The same for what an instance moved into `added`, which it has of its own.
  bool putBackFrom(flecs::entity added);

  UndoStack& history_;
  int& writes_;
};

/// Whether `entity`, one of a template, is there because the template it is an instance of
/// has it (a variant's base, a nested instance's template).
[[nodiscard]] bool isInherited(flecs::entity entity);
/// What to say when somebody tries to move it out of that instance or variant; else empty.
[[nodiscard]] std::string leavingProblem(flecs::entity entity, flecs::entity target, TreeDropPlace place);
/// Whether `entity`, one of a template, was added to an instance in it, or by a variant.
[[nodiscard]] bool isAddition(flecs::entity entity);
/// Whether `entity` was deleted by the Inspector and waits for an undo.
[[nodiscard]] bool isSetAside(flecs::entity entity);

/// The items of the trees' context menu, in the order StructureEditor's callers read
/// MenuChosen::path: Add child (submenu: the first kinds of NewEntity, then submenus with
/// the others), Add instance (submenu: the templates), Duplicate, Copy, Cut, Paste, Move up, Move down, Make template, Make
/// variant (New variant on a template), Edit template, Pin details, Pin render view, Delete (separators between groups).
enum class TreeMenu : std::uint8_t { AddChild,
                                     AddInstance,
                                     MakeTemplate,
                                     MakeVariant,
                                     EditTemplate,
                                     Duplicate,
                                     Copy,
                                     Cut,
                                     Paste,
                                     MoveUp,
                                     MoveDown,
                                     PinDetails,
                                     PinRender,
                                     Delete };
[[nodiscard]] std::vector<MenuItem> treeMenuItems(flecs::entity selected, flecs::entity clipboard);
/// The same for several entities: what can be done with all of them, enabled when it can be with
/// one (choosing it says what is in the way of the others).
[[nodiscard]] std::vector<MenuItem> treeMenuItemsForSeveral(std::span<const flecs::entity> selected);
/// The command of a chosen item's path; nullopt for none.
struct TreeCommand {
  TreeMenu command;
  NewEntity kind{NewEntity::Empty};  // Add child
  std::size_t index{0};              // Add instance: which of templatesOf()
};
[[nodiscard]] std::optional<TreeCommand> treeMenuCommand(const std::vector<int>& path);

}  // namespace plum::dev
