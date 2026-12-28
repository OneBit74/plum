// SPDX-License-Identifier: MPL-2.0
// Describes the widgets' components (see describe.hpp).
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "describe.hpp"
#include "widget_parts.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/selection.hpp"
#include "plum/ecs/table_view.hpp"
#include "plum/ecs/widgets.hpp"

namespace plum::detail {
namespace {

// Keys (TreeItem::key...) are plain numbers, but std::uint64_t is flecs::entity_t, which
// flecs describes as an entity (written as a path, and cleaned up as one when entities are
// deleted). Members and containers of keys therefore name flecs::U64 explicitly.
template <typename C, typename M>
std::size_t offsetIn(M C::* member) {
  const C probe{};
  return static_cast<std::size_t>(reinterpret_cast<const char*>(&(probe.*member)) -
                                  reinterpret_cast<const char*>(&probe));
}

void reflectKeys(const flecs::world& world) {
  using Keys = std::vector<std::uint64_t>;
  using Key = std::optional<std::uint64_t>;
  world.component<Keys>()
      .opaque(flecs::world{world}.vector(flecs::U64))
      .serialize([](const flecs::serializer* s, const Keys* value) {
        for (const std::uint64_t& key : *value) {
          s->value(flecs::U64, &key);
        }
        return 0;
      })
      .count([](const Keys* value) { return value->size(); })
      .resize([](Keys* value, std::size_t count) { value->resize(count); })
      .ensure_element([](Keys* value, std::size_t index) -> void* {
        if (value->size() <= index) {
          value->resize(index + 1);
        }
        return &(*value)[index];
      });
  world.component<Key>().set<OptionalType>({flecs::U64});
  world.component<Key>()
      .opaque(flecs::world{world}.vector(flecs::U64))
      .serialize([](const flecs::serializer* s, const Key* value) {
        return value->has_value() ? s->value(flecs::U64, &**value) : 0;
      })
      .count([](const Key* value) -> std::size_t { return value->has_value() ? 1 : 0; })
      .resize([](Key* value, std::size_t count) {
        if (count == 0) {
          value->reset();
        } else if (!value->has_value()) {
          value->emplace();
        }
      })
      .ensure_element([](Key* value, std::size_t /*index*/) -> void* {
        if (!value->has_value()) {
          value->emplace();
        }
        return &**value;
      });
}

}  // namespace

void describeWidgets(const flecs::world& world) {
  as<Checkbox>(world, kEditable)
      .member(&Checkbox::checked, "checked")
      .member(&Checkbox::label, "label")
      .member(&Checkbox::textSize, "textSize");
  as<ToggleSwitch>(world, kEditable)
      .member(&ToggleSwitch::on, "on")
      .member(&ToggleSwitch::label, "label")
      .member(&ToggleSwitch::textSize, "textSize");
  as<RadioGroup>(world, kEditable)
      .member(&RadioGroup::options, "options")
      .member(&RadioGroup::selected, "selected")
      .member(&RadioGroup::direction, "direction")
      .member(&RadioGroup::textSize, "textSize");
  as<Slider>(world, kEditable)
      .member(&Slider::value, "value")
      .member(&Slider::min, "min")
      .member(&Slider::max, "max")
      .member(&Slider::step, "step")
      .member(&Slider::knobSize, "knobSize")
      .member(&Slider::trackColor, "trackColor")
      .member(&Slider::knobColor, "knobColor");
  as<DropdownGroup>(world, kValue).member(&DropdownGroup::label, "label").member(&DropdownGroup::first, "first");
  reflectVector<DropdownGroup>(world);
  as<Dropdown>(world, kEditable)
      .member(&Dropdown::options, "options")
      .member(&Dropdown::selected, "selected")
      .member(&Dropdown::disabled, "disabled")
      .member(&Dropdown::groups, "groups")
      .member(&Dropdown::multiple, "multiple")
      .member(&Dropdown::chosen, "chosen")
      .member(&Dropdown::placeholder, "placeholder")
      .member(&Dropdown::textSize, "textSize")
      .member(&Dropdown::maxVisible, "maxVisible")
      .member(&Dropdown::color, "color")
      .member(&Dropdown::popupColor, "popupColor")
      .member(&Dropdown::textColor, "textColor")
      .member(&Dropdown::highlightColor, "highlightColor");
  as<ColorPicker>(world, kEditable)
      .member(&ColorPicker::color, "color")
      .member(&ColorPicker::alpha, "alpha")
      .member(&ColorPicker::size, "size");
  as<Tabs>(world, kEditable)
      .member(&Tabs::labels, "labels")
      .member(&Tabs::selected, "selected")
      .member(&Tabs::textSize, "textSize")
      .member(&Tabs::vertical, "vertical")
      .member(&Tabs::closable, "closable")
      .member(&Tabs::reorderable, "reorderable")
      .member(&Tabs::detachable, "detachable")
      .member(&Tabs::group, "group")
      .member(&Tabs::keys, "keys")
      .member(&Tabs::rememberClosed, "rememberClosed");
  as<NumberField>(world, kEditable)
      .member(&NumberField::value, "value")
      .member(&NumberField::min, "min")
      .member(&NumberField::max, "max")
      .member(&NumberField::step, "step")
      .member(&NumberField::decimals, "decimals")
      .member(&NumberField::buttons, "buttons")
      .member(&NumberField::scrub, "scrub")
      .member(&NumberField::width, "width")
      .member(&NumberField::textSize, "textSize");
  as<ProgressBar>(world, kEditable)
      .member(&ProgressBar::value, "value")
      .member(&ProgressBar::indeterminate, "indeterminate")
      .member(&ProgressBar::height, "height");
  as<Key>(world, kValue);
  as<MenuRole>(world, kValue);
  as<Shortcut>(world, kValue)
      .member(&Shortcut::key, "key")
      .member(&Shortcut::primary, "primary")
      .member(&Shortcut::shift, "shift")
      .member(&Shortcut::alt, "alt");
  // A menu item holds its submenu's items: the list type needs the members before them.
  as<MenuItem>(world, kValue)
      .member(&MenuItem::label, "label")
      .member(&MenuItem::enabled, "enabled")
      .member(&MenuItem::checked, "checked")
      .member(&MenuItem::separator, "separator");
  const flecs::entity menuItems = reflectVector<MenuItem>(world);
  world.component<MenuItem>()
      .member(&MenuItem::submenu, "submenu")
      .member(&MenuItem::shortcut, "shortcut")
      .member(&MenuItem::id, "id")
      .member(&MenuItem::role, "role");
  // The list copied its items' members when it was made: again, with all of them.
  world.entity(menuItems.get<EcsOpaque>().as_type).modified<flecs::Type>();
  as<ContextMenu>(world, kEditable)
      .member(&ContextMenu::items, "items")
      .member(&ContextMenu::textSize, "textSize")
      .member(&ContextMenu::submenuDelay, "submenuDelay");
  as<MenuBar>(world, kEditable)
      .member(&MenuBar::menus, "menus")
      .member(&MenuBar::textSize, "textSize")
      .member(&MenuBar::inWindow, "inWindow");
  as<Tooltip>(world, kEditable)
      .member(&Tooltip::text, "text")
      .member(&Tooltip::delay, "delay")
      .member(&Tooltip::textSize, "textSize")
      .member(&Tooltip::followPointer, "followPointer");
  reflectKeys(world);
  as<TreeItem>(world, kValue)
      .member(flecs::U64, "key", 0, offsetIn(&TreeItem::key))
      .member(&TreeItem::label, "label")
      .member(&TreeItem::depth, "depth")
      .member(&TreeItem::hasChildren, "hasChildren")
      .member(&TreeItem::icon, "icon")
      .member(&TreeItem::color, "color");
  reflectVector<TreeItem>(world);
  as<SelectionMode>(world, kValue);
  as<ItemSelection>(world, kValue)
      .member(&ItemSelection::mode, "mode")
      .member(&ItemSelection::keys, "keys")
      .member(&ItemSelection::current, "current")
      .member(&ItemSelection::anchor, "anchor");
  as<TreeView>(world, kEditable)
      .member(&TreeView::items, "items")
      .member(&TreeView::expanded, "expanded")
      .member(&TreeView::selected, "selected")
      .member(&TreeView::selection, "selection")
      .member(&TreeView::textSize, "textSize")
      .member(&TreeView::indent, "indent")
      .member(&TreeView::draggable, "draggable")
      .member(&TreeView::dragOut, "dragOut");
  as<TreeDropPlace>(world, kValue);
  as<ListView>(world, kEditable)
      .member(&ListView::selection, "selection")
      .member(&ListView::rowHeight, "rowHeight")
      .member(&ListView::fitRows, "fitRows");
  as<TableColumn>(world, kValue)
      .member(&TableColumn::title, "title")
      .member(&TableColumn::width, "width")
      .member(&TableColumn::minWidth, "minWidth")
      .member(&TableColumn::resizable, "resizable")
      .member(&TableColumn::sortable, "sortable")
      .member(&TableColumn::align, "align")
      .member(&TableColumn::key, "key");
  reflectVector<TableColumn>(world);
  as<TableSort>(world, kValue).member(&TableSort::column, "column").member(&TableSort::descending, "descending");
  as<TableView>(world, kEditable)
      .member(&TableView::columns, "columns")
      .member(&TableView::selection, "selection")
      .member(&TableView::sort, "sort")
      .member(&TableView::rowHeight, "rowHeight")
      .member(&TableView::fitRows, "fitRows")
      .member(&TableView::textSize, "textSize")
      .member(&TableView::widths, "widths")
      .member(&TableView::order, "order")
      .member(&TableView::reorderable, "reorderable")
      .member(&TableView::frozenColumns, "frozenColumns")
      .member(&TableView::cellCursor, "cellCursor")
      .member(&TableView::cursorColumn, "cursorColumn");
  as<ResizeHandle>(world, kEditable)
      .member(&ResizeHandle::target, "target")
      .member(&ResizeHandle::horizontal, "horizontal")
      .member(&ResizeHandle::vertical, "vertical")
      .member(&ResizeHandle::min, "min")
      .member(&ResizeHandle::max, "max")
      .member(&ResizeHandle::size, "size");
  as<SplitPane>(world, kEditable)
      .member(&SplitPane::vertical, "vertical")
      .member(&SplitPane::ratios, "ratios")
      .member(&SplitPane::minPane, "minPane")
      .member(&SplitPane::divider, "divider");
  as<SplitDivider>(world, kComputed).member(&SplitDivider::before, "before").member(&SplitDivider::after, "after");
  as<DockSpace>(world, kEditable).member(&DockSpace::group, "group").member(&DockSpace::rememberClosed, "rememberClosed");
  as<DockSide>(world, kValue);
  as<ReorderableChildren>(world, kEditable).member(&ReorderableChildren::kind, "kind");
  events<Reordered, Toggled, ValueChanged, SelectionChanged, ColorChanged, TabCloseRequested, TabMoved,
         TabDetachRequested, TabMoveRequested, MenuChosen, TreeSelectionChanged, TreeToggled, TreeActivated, TreeMoveRequested, TreeItemDragged, SplitResized, TabDockRequested, ListSelectionChanged, ListActivated, TableSortRequested, TableColumnResized, TableColumnMoved, TableCursorMoved, TableCellEdited>(world);
  internal<DropdownState, ColorPickerState, NumberFieldState, ProgressBarState, ContextMenuState, TreeViewState>(world);
  // Copied with the bar: a copy of one in the system's menu is Hidden too, and has to know why.
  as<MenuBarState>(world, kComputed).member(&MenuBarState::inSystemMenu, "inSystemMenu");
  internal<RadioOption, SliderKnob, DropdownPopup, DropdownOption, TabBar, Tab, TabClose, TabsOrigin, ClosedTabs, TearingOff,
           DetachedTabsWindow, ContextMenuPopup, ContextMenuItem, MenuSeparator, OpenSubmenu, MenuBarTitle, TooltipPopup, TreeRow, TreeArrow, TreeIconPart, TreeDropMarker, DockPreview, ListRow, RowSelected>(world);
  markColors(world.component<Slider>(), {"trackColor", "knobColor"});
  markColors(world.component<Dropdown>(), {"color", "popupColor", "textColor", "highlightColor"});
  markColors(world.component<ColorPicker>(), {"color"});
  inGroup<NumberField, Checkbox, ToggleSwitch, RadioGroup, Slider, Dropdown, ColorPicker, ProgressBar, TreeView, ListView, TableView>(
      world, ComponentGroup::Controls);
  inGroup<Tabs, MenuBar, SplitPane, DockSpace, ResizeHandle, ReorderableChildren>(world, ComponentGroup::Panels);
  inGroup<ContextMenu, Tooltip>(world, ComponentGroup::PopupsAndWindows);
}

}  // namespace plum::detail
