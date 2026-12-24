// SPDX-License-Identifier: MPL-2.0
#pragma once

// Dev mode: the Inspector, a window of its own that looks into the application's UI
// (design: docs/design/dev-mode-and-templates.md).
//
//     plum::dev::install(ui, {.clipboard = clipboard});  // F12 toggles dev mode
//     plum::dev::setEnabled(ui, true);                   // or from code: opens the Inspector
//
// Dev tools exist in builds with the CMake option PLUM_DEV_TOOLS (on in the debug, gles and
// web presets). Without it every function here is an empty inline function and UiSystem has
// no dev hook, so the same application code builds and costs nothing.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/core/undo.hpp"

#include "plum/ecs/ui.hpp"
#include "plum/platform/clipboard.hpp"
#include "plum/platform/input.hpp"

namespace plum::dev {

/// Whether this build has dev tools (PLUM_DEV_TOOLS).
inline constexpr bool kAvailable = PLUM_DEV_TOOLS != 0;

/// The draw layer dev tools draw on when they draw into the application's window (the
/// Inspector as a window inside the page on the web; the selection's handles and the hover
/// outline, drawn into the application's windows after it). Above
/// everything the application draws, as long as the application keeps its own layers
/// below it.
inline constexpr std::uint8_t kDevLayer = 255;

/// The selection's handles in the application's window (design note, part H): the area
/// inside the outline moves the entity (select mode only, and only an entity no layout
/// places), the corners and edge middles resize an entity with a layout size (the values of
/// its LayoutItem's fixed and percent rules; fit and grow are never changed) and scale
/// anything else (Alt: always scale; Shift keeps the proportions), the round handle above
/// the top edge turns it about the pivot (Shift: 15-degree steps). The pivot dot starts at
/// the center of a free entity and can be dragged in select mode (it snaps to the handles
/// and the center); an entity a layout places turns about its origin.
enum class Handle : std::uint8_t {
  None,
  Move,
  TopLeft,
  Top,
  TopRight,
  Right,
  BottomRight,
  Bottom,
  BottomLeft,
  Left,
  Rotate,
  Pivot,
};

struct DevToolsConfig {
  /// Turns dev mode on and off when pressed in the main window or the Inspector (the
  /// application sees the key too). Key::Unknown: no key.
  Key toggleKey{Key::F12};
  /// For copy and paste in the Inspector's text fields (null: none).
  IClipboard* clipboard{nullptr};
};

#if PLUM_DEV_TOOLS

/// Connects dev tools to `ui`, with dev mode off: from now on the toggle key works. The
/// Inspector shares `ui`'s window system, main window, settings store (its keys start with
/// "plum-dev/") and screen-reader connection; call this after setting those up. A second
/// call changes the configuration only.
void install(UiSystem& ui, const DevToolsConfig& config = {});
/// Turns dev mode on (the Inspector opens in the next update) or off (it closes). Installs
/// dev tools with the default configuration if install() was not called.
void setEnabled(UiSystem& ui, bool enabled);
[[nodiscard]] bool isEnabled(const UiSystem& ui);
/// Selects an entity of the application's world in the Inspector: its entity tree opens
/// the entity's ancestors and marks its row (its nearest listed ancestor's, when the
/// entity is a widget part or an observer the tree hides). An invalid entity clears the
/// selection. Kept while dev mode is off.
void select(UiSystem& ui, flecs::entity entity);
/// The entity selected in the Inspector (in the entity tree, or by select()); an invalid
/// entity when none is or it was deleted.
[[nodiscard]] flecs::entity selected(const UiSystem& ui);
/// Select mode (on whenever dev mode opens): clicks in the application's windows select
/// what is drawn there instead of reaching the application (a second click on the same
/// place selects the selection's parent), and the entity under the pointer is outlined.
/// Off, the application works and Alt+click selects. Ctrl+Shift+C (Cmd+Shift+C on a Mac)
/// toggles it while dev mode is on.
void setSelectMode(UiSystem& ui, bool on);
[[nodiscard]] bool selectMode(const UiSystem& ui);  // false while dev mode is off
/// The Inspector's Assets panel: the files below the asset root of the application's image
/// and font caches (assetRoot()) as a tree, and a preview of the selected one: an image
/// fitted over checkered squares, a font as sample lines in several sizes (or a text typed
/// there). Selects `path` (relative to the root, '/' between folders; "" selects nothing)
/// and opens the folders around it; a path that does not exist is dropped when the panel
/// looks. Kept while dev mode is off, as is the user's selection.
void selectAsset(UiSystem& ui, std::string_view path);
/// The file or folder selected in the Assets panel; empty when none is.
[[nodiscard]] std::string selectedAsset(const UiSystem& ui);
/// The Inspector's undo stack: every edit it made to the application's world (detail panel
/// fields, added and removed components, drags of the selection's handles), as undo steps.
/// Null before dev tools are installed.
[[nodiscard]] UndoStack* undoStack(const UiSystem& ui);

#else

inline void install(UiSystem& /*ui*/, const DevToolsConfig& /*config*/ = {}) {}
inline void setEnabled(UiSystem& /*ui*/, bool /*enabled*/) {}
[[nodiscard]] inline bool isEnabled(const UiSystem& /*ui*/) { return false; }
inline void select(UiSystem& /*ui*/, flecs::entity /*entity*/) {}
[[nodiscard]] inline flecs::entity selected(const UiSystem& /*ui*/) { return {}; }
inline void selectAsset(UiSystem& /*ui*/, std::string_view /*path*/) {}
[[nodiscard]] inline std::string selectedAsset(const UiSystem& /*ui*/) { return {}; }
[[nodiscard]] inline UndoStack* undoStack(const UiSystem& /*ui*/) { return nullptr; }
inline void setSelectMode(UiSystem& /*ui*/, bool /*on*/) {}
[[nodiscard]] inline bool selectMode(const UiSystem& /*ui*/) { return false; }

#endif

}  // namespace plum::dev
