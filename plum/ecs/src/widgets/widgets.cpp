// SPDX-License-Identifier: MPL-2.0
// Registration and updateWidgets(): runs every widget type each frame.
#include "menu_bar.hpp"
#include "widget_parts.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "plum/core/profiling.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/table_view.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/text/utf8.hpp"

namespace plum {

using namespace detail;  // the shared helpers and per-type steps (widget_parts.hpp)

void registerWidgetComponents(flecs::world& world) {
  world.component<WidgetKind>();
  world.component<WidgetsChanged>();
  if (!world.has<WidgetsChanged>()) {
    world.set<WidgetsChanged>({});
  }
  world.component<ReorderableChildren>();
  world.component<Reordered>();
  registerWidget<ResizeHandle, HandleReady>(world, WidgetUse::Attached);
  world.component<ResizeHandle>().add(flecs::With, world.component<Floating>());  // never laid out
  world.component<Button>();
  world.component<Toggled>();
  registerWidget<Checkbox, CheckboxReady>(world);
  registerWidget<ToggleSwitch, ToggleReady>(world);
  registerWidget<RadioGroup, RadioReady>(world);
  world.component<RadioOption>();
  registerWidget<Slider, SliderReady>(world);
  world.component<SliderKnob>();
  world.component<ValueChanged>();
  world.component<ReorderItem>();
  registerWidget<Dropdown, DropdownReady>(world);
  world.component<SelectionChanged>();
  world.component<DropdownPopup>();
  world.component<DropdownOption>();
  world.component<DropdownShownHighlight>();
  registerWidget<ColorPicker, ColorPickerReady>(world);
  world.component<ColorChanged>();
  world.component<ColorPartOf>();
  registerWidget<Tabs, TabsReady>(world);
  world.component<TabBar>();
  world.component<Tab>();
  world.component<TabCloseRequested>();
  world.component<TabMoved>();
  world.component<TabDetachRequested>();
  world.component<TabMoveRequested>();
  world.component<TearingOff>();
  world.component<DetachedTabsWindow>();
  world.component<TabsOrigin>();
  world.component<ClosedTabs>();
  world.component<TabClose>();
  registerWidget<NumberField, NumberFieldReady>(world);
  registerWidget<ProgressBar, ProgressBarReady>(world);
  registerWidget<ContextMenu, ContextMenuReady>(world, WidgetUse::Attached);
  world.component<MenuChosen>();
  world.component<ContextMenuPopup>();
  world.component<ContextMenuItem>();
  world.component<MenuSeparator>();
  world.component<OpenSubmenu>();
  registerMenuBar(world);
  registerWidget<SplitPane, SplitPaneReady>(world);
  world.component<SplitDivider>();
  world.component<SplitResized>();
  world.component<DividerDrag>();
  world.component<SplitShares>();
  world.component<DividerLine>();
  registerWidget<DockSpace, DockSpaceReady>(world);
  world.component<DockSide>();
  world.component<TabDockRequested>();
  world.component<DockPreview>();
  world.component<DockState>();
  world.component<TabDropMarker>();
  registerWidget<TreeView, TreeViewReady>(world);
  world.component<TreeRow>();
  world.component<TreeArrow>();
  world.component<TreeIconPart>();
  world.component<TreeDropMarker>();
  world.component<TreeDrag>();
  world.component<NumberScrub>();
  world.component<TreeSelectionChanged>();
  world.component<TreeExpanded>();
  world.component<TreeActivated>();
  world.component<Tooltip>();
  world.component<TooltipPopup>();
  world.component<TooltipState>();
  if (!world.has<TooltipState>()) {
    world.set<TooltipState>({});
  }
  registerWidgetPersistence(world);
  registerWidgetAccess(world);
  registerTreeAccess(world);
  registerTableView(world);  // before lists
  registerListView(world);
  registerTabPageAccess(world);  // last
}

namespace {

// Shifts outermost windows back inside the viewport (see StackingContext::keepInView).
void keepWindowsInView(flecs::world& world, glm::vec2 fallback) {
  PLUM_ZONE_SCOPED;
  world.each([&](flecs::entity e, const StackingContext& context, Transform2D& transform) {
    if (!context.keepInView || e.has<BeingDragged>() || stackingContextOf(e) != e) {
      return;
    }
    // A window a container places is where layout puts it (layout would undo the shift).
    if (const flecs::entity parent = e.parent(); parent.id() != 0 && parent.has<LayoutContainer>() && isLayoutItem(e)) {
      return;
    }
    // The window it is shown in (several native windows), else the renderer's.
    glm::vec2 viewport = viewportOf(e);
    if (viewport.x <= 0.0F || viewport.y <= 0.0F) {
      viewport = fallback;
    }
    if (viewport.x <= 0.0F || viewport.y <= 0.0F) {
      return;
    }
    glm::vec2 lo{0.0F};
    glm::vec2 hi{0.0F};
    if (const LayoutRect* rect = e.try_get<LayoutRect>()) {
      hi = rect->size;
    } else if (const BoxVisual* box = e.try_get<BoxVisual>()) {
      lo = localCenter(*box) - (box->size * 0.5F);
      hi = lo + box->size;
    } else {
      return;
    }
    // From the parent's world transform and this frame's local one (it may have moved).
    const glm::mat3 parent = parentWorld(e);
    const ClipRect bounds =
        transformedBounds(parent * affine2D(transform.position, transform.rotation, transform.scale), lo, hi);
    glm::vec2 shift{0.0F};
    for (int axis = 0; axis < 2; ++axis) {
      if (bounds.max[axis] - bounds.min[axis] >= viewport[axis] || bounds.min[axis] < 0.0F) {
        shift[axis] = -bounds.min[axis];  // too big: keep its top-left corner in view
      } else if (bounds.max[axis] > viewport[axis]) {
        shift[axis] = viewport[axis] - bounds.max[axis];
      }
    }
    if (shift == glm::vec2{0.0F}) {
      return;
    }
    // The shift is in window pixels; the position is in the parent's space.
    if (!invertible(parent)) {
      return;
    }
    transform.position += glm::vec2{glm::inverse(parent) * glm::vec3{shift, 0.0F}};
  });
}

}  // namespace

void updateWidgets(flecs::world& world, const IRenderer& renderer) {
  PLUM_ZONE_SCOPED;
  // Before all others: their rows may hold any of them.
  forEachWidget<TableView, TableViewReady>(world, setUpTableView, updateTableView);
  forEachWidget<ListView, ListViewReady>(world, setUpListView, updateListView);
  // Set-up first (it adds components and observers), collected so no query is iterated
  // while entities change tables.
  std::vector<std::pair<flecs::entity, flecs::entity>> newItems;
  world.each([&](flecs::entity container, const ReorderableChildren&) {
    container.children([&](flecs::entity child) {
      if (isLayoutItem(child) && !child.has<ReorderItem>()) {
        newItems.emplace_back(container, child);
      }
    });
  });
  for (const auto& [container, child] : newItems) {
    setUpReorderItem(container, child, container.get<ReorderableChildren>().kind);
  }
  const auto none = [](flecs::entity) {};
  forEachWidget<ResizeHandle, HandleReady>(world, setUpHandle, none);  // placed below
  forEachWidget<Slider, SliderReady>(world, setUpSlider, none);        // placed below
  // Popups whose dropdown was deleted.
  std::vector<flecs::entity> orphans;
  world.each([&](flecs::entity e, const DropdownPopup& popup) {
    if (!alive(popup.owner)) {
      orphans.push_back(e);
    }
  });
  for (const flecs::entity e : orphans) {
    e.destruct();
  }
  forEachWidget<ColorPicker, ColorPickerReady>(world, setUpColorPicker, updateColorPicker);
  forEachWidget<Dropdown, DropdownReady>(world, setUpDropdown,
                                         [&](flecs::entity e) { updateDropdown(e, renderer); });
  forEachWidget<Checkbox, CheckboxReady>(world, setUpCheckbox, updateCheckbox);
  forEachWidget<ToggleSwitch, ToggleReady>(world, setUpToggle, updateToggle);
  forEachWidget<RadioGroup, RadioReady>(world, setUpRadioGroup, updateRadioGroup);
  forEachWidget<Tabs, TabsReady>(world, setUpTabs, updateTabs);
  updateTabDropMarker(world);
  forEachWidget<NumberField, NumberFieldReady>(world, setUpNumberField, updateNumberField);
  forEachWidget<ProgressBar, ProgressBarReady>(world, setUpProgressBar, updateProgressBar);
  forEachWidget<TreeView, TreeViewReady>(world, setUpTreeView, updateTreeView);
  forEachWidget<DockSpace, DockSpaceReady>(world, setUpDockSpace, updateDockSpace);  // before its splits
  forEachWidget<SplitPane, SplitPaneReady>(world, setUpSplitPane, updateSplitPane);
  forEachWidget<MenuBar, MenuBarReady>(world, setUpMenuBar, updateMenuBar);  // before its titles' menus
  forEachWidget<ContextMenu, ContextMenuReady>(world, setUpContextMenu,
                                               [&](flecs::entity e) { updateContextMenu(e, renderer); });
  updateTooltips(world, renderer);
  keepWindowsInView(world, renderer.viewportSize());
  // Placement from this frame's layout.
  {
    PLUM_ZONE_SCOPED_N("Place handles and knobs");
    world.each([](flecs::entity e, const ResizeHandle& resize) { placeHandle(e, resize); });
    world.each([](flecs::entity e, const Slider& slider) { placeKnob(e, slider); });
  }
}

}  // namespace plum
