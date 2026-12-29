// SPDX-License-Identifier: MPL-2.0
#pragma once

// The Inspector's entity tree (design note, part E): the application world's entities as
// TreeView items, built from the world each frame for the expanded entities only.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <flecs.h>

#include "plum/ecs/selection.hpp"
#include "plum/ecs/widgets.hpp"
#include "selection_trail.hpp"

namespace plum::dev {

/// What the entity tree shows.
struct EntityTreeFilter {
  /// Entities with WidgetPart. Hidden ones are left out with their parts, but the
  /// application's entities inside them (a detached tab's page) move up to the nearest
  /// shown ancestor.
  bool widgetParts{false};
  /// flecs observers and systems (an entity's `observe` handlers are its children), with
  /// their subtrees.
  bool internals{false};
  /// Case-insensitive part of a label: only matching entities and their ancestors are
  /// listed, all of them, whether expanded or not. Empty: no filtering.
  std::string text{};
};

/// What a tree row's icon says an entity is: the place in entityIcons(). `Control`: any
/// widget but a button.
enum class EntityIcon : std::uint8_t { Window, Button, Control, Text, Image, Path, Box };

/// For TreeView::icons of a tree with entityTreeItems(): one per EntityIcon, in its order.
[[nodiscard]] std::vector<TreeIcon> entityIcons();

/// The icon of an entity that is a window or a widget, or draws something (a container with
/// a background: a box); nullopt for one that shows nothing itself.
[[nodiscard]] std::optional<EntityIcon> entityIcon(flecs::entity entity);

/// One line for an entity: the name of its part of a template (`cover: `) and its own name if it
/// has them, what it is (`Button`, `Text`, `Column`, `Window`...; the most telling component),
/// its text in quotes where it has one (a row, a column or a grid without a name: the first
/// directly inside it), and its index as `#123`.
[[nodiscard]] std::string entityLabel(flecs::entity entity);
/// A short name for undo steps: the entity's name if it has one, else what it is
/// (`Button`, `Column`...).
[[nodiscard]] std::string entityShortLabel(flecs::entity entity);
/// The most telling short name, for breadcrumbs, tabs and captions: the entity's name, else its
/// part's, else the template it was made from (`<Card>`), else what it is.
[[nodiscard]] std::string crumbLabel(flecs::entity entity);

/// A template's name, a version's with its groups before it: `Medieval / Button`.
[[nodiscard]] std::string templateLabel(flecs::entity templ);
/// `<Card> ` for an entity made from the template Card (an instance's root), else empty.
[[nodiscard]] std::string instanceMark(flecs::entity entity);

/// The items for `roots` and their shown descendants, depth first: children of the
/// entities in `expanded` are listed, collapsed entities with shown children get
/// `hasChildren`. Keys are the entities' ids, labels entityLabel() with instanceMark() before what it is, icons
/// those of entityIcon(). With a filter text, every match and its
/// ancestors are listed instead (expand those with children to see them).
[[nodiscard]] std::vector<TreeItem> entityTreeItems(std::span<const flecs::entity> roots,
                                                    std::span<const std::uint64_t> expanded,
                                                    const EntityTreeFilter& filter);

/// Where `entity` is in the tree: itself, or its nearest ancestor that is listed when the
/// entity itself is hidden (a widget part, an observer); an invalid entity when it lies
/// outside `roots`.
[[nodiscard]] flecs::entity shownInTree(flecs::entity entity, std::span<const flecs::entity> roots,
                                        const EntityTreeFilter& filter);

/// What to select in `view`, a tree of `roots`, so that it shows `selected`: each where it is
/// shown (shownInTree()), without those outside the roots. nullopt when that is selected in it
/// already: its current row, where the keyboard is, stays.
[[nodiscard]] std::optional<ItemSelection> selectionToShow(const TreeView& view, const Selection& selected,
                                                           std::span<const flecs::entity> roots, const EntityTreeFilter& filter);
/// Gives `tree` (a TreeView) the items, the expanded keys and, unless nullopt, the selection;
/// nothing is written when it has them.
void showItems(flecs::entity tree, std::vector<TreeItem> items, std::vector<std::uint64_t> expanded,
               std::optional<ItemSelection> selection);

/// `entities` as the tree lists them from the top down, without those inside another of them.
[[nodiscard]] std::vector<flecs::entity> outermostInOrder(std::span<const flecs::entity> entities);

}  // namespace plum::dev
