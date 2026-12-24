// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <string>
#include <string_view>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/platform/window.hpp"
#include "plum/settings/settings_store.hpp"

namespace plum {

/// Keeps the entity's view state between runs, in the SettingsStore given to
/// UiSystem::setSettings, under keys starting with `key` (choose one per entity, stable
/// across versions: "gallery/tabs"). What is kept depends on what the entity is:
///
/// - NativeWindow: `key/position`, `key/size` (screen coordinates, logical pixels),
///   `key/maximized`, `key/fullscreen`; applied before its OS window is made, so it opens in
///   place. While maximized or in full screen the place and size it returns to stay saved.
/// - Any other entity layout does not place (a makeWindow window, a Floating panel):
///   `key/position`, its Transform2D position; kept inside the main window when restored.
/// - ScrollContainer: `key/scroll`, its offset. Restored once the content is laid out and
///   large enough to scroll that far (a list filled later), in the frame that lays it out;
///   after kScrollWaitSeconds without that, as far as the content allows then. Given up
///   when the user or code scrolls first.
/// - Tabs: `key/selected` (the selected tab's key: Tabs::keys, else its label) and, when
///   reorderable or detachable, `key/order` (the keys in order). Matched by key: tabs not
///   saved keep their order after the others, saved keys that are gone are ignored. Detachable tabs also keep
///   the windows their tabs were torn off into (`key/detached/...`: labels, selection,
///   place, size) and tear them off again when restored; tabs saved in this bar's order
///   that the code built into another detachable bar of the same group are moved here.
///   With Tabs::rememberClosed also `key/closed`, the keys of the tabs the user closed: they
///   are closed again (ClosedTabs says how to open them).
/// - TextField: `key/text`, what was typed (a draft kept across a restart; no TextChanged
///   is emitted when it is restored). Never for password fields.
/// - ResizeHandle: `key/size`, the size its target was dragged to (a fixed LayoutItem size
///   along the handle's axes).
/// - SplitPane: `key/ratios`, the panes' shares (once a divider was moved or they were set).
/// - DockSpace: `key/layout`, its tree (splits with their shares, stacks with their tabs'
///   keys and selection). Restored around the tabs the application built, matched by key
///   (Tabs::keys, else labels): tabs not saved join the stack of a tab they were built beside (else the first stack), saved ones that are
///   gone are skipped. Windows torn off its stacks are not kept.
///   With DockSpace::rememberClosed also `key/closed`, as for Tabs.
///
/// An entity is restored in the first update after it gets Persist (before anything is
/// laid out or drawn) and saved at the end of every update after that. A key belongs to
/// one entity: when a second one with the same key is restored, a warning is printed (they
/// would overwrite each other's saved state).
struct Persist {
  std::string key;
};

/// Tag added by the engine once a Persist entity's saved state was applied.
struct PersistRestored {};

/// On a ScrollContainer whose saved offset waits for its content (written by the engine):
/// `offset` is the saved offset, `shown` the offset when it started waiting, `since` the
/// update's seconds then (negative: not yet known).
struct PendingScroll {
  glm::vec2 offset{0.0F};
  glm::vec2 shown{0.0F};
  double since{-1.0};
};

/// How long a saved scroll offset waits for content long enough to reach it.
inline constexpr float kScrollWaitSeconds = 2.0F;

void registerPersistenceComponents(const flecs::world& world);

/// `config` with the position and size saved under `key` (by UiSystem::setSettings for the
/// main window), for the WindowConfig a program opens its main window with:
///
///     .registerProvider([](SettingsStore* store) {
///       return restoredWindowConfig(*store, "window/main", {.title = "My app", .width = 1280, .height = 720});
///     })
[[nodiscard]] WindowConfig restoredWindowConfig(const SettingsStore& store, std::string_view key, WindowConfig config);
/// Saves `window`'s position, size, maximized and full-screen state under `key` (skipped
/// while it cannot be seen; position and size also while maximized or in full screen).
/// `placed`: IWindowSystem::placesWindows(); without, a position saved before stays.
void saveWindowGeometry(const IWindow& window, SettingsStore& store, std::string_view key, bool placed = true);

// The steps UiSystem::update runs with settings (see there).

/// Applies the saved state of Persist entities not restored yet. `mainRoot` and
/// `mainViewport`: the main window's root and size (restored positions stay inside it).
void restorePersisted(const flecs::world& world, const SettingsStore& store, flecs::entity mainRoot, glm::vec2 mainViewport);
/// Applies the pending scroll offsets whose content is now large enough, or whose wait
/// (kScrollWaitSeconds from `seconds` of the update that first saw them) is over; returns
/// whether any was applied (their containers need layout again).
bool applyPendingScrolls(const flecs::world& world, double seconds);
/// Writes the view state of every restored Persist entity into `store`.
void savePersisted(const flecs::world& world, SettingsStore& store);

}  // namespace plum
