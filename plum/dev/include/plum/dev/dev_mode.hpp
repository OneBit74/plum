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
/// The Inspector's window: an entity in the Inspector's own world (not the application's),
/// or an invalid entity while dev mode is off or before the update that opens it.
[[nodiscard]] flecs::entity inspectorWindow(const UiSystem& ui);
/// Selects an entity of the application's world in the Inspector: its entity tree opens
/// the entity's ancestors and marks its row (its nearest listed ancestor's, when the
/// entity is a widget part or an observer the tree hides). An invalid entity clears the
/// selection. Kept while dev mode is off.
void select(UiSystem& ui, flecs::entity entity);
/// The entity selected in the Inspector (in the entity tree, or by select()); an invalid
/// entity when none is or it was deleted.
[[nodiscard]] flecs::entity selected(const UiSystem& ui);
/// The entity tree's TreeView: an entity in the Inspector's world (tests, tools), invalid
/// while dev mode is off. Its item keys are the ids of the application's entities.
[[nodiscard]] flecs::entity entityTree(const UiSystem& ui);
/// The tree of the Inspector's Templates panel (tests, tools), as entityTree(): select() with
/// an entity of a template shows it there. The render view then shows an instance of the
/// template, and what is edited is the template: every instance follows.
[[nodiscard]] flecs::entity templateTree(const UiSystem& ui);
/// The editor of a field in the Inspector's detail panel, which shows the selected entity:
/// an entity in the Inspector's world (tests, tools), invalid while the field is not shown.
/// `component` is the application's; `path` names the field as readField() does ("size.x"),
/// an optional's presence checkbox with "?" ("color?"). The editor is a NumberField,
/// Checkbox, Dropdown, TextField (strings; JSON for other types), ColorPicker, or a TextVisual
/// for computed components.
[[nodiscard]] flecs::entity detailEditor(const UiSystem& ui, flecs::entity component, std::string_view path);
/// Select mode (on whenever dev mode opens): clicks in the application's windows select
/// what is drawn there instead of reaching the application (a second click on the same
/// place selects the selection's parent), and the entity under the pointer is outlined.
/// Off, the application works and Alt+click selects. Ctrl+Shift+C (Cmd+Shift+C on a Mac)
/// toggles it while dev mode is on.
void setSelectMode(UiSystem& ui, bool on);
[[nodiscard]] bool selectMode(const UiSystem& ui);  // false while dev mode is off
/// The entity under the pointer in select mode (outlined in the application's window);
/// invalid when none is or select mode is off.
[[nodiscard]] flecs::entity hovered(const UiSystem& ui);
/// Where a handle of the selection is drawn (its center, in the coordinates of the
/// application's window that shows the selection; Move: the selection's center); nullopt
/// while dev mode is off, nothing is selected, or the selection has no such handle (a
/// window root has none, an entity a layout places cannot be moved). Tests and tools.
[[nodiscard]] std::optional<glm::vec2> handlePosition(const UiSystem& ui, Handle handle);
/// What the label beside the pointer says while a handle is dragged ("120 × 80", "45°"), in
/// the application's window or the render view; empty otherwise.
[[nodiscard]] std::string handleReadout(const UiSystem& ui);
/// The Inspector's render view: an entity and its subtree drawn on their own, fitted into a
/// panel below the detail panel (enlarged at most 4 times) over checkered squares that show
/// what is translucent, with the application's current layout. It shows the selected
/// entity (selected in the entity tree, the breadcrumb, the application or by select()).
/// The wheel over it pans it, Ctrl+wheel (Cmd+wheel on a Mac; a pinch in browsers) zooms
/// it about the pointer (1/32 to 64 times); then it keeps that view, with a "Fit" button
/// next to the zoom readout, until Fit or another entity shown fits it again. The entity
/// under the pointer is outlined in it as select mode outlines it in the application.
/// A click in it selects what is drawn there (on the same place again: the selection's
/// parent, up to the entity it shows; a press on a handle released where it went down
/// counts as a click) and keeps it showing the same entity ("Show the selection" then shows the
/// selection alone), and the selection's handles work there as in the application's windows (moving,
/// resizing, turning, the pivot; one undo step per drag); the fit stays while a handle is
/// dragged. The panel is an entity in the Inspector's world (tests, tools), invalid while
/// dev mode is off.
[[nodiscard]] flecs::entity renderView(const UiSystem& ui);
/// The transform from the application's window pixels to the Inspector window's pixels
/// that the render view last drew with; nullopt when it drew nothing (nothing selected,
/// hidden, nothing measurable drawn, dev mode off).
[[nodiscard]] std::optional<glm::mat3> renderViewTransform(const UiSystem& ui);
/// Where a handle of the selection is drawn in the render view (Inspector window pixels;
/// see handlePosition()); nullopt when the view does not show the selection or it has no
/// such handle.
[[nodiscard]] std::optional<glm::vec2> renderViewHandlePosition(const UiSystem& ui, Handle handle);
/// The entity under the pointer in the render view (outlined there); invalid when none is.
[[nodiscard]] flecs::entity renderViewHovered(const UiSystem& ui);
/// The Inspector's Assets panel: the files below the asset root of the application's image
/// and font caches (assetRoot()) as a tree, and a preview of the selected one: an image
/// fitted over checkered squares, a font as sample lines in several sizes (or a text typed
/// there). Selects `path` (relative to the root, '/' between folders; "" selects nothing)
/// and opens the folders around it; a path that does not exist is dropped when the panel
/// looks. Kept while dev mode is off, as is the user's selection.
void selectAsset(UiSystem& ui, std::string_view path);
/// The file or folder selected in the Assets panel; empty when none is.
[[nodiscard]] std::string selectedAsset(const UiSystem& ui);
/// The panel's TreeView and its preview pane: entities in the Inspector's world (tests,
/// tools), invalid while dev mode is off.
[[nodiscard]] flecs::entity assetTree(const UiSystem& ui);
[[nodiscard]] flecs::entity assetPreview(const UiSystem& ui);
/// The Inspector's Theme panel (tests, tools), in the Inspector's world, invalid while dev
/// mode is off: the Dropdown of the application's named themes, and the editor of a value
/// of the shown theme: a ColorPicker for a role ("Accent"), a NumberField for a size
/// ("windowRadius").
[[nodiscard]] flecs::entity themeList(const UiSystem& ui);
[[nodiscard]] flecs::entity themeEditor(const UiSystem& ui, std::string_view name);
/// The Inspector's undo stack: every edit it made to the application's world (detail panel
/// fields, added and removed components, drags of the selection's handles), as undo steps.
/// Null before dev tools are installed.
[[nodiscard]] UndoStack* undoStack(const UiSystem& ui);

#else

inline void install(UiSystem& /*ui*/, const DevToolsConfig& /*config*/ = {}) {}
inline void setEnabled(UiSystem& /*ui*/, bool /*enabled*/) {}
[[nodiscard]] inline bool isEnabled(const UiSystem& /*ui*/) { return false; }
[[nodiscard]] inline flecs::entity inspectorWindow(const UiSystem& /*ui*/) { return {}; }
inline void select(UiSystem& /*ui*/, flecs::entity /*entity*/) {}
[[nodiscard]] inline flecs::entity selected(const UiSystem& /*ui*/) { return {}; }
[[nodiscard]] inline flecs::entity entityTree(const UiSystem& /*ui*/) { return {}; }
[[nodiscard]] inline flecs::entity templateTree(const UiSystem& /*ui*/) { return {}; }
[[nodiscard]] inline flecs::entity detailEditor(const UiSystem& /*ui*/, flecs::entity /*component*/,
                                                std::string_view /*path*/) {
  return {};
}
[[nodiscard]] inline std::optional<glm::vec2> handlePosition(const UiSystem& /*ui*/, Handle /*handle*/) {
  return std::nullopt;
}
inline void selectAsset(UiSystem& /*ui*/, std::string_view /*path*/) {}
[[nodiscard]] inline std::string selectedAsset(const UiSystem& /*ui*/) { return {}; }
[[nodiscard]] inline flecs::entity assetTree(const UiSystem& /*ui*/) { return {}; }
[[nodiscard]] inline flecs::entity assetPreview(const UiSystem& /*ui*/) { return {}; }
[[nodiscard]] inline flecs::entity themeList(const UiSystem& /*ui*/) { return {}; }
[[nodiscard]] inline flecs::entity themeEditor(const UiSystem& /*ui*/, std::string_view /*name*/) { return {}; }
[[nodiscard]] inline UndoStack* undoStack(const UiSystem& /*ui*/) { return nullptr; }
[[nodiscard]] inline flecs::entity renderView(const UiSystem& /*ui*/) { return {}; }
[[nodiscard]] inline std::optional<glm::mat3> renderViewTransform(const UiSystem& /*ui*/) { return std::nullopt; }
[[nodiscard]] inline flecs::entity renderViewHovered(const UiSystem& /*ui*/) { return {}; }
[[nodiscard]] inline std::string handleReadout(const UiSystem& /*ui*/) { return {}; }
[[nodiscard]] inline std::optional<glm::vec2> renderViewHandlePosition(const UiSystem& /*ui*/, Handle /*handle*/) {
  return std::nullopt;
}
inline void setSelectMode(UiSystem& /*ui*/, bool /*on*/) {}
[[nodiscard]] inline bool selectMode(const UiSystem& /*ui*/) { return false; }
[[nodiscard]] inline flecs::entity hovered(const UiSystem& /*ui*/) { return {}; }

#endif

}  // namespace plum::dev
