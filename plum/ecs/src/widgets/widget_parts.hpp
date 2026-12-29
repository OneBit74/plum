// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal to the widgets (plum/ecs/src/widgets/): what the widget files share, and the
// set-up / update / placement steps that updateWidgets() (widgets.cpp) runs for each type.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/core/profiling.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/platform/input.hpp"
#include "plum/render/renderer.hpp"
#include "entity_tree_walk.hpp"
#include "given_by_widget.hpp"
#include "widget_kind.hpp"

namespace plum::detail {

// Set-up markers, so each widget (or reorderable item) is configured once.
struct ReorderItem {};
struct HandleReady {};
struct SliderReady {};
struct DropdownReady {};
struct ColorPickerReady {};
struct CheckboxReady {};
struct ToggleReady {};
struct RadioReady {};

inline constexpr std::string_view kCheck = "\xE2\x9C\x93";  // U+2713 check mark

// A part's box: an explicit color, or a theme role (resolved when drawing, so theme
// changes show at once). `interactive`: state colors (hover, press...) from it.
void styleBox(flecs::entity e, const std::optional<glm::vec4>& color, ThemeColor role, bool interactive);
// A part's corners: the theme's radius for `role` (resolved when drawing), unless the
// part already has a radius role or its own BoxVisual::cornerRadii.
void styleCorners(flecs::entity e, ThemeRadius role);
// A part's text color: explicit, or a theme role.
void styleText(flecs::entity e, const std::optional<glm::vec4>& color, ThemeColor role);

// Sets the text of a label part when it differs (no change notification otherwise), and
// marks its layout root dirty. Widget updates that change another layout input in place
// must call markLayoutDirty() too: UiSystem repeats layout after the widgets only for
// marked roots (structural changes mark themselves), without comparing all inputs.
void setLabel(flecs::entity label, const std::string& text);
// Adds or removes Hidden.
void setShown(flecs::entity e, bool shown);
// Set when a widget component is set or marked modified (an OnSet observer per widget
// type): a handler opened a menu, toggled a checkbox... UiSystem runs the widgets again
// after the event handlers when it is set, so popups and parts follow in the same frame.
struct WidgetsChanged {
  bool pending{false};
};
// Returns and clears WidgetsChanged::pending.
bool takeWidgetsChanged(const flecs::world& world);
// The animation clock's seconds (steady clock before the first animation update): what
// widget delays and deadlines count in.
double widgetSeconds(const flecs::world& world);

// A Click observer that marks the click handled (it does not bubble on to the widget's
// ancestors) and calls `act(self)`.
template <typename Act>
void onClick(flecs::entity e, Act act) {
  e.observe<Click>([act](flecs::entity self, Click& click) {
    click.handled = true;
    act(self);
  });
}

// --- Controls worked by the arrow keys (sliders, a color field, dividers) ---

// How far the arrow keys and PageUp/PageDown go in a range without steps.
inline constexpr float kKeyStep = 0.02F;
inline constexpr float kKeyPage = 0.1F;

// Whether a control's key handler looks at the event at all: a press or repeat without
// Control, Alt or Super (those make shortcuts).
bool adjusts(const KeyEvent& event);
// Makes `e` a Tab stop that is adjusted by keys, along `axes` of its own.
void makeAdjustable(flecs::entity e, Adjustable axes = {});

// --- Popups (popup.cpp): dropdown lists, context menus, tooltips ---

// The scene's top entity above `e`: popups hang there, outside every panel and scroll list.
flecs::entity topOf(flecs::entity e);

// A popup window for `owner`: a column under topOf(owner), on the owner's layer and in
// front of every window (its own StackingContext), Floating, KeepsFocus (presses on it leave
// focus where it is), in the theme's Surface color (or `color`) with a border, Window
// corners and a shadow. Lay it out with updateLayout(popup, ...), then placePopup().
flecs::entity makePopup(flecs::entity owner, const std::optional<glm::vec4>& color);

// Moves a laid-out popup so its top-left is at `below` (window pixels), or, when it would
// leave the viewport at the bottom and fits above, so its bottom-left is at `above`; further
// left when it would leave it at the right.
void placePopup(flecs::entity popup, glm::vec2 below, glm::vec2 above, const IRenderer& renderer);

// Rows of a menu (a dropdown's list, a context menu): a check-mark column, then the text.
struct MenuRowStyle {
  float size{15.0F};  // text size
  std::optional<glm::vec4> textColor{};       // unset: theme Text
  std::optional<glm::vec4> rowColor{};        // unset: theme Surface
  std::optional<glm::vec4> highlightColor{};  // unset: theme Accent (with TextOnAccent text)
};
flecs::entity makeMenuRow(flecs::entity popup, const std::string& text, bool checked, const MenuRowStyle& style);
// A row's look: highlighted (keyboard or hover target), disabled (dim, no hover colors).
void styleMenuRow(flecs::entity row, bool highlighted, bool enabled, const MenuRowStyle& style);
// A group caption between rows: small dim text, not interactive.
flecs::entity makeMenuHeader(flecs::entity popup, const std::string& text, const MenuRowStyle& style);
// Shows or hides a row's check mark.
void setMenuRowChecked(flecs::entity row, bool checked);

// The per-frame pattern every widget type follows: collect the entities with `Widget`
// first (set-up adds components and observers, which must not happen while a query is
// iterated), set up those without the `Ready` marker (set-up adds it), then update each one
// so changes made from code show.
template <typename Widget, typename Ready, typename SetUp, typename Update>
void forEachWidget(const flecs::world& world, SetUp&& setUp, Update&& update) {
  PLUM_ZONE_SCOPED_N("Widget type");
  std::vector<flecs::entity> entities;
  world.each([&](flecs::entity e, const Widget&) { entities.push_back(e); });
  if constexpr (kProfilingEnabled) {
    // The zone shows the widget type and how many there are.
    const flecs::string_view name = world.component<Widget>().name();
    PLUM_ZONE_NAME(name.c_str(), name.length());
    PLUM_ZONE_VALUE(entities.size());
  }
  for (const flecs::entity e : entities) {
    if (!e.has<Ready>()) {
      PLUM_ZONE_SCOPED_N("Set up widget");
      noteWhatGives(e, world.component<Widget>(), [&] {
        setUp(e);
        update(e);  // the first update belongs to it
      });
      continue;
    }
    update(e);
  }
}

// --- What a widget registers ---

// What a widget's component is on: an entity that is the widget (a Slider), or any entity,
// which gets something by it (a ContextMenu, a ResizeHandle).
enum class WidgetUse : std::uint8_t { IsTheWidget,
                                      Attached };

// Everything the engine has to know of a widget type, but for its step in updateWidgets()
// (their order matters). `Ready`: its set-up marker. `State`: what the widget keeps for itself
// (what is open, its parts). A component of its own, there from the moment the widget's is, so
// a program that replaces the options (`set<Widget>(...)`) does not take it away. Copies and
// templates leave it out: it names the original's parts.
template <typename Widget, typename Ready, typename State = void>
void registerWidget(const flecs::world& world, WidgetUse use = WidgetUse::IsTheWidget) {
  flecs::component<Widget> widget = world.component<Widget>();
  widget.template add<MakesParts>();  // at set-up: copies make them again (cloneSubtree)
  world.component<Ready>();
  if constexpr (!std::is_void_v<State>) {
    widget.add(flecs::With, world.component<State>());
    world.observer<const State>().event(flecs::OnSet).each([](flecs::entity e, const State&) {
      e.world().get_world().template ensure<WidgetsChanged>().pending = true;
    });
  }
  if (use == WidgetUse::IsTheWidget) {
    widget.add(flecs::With, world.component<Transform2D>());
    widget.template add<WidgetKind>();
  }
  // Marks WidgetsChanged whenever one is set or modified (the singleton exists from
  // registration on: only its data changes, safe while an event is delivered).
  world.observer<const Widget>().event(flecs::OnSet).each([](flecs::entity e, const Widget&) {
    e.world().get_world().template ensure<WidgetsChanged>().pending = true;
  });
}

// widgets_reflection.cpp: describes the widgets' components for tools (describe.hpp).
void describeWidgets(const flecs::world& world);
// widgets_accessibility.cpp: what screen readers know of the widgets (access_kinds.hpp). A
// widget with a file for itself adds its own kinds there (registerTreeAccess).
void registerWidgetAccess(const flecs::world& world);
// A page of a Tabs is a tab panel: after all other kinds, as a page may be a widget itself,
// which says more.
void registerTabPageAccess(const flecs::world& world);
// widgets_persistence.cpp: what Persist keeps of the widgets (persist_kinds.hpp).
void registerWidgetPersistence(const flecs::world& world);

// On a list, table or tree whose selection Persist restored: the current item, until the widget
// has seen it.
struct RestoredCurrent {
  std::optional<std::uint64_t> key{};
};
// Whether `current`, new to the widget, is the restored one and stays out of view if it is: the
// scroll offset around `rows`, the entity with the rows, is restored too. Asked once.
bool staysWhereScrolled(flecs::entity widget, flecs::entity rows, std::uint64_t current);

// `items[index]` when there is one.
template <typename Item>
const Item* itemAt(const std::vector<Item>& items, int index) {
  return index >= 0 && index < static_cast<int>(items.size()) ? &items[static_cast<std::size_t>(index)] : nullptr;
}

// The component of the widget a part belongs to (null: it is gone). The handlers of a widget
// and of its parts ask first: they stay when the component is removed from an entity that
// lives on (by the Inspector, a template update), and get() without it aborts while ensure()
// would bring it back.
template <typename Widget>
const Widget* widgetOf(flecs::entity owner) {
  return alive(owner) ? owner.try_get<Widget>() : nullptr;
}

// --- Per widget type (one file each) ---

// reorder_resize.cpp
void setUpReorderItem(flecs::entity container, flecs::entity item, const std::string& kind);
void setUpHandle(flecs::entity handle);
void placeHandle(flecs::entity handle, const ResizeHandle& resize);

// slider.cpp
void setUpSlider(flecs::entity slider);
// The user's new value: snapped to the step and clamped, announced by ValueChanged.
void setSliderValue(flecs::entity slider, float value);
// Moves it a step towards its maximum (`direction` 1) or minimum (-1), as an arrow key does, or
// a larger one, as PageUp and PageDown do.
void stepSlider(flecs::entity slider, float direction, bool large);
void placeKnob(flecs::entity slider, const Slider& s);

// dropdown.cpp
// On a dropdown's popup: the highlighted option it last scrolled into view. Only a new
// highlight (opening, arrow keys, typing) scrolls the list; the wheel is left alone.
struct DropdownShownHighlight {
  int index{-2};
};
// On a dropdown's popup: what its rows were made from. Other options: the list is made again.
struct DropdownRows {
  std::vector<std::string> options{};
  std::vector<DropdownGroup> groups{};
};
void setUpDropdown(flecs::entity dropdown);
void updateDropdown(flecs::entity dropdown, const IRenderer& renderer);
// Closes the lists whose dropdown was deleted or is none any more, before the dropdowns update.
void closeOrphanedLists(const flecs::world& world);

// color_picker.cpp
// On the parts of a picker that are adjusted: which one it is.
enum class ColorPart : std::uint8_t { Field,  // saturation and value
                                      Hue,
                                      Alpha };
struct ColorPartOf {
  flecs::entity picker{};
  ColorPart part{ColorPart::Field};
};
// The user's change of one part, 0..1 (Field: saturation along x, value along y).
glm::vec2 colorPartValue(flecs::entity picker, ColorPart part);
void setColorPartValue(flecs::entity picker, ColorPart part, glm::vec2 value);
void setUpColorPicker(flecs::entity picker);
void updateColorPicker(flecs::entity picker);

// tabs.cpp, number_field.cpp, progress_bar.cpp
struct TabsReady {};
struct NumberFieldReady {};
// The press held on a NumberField's text (NumberField::scrub), on the NumberField: whether it
// leaves the value alone (the text was being edited, or Escape ended the drag), whether it
// drags the value, x at the press and of the last change (the field's coordinates), the value
// at the press and the one dragged to, before rounding.
struct NumberScrub {
  bool held{false};
  bool editing{false};
  bool active{false};
  float start{0.0F};
  float last{0.0F};
  double from{0.0};
  double wanted{0.0};
  bool mixed{false};  // MixedNumber at the press
};
struct ProgressBarReady {};
void setUpTabs(flecs::entity tabs);
void updateTabs(flecs::entity tabs);
/// Puts the tabs (labels and pages) in a new order: `order[i]` is the old index of the
/// tab that becomes tab i (a permutation of all tabs; otherwise nothing changes). The
/// selection stays on its tab. Used to restore a saved order.
void reorderTabs(flecs::entity tabs, std::span<const int> order);
void setUpNumberField(flecs::entity number);
void updateNumberField(flecs::entity number);
// The user's new value: snapped to the step, clamped, shown, announced by ValueChanged.
void setNumberValue(flecs::entity number, double value);
// Moves it by so many steps (of 1 without a step), as the buttons and arrow keys do.
void stepNumber(flecs::entity number, double steps);
void setUpProgressBar(flecs::entity bar);
void updateProgressBar(flecs::entity bar);

// A press on a divider (of a split or of a table's columns): a drag, a click or a double click.
struct DividerGesture {
  float pointer{0.0F};     // where the press was, along the axis, in the owner's coordinates
  bool held{false};
  bool moved{false};       // the pointer went further than a click's wobble
  double lastClick{-1.0};  // widget time of the last click (a press without a move), -1: none
};
struct DividerMove {
  float travel{0.0F};  // from where the press was
  bool twice{false};   // the release of a double click
};
// The divider was held (or let go) with the pointer at `along`.
DividerMove followDivider(const flecs::world& world, DividerGesture& gesture, float along, bool released);

// split_pane.cpp
struct SplitPaneReady {};
// On a divider: its drag, and the two panes' sizes when that started.
struct DividerDrag {
  float before{0.0F};
  float after{0.0F};
  DividerGesture gesture{};
};
// On a split: the shares it goes back to on a double click on a divider. `current` is what
// the widget last saw or wrote itself; ratios that differ from it were set by code and
// become the new original ones.
struct SplitShares {
  std::vector<float> original{};
  std::vector<float> current{};
};
// Keeps the split's present ratios as its original ones, unless it has some already (before
// saved ratios replace them).
void keepOriginalShares(flecs::entity split);
// The user's saved ratios (they do not become the original ones).
void restoreShares(flecs::entity split, std::vector<float> ratios);
// For screen readers: how much of its two panes' room the pane before a divider has, and the
// least and the most it can have, in percent; `step`: an arrow key's.
struct DividerPosition {
  float percent{50.0F};
  float lowest{0.0F};
  float highest{100.0F};
  float step{1.0F};
};
std::optional<DividerPosition> dividerPosition(flecs::entity divider);
void setDividerPosition(flecs::entity divider, float percent);
// The line drawn in the middle of a divider (lighter while it is hovered or dragged).
struct DividerLine {};
// The panes of a split: its children that are not dividers and not Floating, Hidden ones
// included (SplitPane::ratios is indexed by them).
std::vector<flecs::entity> splitPanes(flecs::entity split);

// dock_space.cpp
struct DockSpaceReady {};
// On a DockSpace: the preview it shows over a stack while a tab would be docked there.
struct DockState {
  flecs::entity preview{};
};
// Where a tab of `from` released at `screen` (screen coordinates) docks: the stack under it
// in a DockSpace of `from`'s group and the side, off the stacks' bars. `nothing`: over the
// one-tab stack it comes from (dropping it there changes nothing). Invalid stack: none.
struct DockZone {
  flecs::entity stack{};
  DockSide side{DockSide::Center};
  bool nothing{false};
};
DockZone dockZoneAt(flecs::entity from, glm::vec2 screen);
// The DockSpace a stack belongs to (up through SplitPanes only; invalid: none).
flecs::entity dockSpaceOf(flecs::entity stack);
// The dock's tree as tokens, in prefix order: "split", "row" or "column", the pane count,
// then per pane its share and its tokens; "stack", the selected tab's key, the tab count,
// then the tabs' keys (Tabs::keys, else labels).
std::vector<std::string> saveDockLayout(flecs::entity dock);
// Rebuilds the dock's tree as `tokens` describe, around the tabs the application built,
// matched by key; tabs not in the tokens join the stack of a tab they were built with
// (else the first stack); keys that are gone are
// skipped. Nothing changes when the tokens are malformed or match no tab.
void restoreDockLayout(flecs::entity dock, const std::vector<std::string>& tokens);
void setUpDockSpace(flecs::entity dock);
void updateDockSpace(flecs::entity dock);
// tabs.cpp: a Tabs' pages (its children other than the bar, not Floating), in tab order.
std::vector<flecs::entity> tabPages(flecs::entity tabs);
// Where the requests of `tabs` go and where its closed tabs are remembered: the Tabs it was
// torn off from, else itself; for a stack of a dock space (or tabs torn off one) the DockSpace.
flecs::entity tabsHome(flecs::entity tabs);
// closeTab() without remembering it.
void removeTab(flecs::entity tabs, int index);
// The bar of a Tabs (invalid before it is set up).
flecs::entity tabBarOf(flecs::entity tabs);
// World singleton: the marker shown where a torn-off tab would land in another bar (or over
// an empty Tabs), while it is dragged there.
struct TabDropMarker {
  flecs::entity marker{};
};
// Places (or hides) the TabDropMarker for the tab being torn off now; after the Tabs update.
void updateTabDropMarker(const flecs::world& world);
void setUpSplitPane(flecs::entity split);
void updateSplitPane(flecs::entity split);

// context_menu.cpp
struct ContextMenuReady {};
void registerContextMenus(const flecs::world& world);
// The item a row of an open menu shows (null when the menu no longer has it).
const MenuItem* menuItemOf(flecs::entity row);
void setUpContextMenu(flecs::entity menu);
// Closes the menus whose owner was deleted or is no menu any more, before the menus update.
void closeOrphanedMenus(const flecs::world& world);
void updateContextMenu(flecs::entity menu, const IRenderer& renderer);

// tooltip.cpp: the tooltip shown now (a world singleton).
struct TooltipState {
  flecs::entity owner{};
  flecs::entity popup{};
  double since{0.0};  // when the pointer came to the owner
  bool suppressed{false};
};
void updateTooltips(const flecs::world& world, const IRenderer& renderer);

// choices.cpp
void setUpCheckbox(flecs::entity e);
void updateCheckbox(flecs::entity e);
void setUpToggle(flecs::entity e);
void updateToggle(flecs::entity e);
void setUpRadioGroup(flecs::entity group);
void updateRadioGroup(flecs::entity group);

// tree_view.cpp
struct TreeViewReady {};
// On a TreeView: what was typed and clicked last.
struct TreeViewState {
  std::string search{};    // type-to-search letters so far
  double lastTyped{-1.0};  // widget clock seconds of the last letter
  std::uint64_t lastClickKey{0};
  double lastClickTime{-1.0};
  // The row to focus once it exists (focus follows the selection a frame later; further keys
  // in the same frame count from here).
  std::optional<std::uint64_t> pendingFocus{};
  // Expanded by Persist: those that still need their children are asked for once shown.
  std::unordered_set<std::uint64_t> restored{};
};
// A drag of a row of a draggable TreeView, on the tree (always there, so handlers write it
// in place): whether a press is held, the item, where the press was (window pixels),
// whether it has moved far enough to be a drag, whether Escape ended that drag (the press is
// ignored until its release), whether a drag ended in this update (its release may click the
// row it began on), the collapsed item it is held over and since when (it opens), where it would go, the marker part
// (made by the update, shown by the handlers), all items it moves, and the item that was
// moved by a key (scrolled into view when the rows are made for its new place).
struct TreeDrag {
  bool held{false};
  std::uint64_t key{0};
  glm::vec2 start{0.0F};
  bool dragging{false};
  bool cancelled{false};
  bool ended{false};
  std::optional<std::uint64_t> over{};
  double overSince{0.0};
  std::optional<std::uint64_t> target{};
  TreeDropPlace place{TreeDropPlace::Inside};
  flecs::entity marker{};
  std::vector<std::uint64_t> keys{};
  std::optional<std::uint64_t> reveal{};
};
void registerTreeAccess(const flecs::world& world);
void setUpTreeView(flecs::entity tree);
void updateTreeView(flecs::entity tree);

// list_view.cpp
struct ListViewReady {};
void registerListView(const flecs::world& world);
void setUpListView(flecs::entity list);
void updateListView(flecs::entity list);

// table_view.cpp
struct TableViewReady {};
void registerTableView(const flecs::world& world);
void setUpTableView(flecs::entity table);
void updateTableView(flecs::entity table, const IRenderer& renderer);

// The close button of a window made by detachTab() (an OS window's, or the x of its
// in-canvas stand-in): asks to close each of its tabs, last first (TabCloseRequested, sent
// where the tabs' requests go). The app's answer decides; the emptied window then closes.
void requestClosingDetachedTabs(flecs::entity window);
/// The window in front at a screen point: a NativeWindow's entity, also where it is shown inside
/// the page, or the main window's root; invalid: none is there.
[[nodiscard]] flecs::entity windowAt(const flecs::world& world, glm::vec2 screen);
/// The window `entity` is in, as windowAt() names them.
[[nodiscard]] flecs::entity windowAround(flecs::entity entity);

}  // namespace plum::detail
