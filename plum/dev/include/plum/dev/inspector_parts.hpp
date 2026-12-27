// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/dev/dev_mode.hpp"

// What the Inspector is made of, for tests and tools that drive it. No compatibility promise:
// it changes with the Inspector. Without PLUM_DEV_TOOLS everything here is empty.

namespace plum::dev {

enum class PinKind : std::uint8_t { Details,
                                    Render };
struct PinnedPanel {
  flecs::entity entity{};  // of the application's world
  PinKind kind{PinKind::Details};
  flecs::entity page{};
};

#if PLUM_DEV_TOOLS

/// The Inspector's window: an entity in the Inspector's own world (not the application's),
/// or an invalid entity while dev mode is off or before the update that opens it.
[[nodiscard]] flecs::entity inspectorWindow(const UiSystem& ui);
/// The entity tree's TreeView: an entity in the Inspector's world (tests, tools), invalid
/// while dev mode is off. Its item keys are the ids of the application's entities.
[[nodiscard]] flecs::entity entityTree(const UiSystem& ui);
/// Selects several entities, all of the scene or all of one template; the first is the current
/// one, which selected() is.
void selectSeveral(UiSystem& ui, const std::vector<flecs::entity>& entities);
/// All selected entities, the current one first.
[[nodiscard]] std::vector<flecs::entity> selectedAll(const UiSystem& ui);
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
/// `pinned`: in the panel pinned on that entity instead (see pin()).
[[nodiscard]] flecs::entity detailEditor(const UiSystem& ui, flecs::entity component, std::string_view path,
                                         flecs::entity pinned = {});
/// The note beside a field of the detail panel that something else counts instead of it
/// ("Accent (Themed.box)"), a button in the Inspector's world; invalid where the field counts.
[[nodiscard]] flecs::entity overrideNote(const UiSystem& ui, flecs::entity component, std::string_view field);
/// Opens a detail panel or a render view that stays on `entity` whatever is selected (as the
/// button Pin does), or brings the one there is to the front; a render view of an entity of a
/// template shows the whole template. unpin() closes it. Both happen in the next update, and only
/// while dev mode is on.
void pin(UiSystem& ui, flecs::entity entity, PinKind kind);
void unpin(UiSystem& ui, flecs::entity entity, PinKind kind);
/// The pinned panels in the order they were made; `page`: the tab's, in the Inspector's world
/// (invalid while dev mode is off).
[[nodiscard]] std::vector<PinnedPanel> pinned(const UiSystem& ui);
/// The entity under the pointer in select mode (outlined in the application's window);
/// invalid when none is or select mode is off.
[[nodiscard]] flecs::entity hovered(const UiSystem& ui);
/// Where a handle of the selection (of a template: of the instance chosen in the detail
/// panel's list) is drawn (its center, in the coordinates of the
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
/// hidden, nothing measurable drawn, dev mode off). `pinned`: of the view pinned on that entity.
[[nodiscard]] std::optional<glm::mat3> renderViewTransform(const UiSystem& ui, flecs::entity pinned = {});
/// Where a handle of the selection is drawn in the render view (Inspector window pixels;
/// see handlePosition()); nullopt when the view does not show the selection or it has no
/// such handle.
[[nodiscard]] std::optional<glm::vec2> renderViewHandlePosition(const UiSystem& ui, Handle handle,
                                                                flecs::entity pinned = {});
/// The entity under the pointer in a render view (outlined there); invalid when none is.
[[nodiscard]] flecs::entity renderViewHovered(const UiSystem& ui);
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

#else

[[nodiscard]] inline flecs::entity inspectorWindow(const UiSystem& /*ui*/) { return {}; }
[[nodiscard]] inline flecs::entity entityTree(const UiSystem& /*ui*/) { return {}; }
inline void selectSeveral(UiSystem& /*ui*/, const std::vector<flecs::entity>& /*entities*/) {}
[[nodiscard]] inline std::vector<flecs::entity> selectedAll(const UiSystem& /*ui*/) { return {}; }
[[nodiscard]] inline flecs::entity templateTree(const UiSystem& /*ui*/) { return {}; }
[[nodiscard]] inline flecs::entity detailEditor(const UiSystem& /*ui*/, flecs::entity /*component*/,
                                                std::string_view /*path*/, flecs::entity /*pinned*/ = {}) {
  return {};
}
[[nodiscard]] inline flecs::entity overrideNote(const UiSystem& /*ui*/, flecs::entity /*component*/, std::string_view /*field*/) {
  return {};
}
inline void pin(UiSystem& /*ui*/, flecs::entity /*entity*/, PinKind /*kind*/) {}
inline void unpin(UiSystem& /*ui*/, flecs::entity /*entity*/, PinKind /*kind*/) {}
[[nodiscard]] inline std::vector<PinnedPanel> pinned(const UiSystem& /*ui*/) { return {}; }
[[nodiscard]] inline std::optional<glm::vec2> handlePosition(const UiSystem& /*ui*/, Handle /*handle*/) {
  return std::nullopt;
}
[[nodiscard]] inline flecs::entity assetTree(const UiSystem& /*ui*/) { return {}; }
[[nodiscard]] inline flecs::entity assetPreview(const UiSystem& /*ui*/) { return {}; }
[[nodiscard]] inline flecs::entity themeList(const UiSystem& /*ui*/) { return {}; }
[[nodiscard]] inline flecs::entity themeEditor(const UiSystem& /*ui*/, std::string_view /*name*/) { return {}; }
[[nodiscard]] inline flecs::entity renderView(const UiSystem& /*ui*/) { return {}; }
[[nodiscard]] inline std::optional<glm::mat3> renderViewTransform(const UiSystem& /*ui*/, flecs::entity /*pinned*/ = {}) { return std::nullopt; }
[[nodiscard]] inline flecs::entity renderViewHovered(const UiSystem& /*ui*/) { return {}; }
[[nodiscard]] inline std::string handleReadout(const UiSystem& /*ui*/) { return {}; }
[[nodiscard]] inline std::optional<glm::vec2> renderViewHandlePosition(const UiSystem& /*ui*/, Handle /*handle*/,
                                                                       flecs::entity /*pinned*/ = {}) {
  return std::nullopt;
}
[[nodiscard]] inline flecs::entity hovered(const UiSystem& /*ui*/) { return {}; }

#endif

}  // namespace plum::dev
