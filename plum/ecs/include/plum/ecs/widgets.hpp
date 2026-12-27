// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/linked.hpp"
#include "plum/ecs/selection.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/platform/menu.hpp"
#include "plum/render/path.hpp"
#include "plum/render/renderer.hpp"

namespace plum {

/// Sample widgets built from the engine's components (layout, Draggable, DropTarget,
/// InteractiveColors). Call updateWidgets() once per frame after updateLayout() and before
/// updateWorldTransforms(); it sets new widgets up (their parts, components and observers)
/// and places their parts.

/// On a LayoutContainer: its laid-out children can be reordered by drag and drop. Each
/// child gets Draggable{dropKind = kind} and DropTarget{accepts = kind}; dropping one on
/// another puts it before or after that one (by which half of it the pointer is over,
/// along the container's direction) and emits Reordered on the container. Children added
/// later are picked up too. A dragged child keeps its slot and draws above the others.
struct ReorderableChildren {
  std::string kind{"reorder"};
};
/// Emitted on a ReorderableChildren container after `moved` changed place.
struct Reordered {
  flecs::entity moved;
};

/// A grip that resizes `target` (invalid: its parent) by dragging. It sits at the target's
/// bottom-right corner (a child of the target, `size` pixels square; a BoxVisual is added
/// if it has none) and sets the target's LayoutItem to fixed sizes along the enabled axes,
/// never below the target's content minimum (LayoutRect::contentMin) or `min`, nor above
/// `max`. Adds Draggable.
struct ResizeHandle {
  flecs::entity target{};
  bool horizontal{true};
  bool vertical{false};
  glm::vec2 min{0.0F};
  glm::vec2 max{std::numeric_limits<float>::infinity()};
  float size{12.0F};
};

/// A horizontal slider. The entity is the track: give it a LayoutItem (e.g. grow x fixed
/// 6); it gets a BoxVisual in `trackColor` if it has none, and a knob child. Drag the knob
/// or click the track; `value` stays within [min, max] (snapped to `step` when > 0), and
/// each change emits ValueChanged on the slider.
struct Slider {
  float value{0.5F};
  float min{0.0F};
  float max{1.0F};
  float step{0.0F};
  float knobSize{14.0F};
  std::optional<glm::vec4> trackColor{};  // unset: the theme's Field color
  std::optional<glm::vec4> knobColor{};   // unset: the theme's Accent color
};
/// Tag of a slider's knob (created by updateWidgets).
struct SliderKnob {};
/// Emitted on a Slider when the user changed its value.
struct ValueChanged {
  double value{};
};

/// A caption in a dropdown's list, shown above option `first`.
struct DropdownGroup {
  std::string label{};
  int first{0};

  friend bool operator==(const DropdownGroup&, const DropdownGroup&) = default;
};

/// A dropdown selection. The entity is the closed control: give it a LayoutItem; it gets a
/// row layout with the selected option (or `placeholder`) and an arrow, a background,
/// state colors and focus (unless it has them). Clicking it (or Enter/Space while
/// focused) opens a popup list below it: a window (StackingContext) in front of all others,
/// attached to the scene's top entity so no panel or scroll list clips it, scrolling when
/// there are more than `maxVisible` options. Choosing an option emits SelectionChanged and
/// closes it; so do Escape and clicking or tabbing anywhere else (the dropdown keeps
/// focus while open; presses on the popup do not take it, see KeepsFocus), and when the
/// dropdown is hidden. Up/Down move the highlight while open and change the selection
/// directly while closed; typing jumps to the first option starting with the typed
/// letters (within a second of each other). The selected option has a check mark.
struct Dropdown {
  std::vector<std::string> options{};
  int selected{-1};  // index into options; -1: none (shows the placeholder)
  std::vector<int> disabled{};          // options that are dim and cannot be chosen
  std::vector<DropdownGroup> groups{};  // captions between the options
  /// Multi-select: a click (or Enter/Space) toggles an option in `chosen` and the list
  /// stays open; each toggle emits SelectionChanged with that option. The control shows
  /// the chosen option, or "N selected". `selected` is not used.
  bool multiple{false};
  std::vector<int> chosen{};  // multiple: the chosen options, ascending
  std::string placeholder{"Select"};
  float textSize{0.0F};  // pixels per em; 0: the theme's textSize
  int maxVisible{6};
  // Colors; unset ones come from the theme (Raised, Surface, Text, Accent).
  std::optional<glm::vec4> color{};  // the closed control
  std::optional<glm::vec4> popupColor{};
  std::optional<glm::vec4> textColor{};
  std::optional<glm::vec4> highlightColor{};
};

/// The list of a Dropdown: open or not, and its parts. Added with the Dropdown and kept by it,
/// so it survives `set<Dropdown>(...)`; set `open` (and call `modified`) to open or close it.
struct DropdownState {
  bool open{false};
  int highlighted{-1};
  flecs::entity popup{};
  flecs::entity label{};
  std::string search{};     // type-to-search letters so far
  double lastTyped{-1.0};   // seconds (steady clock) of the last letter
};
/// Emitted on a Dropdown or a RadioGroup when the user chose another option.
struct SelectionChanged {
  int index{-1};
};
/// On a dropdown's popup window (`owner` is the dropdown) and on its option rows.
struct DropdownPopup {
  flecs::entity owner;
};
struct DropdownOption {
  int index{};
};

/// A color picker: a saturation/value field (drag in it), a hue bar, an optional alpha
/// bar, a swatch and a hex field ("#RRGGBB" or "#RRGGBBAA"; Enter or a valid entry applies
/// it). The entity gets a column layout (unless it has one) holding these parts; give it
/// a LayoutItem (fit is fine). `color` is straight RGBA; set it to change the picker from
/// code. Each change by the user emits ColorChanged. The hue survives grey and black
/// (where RGB has none), so dragging through them does not lose it.
struct ColorPicker {
  glm::vec4 color{0.36F, 0.42F, 0.95F, 1.0F};
  bool alpha{true};     // show the alpha bar and use #RRGGBBAA
  float size{160.0F};   // width of the field and bars, height of the field
};

/// The hue a ColorPicker keeps where RGB has none, and its parts. Added with the ColorPicker
/// and kept by it: read it, do not set it.
struct ColorPickerState {
  glm::vec3 hsv{0.0F};
  glm::vec4 shown{-1.0F};  // the color the parts show (to notice changes from code)
  flecs::entity field{}, fieldMarker{}, hueBar{}, hueMarker{}, alphaBar{}, alphaFill{}, alphaMarker{}, swatch{}, hex{};
  flecs::entity entry{};  // the row of swatch and hex
};
/// Emitted on a ColorPicker when the user changed its color.
struct ColorChanged {
  glm::vec4 color{};
};

/// HSV (all in [0, 1]; hue 0 = red, wrapping) to RGB and back; rgbToHsv gives hue 0 for greys.
[[nodiscard]] glm::vec3 hsvToRgb(glm::vec3 hsv);
[[nodiscard]] glm::vec3 rgbToHsv(glm::vec3 rgb);
/// "#RRGGBB", or "#RRGGBBAA" with `withAlpha`.
[[nodiscard]] std::string colorToHex(glm::vec4 color, bool withAlpha);
/// Parses "#RGB", "#RRGGBB" or "#RRGGBBAA" (the # is optional); nullopt otherwise.
[[nodiscard]] std::optional<glm::vec4> colorFromHex(std::string_view text);

// --- Choices: checkbox, toggle switch, radio group ---

/// Emitted on a Checkbox or ToggleSwitch when the user changed it.
struct Toggled {
  bool on{};
};

/// A checkbox with a label. The entity is the control (a row: a box with a check mark, then
/// the label); it is Interactive and Focusable: a click, Enter or Space toggles it and emits
/// Toggled. Set `checked` to change it from code. Colors and corners come from the theme
/// (Field box with a Border outline; Accent with a white mark when checked).
struct Checkbox {
  bool checked{false};
  std::string label{};
  float textSize{0.0F};  // pixels per em; 0: the theme's textSize
};

/// An on/off switch with a label: a pill-shaped track (theme Border off, Accent on) with a
/// round knob, then the label. Works like Checkbox (Toggled; set `on` from code). The knob
/// slides to its side in 0.15 s on the animation clock (updateAnimations()); without a
/// clock, while hidden and when it first appears, it jumps.
struct ToggleSwitch {
  bool on{false};
  std::string label{};
  float textSize{0.0F};  // pixels per em; 0: the theme's textSize
};

/// One choice out of `options`: a row per option (a round mark, then its text), laid out
/// along `direction` (unless the entity has its own LayoutContainer). Each row is
/// Interactive and Focusable (a click, Enter or Space chooses) and has RadioOption{index};
/// choosing emits SelectionChanged{index} on the group. The group is one Tab stop (the
/// chosen row, else the first; the others are OutOfTabOrder); arrow keys on a focused row
/// choose the previous (Up/Left) or next (Down/Right) option, wrapping, and move focus
/// along. Set `selected` to change it from code; changing `options` rebuilds the rows.
struct RadioGroup {
  std::vector<std::string> options{};
  int selected{-1};  // index into options; -1: none
  LayoutDirection direction{LayoutDirection::Column};
  float textSize{0.0F};  // pixels per em; 0: the theme's textSize
};

/// On each row of a RadioGroup.
struct RadioOption {
  int index{};
};

// --- Tabs ---

/// Tabs over pages. The entity becomes a column (unless it has a LayoutContainer) whose
/// first child is a bar with one tab per label; its other children (those with a
/// Transform2D that are not Floating) are the pages, in order, and only the selected one is
/// shown. A click on a tab selects it; Left/Right/Home/End on a focused tab select and
/// focus another. Only the selected tab is a Tab stop (the others are OutOfTabOrder).
/// Changes emit SelectionChanged; `selected` may also be set from code.
struct Tabs {
  std::vector<std::string> labels{};
  int selected{0};
  float textSize{0.0F};  // pixels per em; 0: the theme's textSize
  /// The bar as a column of tabs left of the pages (the entity becomes a row; Up/Down move
  /// along it as well as Left/Right). The layout is chosen when the tabs are set up.
  bool vertical{false};
  /// Each tab gets a close button; it (or a middle click on
  /// the tab, or Delete on a focused one) emits
  /// TabCloseRequested. Nothing closes by itself: call closeTab() to agree.
  bool closable{false};
  /// Tabs can be dragged along the bar to reorder them, and Ctrl+Shift+Left/Right (vertical:
  /// also Up/Down) move the focused one by a place; labels, pages and the selection
  /// follow, and TabMoved is emitted. Read when the tabs are set up and when labels change.
  bool reorderable{false};
  /// Tabs can also be dragged out of the bar (tear-off tabs; implies reorderable): released
  /// more than 40 px from the bar, the tab is asked to move, onto another detachable bar
  /// of the same `group` under the pointer (in any window: TabMoveRequested) or into a
  /// window of its own (TabDetachRequested). Nothing moves by itself: call moveTab() or
  /// detachTab() to agree. A tab dragged that far is outlined (TearingOff); over a bar it
  /// would move into, a line marks where (a Tabs with no tabs left takes drops anywhere on
  /// it, shown tinted).
  bool detachable{false};
  std::string group{};  // tabs move only between bars of the same group
  /// Stable identities of the tabs, one per label (for saving and restoring their order,
  /// selection and dock places; labels may repeat or be translated). They move with their
  /// tabs. Empty (or another count than labels): the labels serve as keys.
  std::vector<std::string> keys{};
  /// With Persist: tabs the user closed stay closed after a restart (see ClosedTabs). Off by
  /// default, because a program that offers no way to open them again would lose them for
  /// good. For the stacks of a dock space DockSpace::rememberClosed counts instead.
  bool rememberClosed{false};
};
/// The keys of the tabs closed with closeTab(), on a Tabs or DockSpace with `rememberClosed`
/// (torn-off tabs and a dock space's stacks count where their requests go). Persist keeps
/// them (`key/closed`), and after a restart the tabs of these keys are closed again once the
/// application has built them; tabs whose key is not listed (new in this version) stay. To
/// open one again, add its label, key and page to a Tabs as for any new tab: its key leaves
/// the list. An application that builds everything anew under the same Persist key gives the
/// new entity a `ClosedTabs{}` of its own, which counts instead of the saved one. Tabs need
/// keys that differ: one closed while another has its key is not remembered.
struct ClosedTabs {
  std::vector<std::string> keys{};
};
/// The key of tab `index` of `tabs` (Tabs::keys, else its label).
[[nodiscard]] const std::string& tabKey(const Tabs& tabs, std::size_t index);
/// Emitted on a Tabs entity: tab `index` of `tabs` was dragged out of its bar onto no
/// other bar (nor a DockSpace's stack; the requests of a dock space's stacks arrive at it). `screenPosition`: where it was released, in screen coordinates (see
/// detachTab()). Like TabCloseRequested, requests of torn-off tabs arrive at the Tabs they
/// came from.
struct TabDetachRequested {
  int index{-1};
  glm::vec2 screenPosition{0.0F};
  flecs::entity tabs{};
};
/// Emitted on a Tabs entity: tab `index` of `tabs` was dragged onto the bar of `to`
/// (another detachable Tabs of the same group), to become its tab `at`. See moveTab().
struct TabMoveRequested {
  int index{-1};
  flecs::entity to{};
  int at{0};
  flecs::entity tabs{};
};
/// On a Tabs made by detachTab(), and on the DockSpace around it in a window torn off another: the
/// Tabs its first tab came from, or their DockSpace, where its requests go.
struct TabsOrigin {
  flecs::entity origin{};
};
/// Tag on a tab dragged far enough out of its bar to be torn off.
struct TearingOff {};
/// Tag on a NativeWindow made by detachTab(): it closes when the last tab in it is moved away.
struct DetachedTabsWindow {};
/// Emitted on a Tabs entity when the user asks to close tab `index` (its close button, or
/// Delete while it has focus). Call closeTab(tabs, index) to close it. `tabs`: the Tabs
/// the tab is in; it differs from the entity the event arrives on for tabs torn off into
/// a window of their own, whose requests go to the Tabs they came from (TabsOrigin), so
/// handlers on the original Tabs serve them too. Handlers use `tabs`, not the entity.
struct TabCloseRequested {
  int index{-1};
  flecs::entity tabs{};
};
/// Emitted on a Tabs entity after the user dragged tab `from` to position `to`.
struct TabMoved {
  int from{-1};
  int to{-1};
};
/// On a closable tab's close button.
struct TabClose {};
/// Removes tab `index`: its label and its page (the page entity is deleted). The selection
/// stays on the same page, or moves to the next one (the previous one at the end) when the
/// selected tab closes; if the closed tab had focus, the newly selected tab gets it. Emits
/// nothing (closing is the app's decision). With `rememberClosed` its key goes to ClosedTabs.
void closeTab(flecs::entity tabs, int index);
/// Moves tab `index` of `from` (label and page, which keeps its state) to `to` as its tab
/// `at`, selected there. A window made by detachTab() that loses its last tab closes (after
/// the frame's events). Returns false for bad arguments.
bool moveTab(flecs::entity from, int index, flecs::entity to, int at);
/// Moves tab `index` of `tabs` into a new native window (makeNativeWindow) placed near
/// `screenPosition`, holding a Tabs with that one tab (same text size, group and options,
/// detachable, so it can be dragged back). Returns the window's entity (invalid for a bad
/// index). Torn off a DockSpace's stack, the window holds a DockSpace of the same group around the
/// Tabs, so tabs can be docked beside each other there too. Without native windows it is shown when they are (see NativeWindow).
flecs::entity detachTab(flecs::entity tabs, int index, glm::vec2 screenPosition);
/// On the tab bar (the Tabs entity's first child); its tabs carry Tab.
struct TabBar {
  flecs::entity owner{};
};
struct Tab {
  int index{};
};

// --- Split pane ---

/// Lays out its children (the panes) side by side, or stacked when `vertical`, filling it,
/// with a divider between each two that the user drags (or moves with the arrow keys once
/// focused) to share the room differently. The panes' sizes along the axis, without the
/// dividers, are in the proportions of `ratios` (one per pane, in scene order; missing
/// entries count 1), never below `minPane` while there is room; the widget writes each
/// pane's LayoutItem along the axis (a percent rule; leave it alone) and its minimum size
/// there, and the split's LayoutContainer. A pane smaller than its content needs cuts it off at
/// its edges. Hidden panes take no room and get no divider;
/// Floating children are not panes. A drag writes `ratios` and emits SplitResized; a double
/// click on a divider brings back the ratios the application set last, and emits it too. With
/// Persist the ratios are kept (`key/ratios`).
struct SplitPane {
  bool vertical{false};
  std::vector<float> ratios{};
  float minPane{48.0F};  // pixels along the axis
  float divider{6.0F};   // the dividers' thickness, which is also what can be grabbed
};
/// On the dividers a SplitPane makes (its children, between the panes): between pane
/// `before` and pane `after` (indices into the panes, Hidden ones included).
struct SplitDivider {
  int before{0};
  int after{1};
};
/// Emitted on a SplitPane when the user moved the divider after pane `before` (its
/// `ratios` are written already).
struct SplitResized {
  int before{-1};
};

// --- Dock space ---

/// A dock layout: its one child is a stack (a Tabs) or a SplitPane of stacks and further
/// SplitPanes, built by the application. Its stacks are detachable Tabs of `group`: a tab
/// dragged off its bar and released over a stack of a dock space of its group (not on a bar)
/// asks to be docked there (TabDockRequested): near an edge of the stack (its outer
/// quarter) beside it, which splits the stack, elsewhere into it. While such a tab is dragged
/// the area it would take is shown over the stack. Stacks emptied by moves are removed, and a
/// SplitPane left with one pane gives its place to that pane, unless it is the dock space's
/// last stack. The dock space fills its own LayoutItem (give it one; the root of its tree
/// grows into it). The requests of its stacks' tabs (TabDockRequested, TabMoveRequested,
/// TabDetachRequested, TabCloseRequested), also of stacks made by docking and of windows
/// torn off them, arrive at the DockSpace: observe them there.
struct DockSpace {
  std::string group{"dock"};
  bool rememberClosed{false};  // for all its tabs, see Tabs::rememberClosed and ClosedTabs
};
/// Where a tab is docked relative to a stack.
enum class DockSide : std::uint8_t { Center, Left, Right, Top, Bottom };
/// Emitted where the requests of `tabs` go (its DockSpace): tab `index` of `tabs`
/// was released over `stack` (a stack of a DockSpace of its group), to be docked at `side`
/// of it. See dockTab().
struct TabDockRequested {
  int index{-1};
  flecs::entity stack{};
  DockSide side{DockSide::Center};
  flecs::entity tabs{};
};
/// On the area shown over a stack while a tab would be docked there (a WidgetPart).
struct DockPreview {};
/// Docks tab `index` of `tabs` at `side` of `stack` (a stack in a DockSpace): Center moves it
/// into `stack` (as its last tab, selected), a side puts it into a new stack beside `stack`,
/// taking half of `stack`'s room (a SplitPane is made around `stack` unless it is already
/// in one along that axis). The new stack has `stack`'s options. Inside an event handler the
/// work waits until the frame's events are delivered. Returns false for bad arguments.
bool dockTab(flecs::entity tabs, int index, flecs::entity stack, DockSide side);

// --- Number field ---

/// A number entry: a text field that takes digits (and a sign and a decimal separator when
/// `decimals` > 0) between a minus and a plus button. Up/Down and the buttons change the
/// value by `step`; typed text applies on Enter or when the
/// field loses focus (invalid text goes back to the value). Values are clamped to
/// [min, max] and snapped to steps from `min` (or 0). Changes emit ValueChanged; `value`
/// may be set from code (the field follows unless it is being edited). The numbers are
/// doubles: whole ones are exact up to 2^53.
struct NumberField {
  double value{0.0};
  double min{-std::numeric_limits<double>::infinity()};
  double max{std::numeric_limits<double>::infinity()};
  double step{1.0};
  int decimals{0};      // digits after the decimal separator shown and kept
  bool buttons{true};   // the minus and plus buttons; false: the text field alone (keys still step)
  /// Dragging sideways on the text changes the value: a step per 4 pixels, with Shift ten
  /// times faster, with Alt ten times slower; Escape brings the old value back. A click still
  /// edits the text, and while it is edited a drag selects text.
  bool scrub{false};
  float width{72.0F};   // of the text field
  float textSize{0.0F};     // pixels per em; 0: the theme's textSize
};

/// The parts of a NumberField (no `minus` and `plus` without buttons). Added with the
/// NumberField and kept by it: read it, do not set it.
struct NumberFieldState {
  flecs::entity field{};
  flecs::entity minus{};
  flecs::entity plus{};
};

// --- Progress bar ---

/// A bar filled from the left to `value` (0..1) in the theme's Accent color, on a Field
/// colored track with round ends. Indeterminate: a segment sweeps across instead (time from
/// the animation clock). Without a LayoutItem it grows across its container and is
/// `height` high.
struct ProgressBar {
  float value{0.0F};
  bool indeterminate{false};
  float height{6.0F};
};

/// The part of a ProgressBar. Added with it and kept by it: read it, do not set it.
struct ProgressBarState {
  flecs::entity fill{};
};

// --- Context menu ---

/// An open submenu of a ContextMenu (maintained by the widget).
struct OpenSubmenu {
  int item{-1};         // the item (in the menu one level up) whose submenu this is
  int highlighted{-1};
  flecs::entity popup{};
};

/// A menu that opens where the user asks for one on the entity or anything inside it
/// (ContextRequested: a right click, Ctrl+click on a Mac, Shift+F10 or the Menu key while
/// focused). It takes the keyboard while open: Up/Down move the highlight (skipping
/// disabled items and separators), Enter or Space choose, Escape closes; Right (or Enter,
/// Space) opens a highlighted submenu and Left or Escape closes the innermost one. The
/// pointer highlights what it is over at once and opens or closes submenus after it rested
/// on a row for `submenuDelay`; while it moves towards an open submenu (inside the triangle
/// from where it was to the submenu's near edge) the rows it crosses change nothing, so a
/// diagonal path into the submenu keeps it open. A click on an item chooses it (a click on
/// a submenu row opens it at once), a click elsewhere closes the menu. Choosing emits MenuChosen on this entity.
/// Focus returns to where it was when the menu closes by choice or Escape.
/// openContextMenu() opens it from code.
struct ContextMenu {
  std::vector<MenuItem> items{};
  float textSize{0.0F};  // pixels per em; 0: the theme's textSize
  float submenuDelay{0.25F};  // seconds the pointer rests on a row before submenus switch
};

/// What is open of a ContextMenu. Added with the ContextMenu and kept by it, so it survives
/// `set<ContextMenu>(...)`: open it with openContextMenu().
struct ContextMenuState {
  bool open{false};
  glm::vec2 at{0.0F};  // where it opened, window pixels
  int highlighted{-1};
  flecs::entity popup{};
  std::vector<OpenSubmenu> submenus{};  // open submenus, from the top menu inward
  flecs::entity restoreFocus{};  // focused when it opened
  bool restore{false};           // closing gives focus back (choice, Escape)
  flecs::entity lastHovered{};   // hover changes move the highlight
  int pendingLevel{-1};          // a submenu switch waiting for submenuDelay: at this level,
  int pendingItem{-1};           // to this item (opens its submenu, or closes the open one)
  double pendingSince{0.0};       // widget clock seconds; re-armed while aiming at a submenu
  glm::vec2 aimFrom{0.0F};       // the pointer one frame earlier (the safe triangle's apex)
};
/// Emitted on a ContextMenu or MenuBar when an item was chosen: `index` in its own (sub)menu,
/// `path` the indices from the top menu (of a MenuBar: from the menu in the bar) down to it
/// (path.back() == index; one entry for a context menu's top-level item), `id` and `role` the
/// item's.
struct MenuChosen {
  int index{-1};
  std::vector<int> path{};
  std::string id{};
  MenuRole role{MenuRole::None};
  /// Set it to do yourself what a role does by itself (Quit closing the main window).
  bool handled{false};
};
/// On a context menu's popups (the top menu and open submenus) and their rows: `level` is
/// 0 for the top menu, 1 for its submenu...
struct ContextMenuPopup {
  flecs::entity owner{};
  int level{0};
};
struct ContextMenuItem {
  int index{};
  int level{0};
};
/// Tag on a menu's separator rows.
struct MenuSeparator {};

/// Opens the entity's ContextMenu at `at` (window pixels).
void openContextMenu(flecs::entity menu, glm::vec2 at);

// --- Menu bar ---

/// The program's menus: `menus` are the ones in the bar (File, Edit...), each with its items in
/// `submenu`; change them at any time. Choosing an item emits MenuChosen on this entity.
///
/// With a system menu bar (macOS; UiSystem::setSystemMenu) the menus are there and this entity
/// is Hidden, unless `inWindow`. Elsewhere it is a row of titles, as wide as its container: a
/// click opens a menu, hovering another title or Left and Right move on while one is open.
/// F10 or a tap of the left Alt key (Mac style: Ctrl+F2 or F10) goes to the titles with the
/// keyboard; arrows, Enter and Escape as in a ContextMenu. Titles that do not fit into its width
/// are left out, and a last title "»" ("More" for screen readers) has their menus as submenus;
/// MenuChosen says the path in `menus` all the same. (Not in a bar whose LayoutContainer wraps, is a
/// column or a grid.)
///
/// An item's shortcut works while its bar is shown, wherever the focus is in the window, unless
/// what has the focus used the key itself (Ctrl+C in a text field). Edit commands
/// (MenuRole::Copy...) are the key for whatever has the focus, whether the item was clicked or
/// the key pressed; MenuChosen comes only if nothing used it. Nothing is chosen while a modal
/// window is in front.
///
/// With several windows each can have a MenuBar; the system's bar shows the one of the window
/// with the keyboard (the first in it).
struct MenuBar {
  std::vector<MenuItem> menus{};
  float textSize{0.0F};      // pixels per em; 0: the theme's textSize
  bool inWindow{false};  // in the window also where the system has a menu bar
};

/// The titles of a MenuBar and where it shows. Added with the MenuBar and kept by it: read it,
/// do not set it.
struct MenuBarState {
  std::vector<flecs::entity> titles{};  // one per menu; those that do not fit are Hidden
  int shown{0};                  // how many of the first titles are in the bar
  flecs::entity more{};          // the title of the others (once needed; Hidden while all fit)
  flecs::entity restoreFocus{};  // focused before the keyboard went to the titles
  flecs::entity lastHovered{};   // hover changes open the next menu
  bool inSystemMenu{false};      // Hidden because the system's menu bar shows it
};
/// On the parts of a MenuBar in the window: one per menu, and one after them (`index` the number
/// of menus) for the menus that do not fit.
struct MenuBarTitle {
  flecs::entity bar{};
  int index{0};
};

/// A shortcut as people write it: "Ctrl+Shift+S", in Mac style with the signs of the keys
/// (U+21E7 U+2318 S). Empty: unset.
[[nodiscard]] std::string shortcutText(const Shortcut& shortcut, ShortcutStyle style);

// --- Tooltip ---

/// Shows `text` in a small popup below the entity once the pointer has rested on it (or on
/// something inside it: the innermost Tooltip around the hovered entity counts) for
/// `delay` seconds. Hides when the pointer leaves and on a press (until the pointer leaves
/// and comes back) and on Escape (hideTooltip). Hover needs Interactive entities, so put it on a button, a row or an
/// icon that is Interactive. Below the entity means below the part of it that the containers
/// around it show (scroll containers, ClipsChildren); when nothing of the entity itself shows,
/// the popup is at the pointer. Time comes from the animation clock (updateAnimations()).
struct Tooltip {
  std::string text{};
  float delay{0.6F};  // seconds
  float textSize{0.0F};   // pixels per em; 0: the theme's smallTextSize
  /// Shown at the pointer (below it, or above near the window's bottom) and following it
  /// while it moves over the entity, instead of below the entity.
  bool followPointer{false};
};

/// On the popup a Tooltip shows (one at a time).
struct TooltipPopup {
  flecs::entity owner{};
};

/// Whether a tooltip is shown now.
[[nodiscard]] bool tooltipShown(const flecs::world& world);
/// Hides the tooltip shown now until the pointer leaves its entity and comes back.
/// UiSystem does it for an Escape press while a tooltip is shown, and that Escape does
/// nothing else (a tooltip can be dismissed without moving the pointer or losing focus).
void hideTooltip(const flecs::world& world);

// --- Tree view ---

/// One item of a TreeView.
struct TreeItem {
  /// Identifies the item across changes of `TreeView::items`: its row (with focus and hover),
  /// whether it is expanded and whether it is selected follow the key, not the position.
  /// Keys are unique within a tree (an entity id, a database key...).
  std::uint64_t key{0};
  std::string label{};
  /// 0 for a top-level item; an item's children follow it in `items` with depth + 1.
  int depth{0};
  /// Shows an expand arrow although no deeper items follow: the application adds the
  /// children when TreeToggled asks for them (lazy loading). Items followed by deeper
  /// items have an arrow anyway.
  bool hasChildren{false};
  /// Drawn before the label: an index into TreeView::icons; -1 (or out of range): none.
  int icon{-1};
  /// The label's color role: a changed file, something ignored... Unset: Text. The selected
  /// row's label keeps the color of the selection. Not the only sign of what it means:
  /// screen readers and some eyes do not tell it.
  std::optional<ThemeColor> color{};

  friend bool operator==(const TreeItem&, const TreeItem&) = default;
};

/// A small drawing for TreeItem::icon, on a square of 16 x 16 units (y down) that is as
/// large as the tree's text.
struct TreeIcon {
  Path path{};
  float stroke{0.0F};  // line width in the same units; 0: the path is filled
  /// Straight alpha; unset: the theme's TextDim color. The selected row's icon is drawn in
  /// TextOnAccent, as its label.
  std::optional<glm::vec4> color{};

  friend bool operator==(const TreeIcon&, const TreeIcon&) = default;
};

/// A tree of items: one row per visible item (a top-level item, or one whose ancestors are
/// all expanded), indented by depth, with an arrow before items that have children. The
/// entity becomes a column (unless it has a LayoutContainer) with the rows' Surface color
/// behind them (unless it has a BoxVisual); put it into a ScrollContainer for long trees
/// (the focused row scrolls into view).
///
/// Pointer: a click on a row selects it, a click on its arrow expands or collapses it, a
/// double click expands or collapses it and emits TreeActivated. Keyboard (the tree is one
/// Tab stop, the selected row): Up/Down select the previous/next row, Home/End the first/last;
/// Right expands a collapsed item or goes to its first child; Left collapses an expanded item
/// or goes to its parent; `*` expands all items beside it; Enter emits TreeActivated; typing jumps to the next row whose
/// label starts with the typed letters (within a second of each other). Selection follows
/// focus. Collapsing the item around the selected one selects it.
///
/// Several items (`selection.mode` Multiple), as in a ListView: Ctrl (Cmd on a Mac) with a
/// click adds or removes an item, Shift takes all rows from the anchor; Shift with
/// Up/Down/Home/End extends, Ctrl with them only goes there (not on a Mac), Space adds or
/// removes, Ctrl+A takes every shown item. Items that a collapse by the user hides leave the
/// selection, the collapsed one takes their place.
///
/// Rows are kept per key: when `items` change, rows of items still shown stay the same
/// entities (focus stays), only changed rows are updated. Set `items`, `expanded` and
/// `selected` from code to change the tree; user changes emit TreeToggled and
/// TreeSelectionChanged.
struct TreeView {
  std::vector<TreeItem> items{};          // depth first (see TreeItem::depth)
  std::vector<std::uint64_t> expanded{};  // keys of the expanded items
  std::optional<std::uint64_t> selected{};  // the current item: where the user is
  /// Which items are chosen besides `selected`, which is its current item then; unused while
  /// its mode is None (`selected` is the selection). Code may set either: a new `selected`
  /// chooses that item alone, a change here moves `selected` to its current item.
  ItemSelection selection{};
  float textSize{0.0F};     // pixels per em; 0: the theme's textSize
  float indent{16.0F};  // per depth level, pixels
  /// Rows can be dragged onto other rows: a line between rows or the row tinted shows
  /// where the item would go, and the release asks for it (TreeMoveRequested); Escape cancels
  /// the drag. The scroll container around the tree scrolls while the pointer is at its
  /// edge, and a collapsed item held over for 0.7 seconds opens. Alt+Up/Down ask to move
  /// the current item past the one before or after it, Alt+Left out of its parent and
  /// Alt+Right into the item before it, with the same event. A chosen item takes all
  /// chosen ones along. Nothing moves by itself: the application changes `items`.
  bool draggable{false};
  /// Items can be dragged out of the tree: while one is, and at its release, the tree emits
  /// TreeItemDragged, and the application shows and does what it wants with it.
  bool dragOut{false};
  std::vector<TreeIcon> icons{};  // what TreeItem::icon chooses from (kinds of files...)
};
/// Emitted on a TreeView when the user selected another item, or (`selection`) changed which
/// are chosen: `key` is where, TreeView::selection has them all.
struct TreeSelectionChanged {
  std::uint64_t key{0};
};
/// Emitted on a TreeView when the user expanded or collapsed an item, and when Persist expanded one
/// again whose children are not there yet (TreeItem::hasChildren).
struct TreeToggled {
  std::uint64_t key{0};
  bool expanded{false};
};
/// Emitted on a TreeView when the user activated an item (Enter, double click): open it,
/// show its details...
struct TreeActivated {
  std::uint64_t key{0};
};
/// Where a dragged item would go, relative to the item it was dropped on.
enum class TreeDropPlace : std::uint8_t { Before, After, Inside };
/// Emitted on a draggable TreeView when the user asks to move item `key` to item `target` by
/// dropping it there; the application moves it (moveTreeItems) or does not. Dropped in
/// the upper quarter of its row Before it, in the lower quarter After it, else Inside it
/// (as its child). Never on an item that is moved or inside one. Alt+arrows and screen readers
/// ask for the same.
struct TreeMoveRequested {
  std::uint64_t key{0};
  std::uint64_t target{0};
  TreeDropPlace place{TreeDropPlace::Inside};
  /// All items to move, from the top of the tree down: `key` alone, or every chosen item when
  /// `key` is one (without those inside another of them, which go along with it). Trees
  /// without several chosen items need `key` only.
  std::vector<std::uint64_t> keys{};
};
/// Emitted on a TreeView with `dragOut` in every update while the user drags item `key`
/// (once the pointer moved 4 pixels), and once more when it is let go or Escape cancels the
/// drag (then nothing follows, also not at the release).
struct TreeItemDragged {
  std::uint64_t key{0};
  glm::vec2 position{0.0F};  // the pointer, logical window pixels
  bool released{false};
  bool cancelled{false};
  std::vector<std::uint64_t> keys{};  // all items that are dragged, as TreeMoveRequested::keys
};
/// Tag on the part that shows where a dragged item would go.
struct TreeDropMarker {};
/// Moves item `key` with its subtree in `tree`'s items to `place` of `target` (Inside: as
/// its last child), for a TreeMoveRequested the application agrees to; depths follow. False
/// (nothing changes) when either is missing or `target` is `key` or inside it.
bool moveTreeItem(flecs::entity tree, std::uint64_t key, std::uint64_t target, TreeDropPlace place);
/// ... several (TreeMoveRequested::keys), which stand together there in the order they had.
/// Keys that are no items are passed over, items inside another of them go along with it.
bool moveTreeItems(flecs::entity tree, std::span<const std::uint64_t> keys, std::uint64_t target, TreeDropPlace place);
/// On each row of a TreeView: its item's key and index in `TreeView::items`.
struct TreeRow {
  std::uint64_t key{0};
  int index{0};
};
/// Tag on a row's expand arrow.
struct TreeArrow {};
/// Tag on a row's icon (made for the first item with one that the row shows).
struct TreeIconPart {};

/// Whether `key` is in `tree.expanded`.
[[nodiscard]] bool treeExpanded(const TreeView& tree, std::uint64_t key);
/// Expands or collapses `key` from code (emits nothing). Expanding also expands its
/// ancestors, so the item is shown.
void setTreeExpanded(flecs::entity tree, std::uint64_t key, bool expanded);
/// The row of `key`, or an invalid entity when the item is not shown (an ancestor is
/// collapsed) or not in the tree, or `tree` is invalid. Rows follow `items` at the next updateWidgets().
[[nodiscard]] flecs::entity treeRow(flecs::entity tree, std::uint64_t key);

// --- Building blocks: functions that create configured entities ---

/// A text inside a layout: a child of `parent` with a TextVisual of `size` pixels per em
/// (0: the theme's textSize) in the theme color `role`. Returns the text entity.
flecs::entity makeLabel(flecs::entity parent, std::string text, float size = 0.0F,
                        ThemeColor role = ThemeColor::Text);

struct ButtonStyle {
  ThemeColor role{ThemeColor::Raised};  // box color; Accent and Danger get TextOnAccent text
  float textSize{0.0F};                 // 0: the theme's textSize
  glm::vec4 padding{14.0F, 6.0F, 14.0F, 6.0F};  // around the text: left, top, right, bottom
  ThemeRadius radius{ThemeRadius::Control};
  LayoutJustify justify{LayoutJustify::Center};  // of the label in a button wider than it; Start for the rows of a list
};

/// A push button: a row container around a label, with theme colors that follow hover and
/// press, rounded corners, Interactive and Focusable. It emits Click when pressed and
/// released on it, or on Enter/Space while focused. Without `text` it has no label (an
/// icon or color button; give it a fixed LayoutItem). Returns the button.
flecs::entity makeButton(flecs::entity parent, std::string text, const ButtonStyle& style = {});

struct WindowStyle {
  glm::vec2 position{0.0F};             // top-left, in the parent's space
  SizeRule width{SizeRule::fit()};
  glm::vec4 padding{10.0F, 8.0F, 10.0F, 10.0F};  // left, top, right, bottom
  float gap{6.0F};                       // between the children
  LayoutAlign align{LayoutAlign::Stretch};
  std::uint8_t layer{0};                 // the window's layer (its contents follow it)
  std::string title{};                   // a small dim label as the first child; none when empty
  bool draggable{true};                  // drag it by its title and padding
  bool border{false};                    // a 1 px outline in the theme's Border color
  bool shadow{true};                     // a ShadowVisual (theme Shadow color) under it
};

/// A window: a column layout container with the theme's Window color and radius, its own
/// StackingContext (drawn and hit as one unit, raised when pressed, kept in view), a
/// shadow, and optionally a title and a border. Its children are laid out top to bottom; it is the
/// root of its own layout (call updateLayout on it). Returns the window.
flecs::entity makeWindow(flecs::entity parent, const WindowStyle& style = {});

}  // namespace plum
