// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal to the menus: what context_menu.cpp (an open menu with its submenus) and
// menu_bar.cpp (a row of titles that each open one, and the system's menu bar) share.

#include <optional>
#include <utility>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/ecs/focus.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/platform/menu.hpp"

namespace plum::detail {

// context_menu.cpp

/// On a popup of a ContextMenu: the items its rows were made from.
struct ContextMenuRows {
  std::vector<MenuItem> items{};
};
/// Whether an open popup of `before` shows `after` too, but for what is updated in place.
bool sameRows(const std::vector<MenuItem>& before, const std::vector<MenuItem>& after);
/// Closes an open menu in the next widget pass; `restoreFocus`: focus goes back to where it was.
void closeMenu(flecs::entity menu, bool restoreFocus);
/// The next item from `from` in `step` direction (wrapping) that can be highlighted, or -1.
int nextEnabledItem(const std::vector<MenuItem>* items, int from, int step);
/// What has the focus in the window of `e` (invalid: nothing).
flecs::entity focusedInWindowOf(flecs::entity e);
/// The keys of an open menu.
void onMenuKey(flecs::entity menu, KeyInput& input);

// menu_bar.cpp

/// An item was chosen in the window: `path` in the menus of `owner` (a ContextMenu, or a title
/// of a MenuBar). Edit commands go to `focused` as the key they are (invalid: to the window);
/// everything else, and what nothing there used, is MenuChosen on the ContextMenu or MenuBar.
void menuItemChosen(flecs::entity owner, const MenuItem& item, std::vector<int> path, flecs::entity focused);
/// Moves from the open menu of a MenuBar's title to a neighbour's; false: `menu` is no title.
bool openNeighbour(flecs::entity menu, int step);
/// The open menu beside `menu` in its MenuBar (invalid: none).
flecs::entity openMenuInBarOf(flecs::entity menu);
/// Where a title's menu opens: below it, or with its bottom at the second point (window
/// pixels). Unset: `menu` is no title.
std::optional<std::pair<glm::vec2, glm::vec2>> menuBarAnchor(flecs::entity menu);

}  // namespace plum::detail
