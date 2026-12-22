// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal: the view state of widgets that Persist keeps (persistence.hpp lists what and
// under which keys). persistence.cpp does the rest: windows, positions, scrolling, texts.

#include <string>
#include <string_view>

#include <flecs.h>

#include "plum/ecs/persistence.hpp"

namespace plum::detail {

/// The store's key for `part` of what `persist` keeps (persistence.cpp).
std::string persistKey(const Persist& persist, std::string_view part);

/// Applies what is saved of the entity's Tabs, DockSpace, SplitPane or ResizeHandle, if it
/// has one; and writes it.
void restoreWidget(flecs::entity entity, const Persist& persist, const SettingsStore& store);
void saveWidget(flecs::entity entity, const Persist& persist, SettingsStore& store);

/// Whether it is a ResizeHandle: it sits at its target's corner, its position is not its own.
bool isResizeGrip(flecs::entity entity);

}  // namespace plum::detail
