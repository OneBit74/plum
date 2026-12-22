// Registration and updateWidgets(): runs every widget type each frame.
#include "widget_parts.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "plum/core/profiling.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/text/utf8.hpp"

namespace plum {

using namespace detail;  // the shared helpers and per-type steps (widget_parts.hpp)

namespace {

// Marks WidgetsChanged whenever a T is set or modified (the singleton exists from
// registration on: only its data changes, safe while an event is delivered).
template <typename T>
void watchWidget(flecs::world& world) {
  world.observer<const T>().event(flecs::OnSet).each([](flecs::entity e, const T&) {
    e.world().get_world().ensure<WidgetsChanged>().pending = true;
  });
}

}  // namespace

void registerWidgetComponents(flecs::world& world) {
  world.component<WidgetsChanged>();
  if (!world.has<WidgetsChanged>()) {
    world.set<WidgetsChanged>({});
  }
  world.component<ReorderableChildren>();
  world.component<Reordered>();
  world.component<ResizeHandle>().add(flecs::With, world.component<Floating>());  // never laid out
  world.component<Button>();
  world.component<Toggled>();
  world.component<Checkbox>().add(flecs::With, world.component<Transform2D>());
  world.component<ToggleSwitch>().add(flecs::With, world.component<Transform2D>());
  world.component<RadioGroup>().add(flecs::With, world.component<Transform2D>());
  world.component<RadioOption>();
  world.component<Slider>().add(flecs::With, world.component<Transform2D>());
  world.component<SliderKnob>();
  world.component<ValueChanged>();
  world.component<ReorderItem>();
  world.component<HandleReady>();
  world.component<SliderReady>();
  world.component<Dropdown>().add(flecs::With, world.component<Transform2D>());
  world.component<SelectionChanged>();
  world.component<DropdownPopup>();
  world.component<DropdownOption>();
  world.component<DropdownReady>();
  world.component<DropdownShownHighlight>();
  world.component<ColorPicker>().add(flecs::With, world.component<Transform2D>());
  world.component<ColorChanged>();
  world.component<ColorPickerReady>();
  world.component<Tabs>().add(flecs::With, world.component<Transform2D>());
  world.component<TabBar>();
  world.component<Tab>();
  world.component<TabsReady>();
  world.component<TabCloseRequested>();
  world.component<TabMoved>();
  world.component<TabDetachRequested>();
  world.component<TabMoveRequested>();
  world.component<TearingOff>();
  world.component<DetachedTabsWindow>();
  world.component<TabsOrigin>();
  world.component<TabClose>();
  world.component<NumberField>().add(flecs::With, world.component<Transform2D>());
  world.component<NumberFieldReady>();
  world.component<ProgressBar>().add(flecs::With, world.component<Transform2D>());
  world.component<ProgressBarReady>();
  world.component<ContextMenu>();
  world.component<MenuChosen>();
  world.component<ContextMenuPopup>();
  world.component<ContextMenuItem>();
  world.component<MenuSeparator>();
  world.component<OpenSubmenu>();
  world.component<ContextMenuReady>();
  world.component<SplitPane>().add(flecs::With, world.component<Transform2D>());
  world.component<SplitDivider>();
  world.component<SplitResized>();
  world.component<SplitPaneReady>();
  world.component<DividerDrag>();
  world.component<SplitShares>();
  world.component<DividerLine>();
  world.component<DockSpace>().add(flecs::With, world.component<Transform2D>());
  world.component<DockSide>();
  world.component<TabDockRequested>();
  world.component<DockPreview>();
  world.component<DockState>();
  world.component<DockSpaceReady>();
  world.component<TabDropMarker>();
  world.component<TreeView>().add(flecs::With, world.component<Transform2D>());
  world.component<TreeRow>();
  world.component<TreeArrow>();
  world.component<TreeIconPart>();
  world.component<TreeDropMarker>();
  world.component<TreeDrag>();
  world.component<TreeViewReady>();
  world.component<TreeSelectionChanged>();
  world.component<TreeExpanded>();
  world.component<TreeActivated>();
  world.component<Tooltip>();
  // Widgets that make their parts at set-up (copies make them again: cloneSubtree).
  const auto makesParts = [&world]<typename... C>() { (world.component<C>().template add<MakesParts>(), ...); };
  makesParts.operator()<Checkbox, ToggleSwitch, RadioGroup, Slider, Dropdown, ColorPicker, Tabs, NumberField,
                        ProgressBar, ContextMenu, SplitPane, DockSpace, TreeView, ResizeHandle>();
  world.component<TooltipPopup>();
  world.component<TooltipState>();
  if (!world.has<TooltipState>()) {
    world.set<TooltipState>({});
  }
  for (const auto watch : {watchWidget<Dropdown>, watchWidget<ContextMenu>, watchWidget<Checkbox>,
                           watchWidget<ToggleSwitch>, watchWidget<RadioGroup>, watchWidget<Tabs>,
                           watchWidget<NumberField>, watchWidget<Slider>, watchWidget<ColorPicker>,
                           watchWidget<ProgressBar>, watchWidget<TreeView>, watchWidget<SplitPane>}) {
    watch(world);
  }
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
    glm::mat3 parent{1.0F};
    for (flecs::entity p = e.parent(); p.id() != 0; p = p.parent()) {
      if (const WorldTransform2D* w = p.try_get<WorldTransform2D>()) {
        parent = w->matrix;
        break;
      }
    }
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
    if (std::abs(glm::determinant(parent)) < 1e-12F) {
      return;
    }
    transform.position += glm::vec2{glm::inverse(parent) * glm::vec3{shift, 0.0F}};
  });
}

}  // namespace

void updateWidgets(flecs::world& world, const IRenderer& renderer) {
  PLUM_ZONE_SCOPED;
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
