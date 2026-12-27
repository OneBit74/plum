// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal: MenuBar (menu_bar.cpp) for widgets.cpp and UiSystem.

#include <span>

#include <flecs.h>

#include "plum/platform/menu.hpp"
#include "plum/render/renderer.hpp"

namespace plum::detail {

struct MenuBarReady {};

void registerMenuBar(const flecs::world& world);
void setUpMenuBar(flecs::entity bar);
void updateMenuBar(flecs::entity bar, const IRenderer& renderer);

// The system's menu bar, once per frame each.

/// Which bars it stands for: the first of each window, unless it is to be in the window or is
/// not shown; none without one (`available`). `windows`: the scenes of the windows, the main one first; `focused`: the one with
/// the keyboard (invalid: none). Before layout.
void placeMenuBars(const flecs::world& world, bool available, std::span<const flecs::entity> windows,
                   flecs::entity focused);
/// Delivers what was chosen there. `blocked`: the program is behind a modal window. Whether
/// there was anything.
bool applySystemMenuChoices(const flecs::world& world, ISystemMenu& system, bool blocked);
/// Sends what changed.
void sendSystemMenu(const flecs::world& world, ISystemMenu& system, bool blocked);
/// Whether a Quit item was chosen that the program did not handle, and clears that.
bool takeQuitChosen(const flecs::world& world);

}  // namespace plum::detail
