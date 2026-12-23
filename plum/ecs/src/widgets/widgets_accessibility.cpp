// SPDX-License-Identifier: MPL-2.0
// What screen readers get to know of the widgets, and what they can do with them (see
// access_kinds.hpp). A widget's node is described by its component; its parts are no nodes.
#include "widget_parts.hpp"
#include "access_kinds.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/widgets.hpp"

namespace plum::detail {
namespace {

using Description = std::optional<AccessDescription>;

// A leaf with a number that steps and can be set.
AccessDescription adjustable(flecs::entity e, AccessRole role) {
  AccessDescription d = accessLeaf(e, role);
  d.node.actions = {AccessAction::Increment, AccessAction::Decrement, AccessAction::SetValue};
  return d;
}

template <AccessRole role>
Description describeGroup(flecs::entity e, AccessBuild& /*build*/) {
  return accessGroup(e, role);
}

template <typename Popup>
flecs::entity popupOwner(flecs::entity popup) {
  return popup.get<Popup>().owner;
}

// --- One function per kind of entity; nullopt: no node ---

Description describeDropdownOption(flecs::entity e, AccessBuild& /*build*/) {
  const DropdownOption& option = e.get<DropdownOption>();
  const DropdownPopup* popup = widgetOf<DropdownPopup>(e.parent());
  const Dropdown* dropdown = popup != nullptr ? widgetOf<Dropdown>(popup->owner) : nullptr;
  const std::string* text = dropdown != nullptr ? itemAt(dropdown->options, option.index) : nullptr;
  if (text == nullptr) {
    return std::nullopt;
  }
  AccessDescription d = accessPressed(e, AccessRole::ListBoxOption, *text);
  d.node.selected = dropdown->multiple ? std::ranges::contains(dropdown->chosen, option.index)
                                       : dropdown->selected == option.index;
  d.node.disabled = std::ranges::contains(dropdown->disabled, option.index);
  return d;
}

Description describeMenuItem(flecs::entity e, AccessBuild& /*build*/) {
  const MenuItem* item = menuItemOf(e);
  if (item == nullptr || item->separator) {
    return std::nullopt;
  }
  AccessDescription d =
      accessPressed(e, item->checked ? AccessRole::MenuItemCheckBox : AccessRole::MenuItem, item->label);
  if (item->checked) {
    d.node.checked = true;
  }
  if (!item->submenu.empty()) {
    const ContextMenuState& menu = e.parent().get<ContextMenuPopup>().owner.get<ContextMenuState>();
    const ContextMenuItem& at = e.get<ContextMenuItem>();
    const OpenSubmenu* open = itemAt(menu.submenus, at.level);
    d.node.expanded = open != nullptr && open->item == at.index;  // opened by Click
  }
  d.node.disabled = !item->enabled;
  return d;
}

Description describeMenuBarTitle(flecs::entity e, AccessBuild& /*build*/) {
  const MenuBarTitle& title = e.get<MenuBarTitle>();
  const MenuBar* bar = widgetOf<MenuBar>(title.bar);
  const MenuItem* menu = bar != nullptr ? itemAt(bar->menus, title.index) : nullptr;
  if (menu == nullptr) {
    return std::nullopt;
  }
  AccessDescription d = accessPressed(e, AccessRole::MenuItem, menu->label);
  d.node.expanded = e.get<ContextMenuState>().open;
  d.node.disabled = !menu->enabled || menu->submenu.empty();
  return d;
}

Description describeCheckbox(flecs::entity e, AccessBuild& /*build*/) {
  const Checkbox& checkbox = e.get<Checkbox>();
  AccessDescription d = accessPressed(e, AccessRole::CheckBox, checkbox.label);
  d.node.checked = checkbox.checked;
  return d;
}

Description describeToggle(flecs::entity e, AccessBuild& /*build*/) {
  const ToggleSwitch& toggle = e.get<ToggleSwitch>();
  AccessDescription d = accessPressed(e, AccessRole::Switch, toggle.label);
  d.node.checked = toggle.on;
  return d;
}

Description describeRadioOption(flecs::entity e, AccessBuild& /*build*/) {
  const RadioOption& option = e.get<RadioOption>();
  const RadioGroup* radios = widgetOf<RadioGroup>(e.parent());
  const std::string* text = radios != nullptr ? itemAt(radios->options, option.index) : nullptr;
  if (text == nullptr) {
    return std::nullopt;
  }
  AccessDescription d = accessPressed(e, AccessRole::RadioButton, *text);
  d.node.checked = radios->selected == option.index;
  return d;
}

Description describeTab(flecs::entity e, AccessBuild& /*build*/) {
  const TabBar* bar = widgetOf<TabBar>(e.parent());
  const Tabs* tabs = bar != nullptr ? widgetOf<Tabs>(bar->owner) : nullptr;
  AccessDescription d = accessPressed(e, AccessRole::Tab, firstText(e));
  d.node.selected = tabs != nullptr && tabs->selected == e.get<Tab>().index;
  return d;
}

bool isTabPage(flecs::entity e) {
  const flecs::entity parent = e.parent();
  return parent.is_valid() && parent.has<Tabs>() && !e.has<Floating>() && e.has<Transform2D>();
}

Description describeSlider(flecs::entity e, AccessBuild& /*build*/) {
  const Slider& slider = e.get<Slider>();
  AccessDescription d = adjustable(e, AccessRole::Slider);
  d.node.number = slider.value;
  d.node.minimum = slider.min;
  d.node.maximum = slider.max;
  if (slider.step > 0.0F) {
    d.node.step = slider.step;
  }
  return d;
}

Description describeNumberField(flecs::entity e, AccessBuild& /*build*/) {
  const NumberField& number = e.get<NumberField>();
  AccessDescription d = adjustable(e, AccessRole::SpinButton);
  d.node.number = number.value;
  if (std::isfinite(number.min)) {
    d.node.minimum = number.min;
  }
  if (std::isfinite(number.max)) {
    d.node.maximum = number.max;
  }
  d.node.step = number.step;
  return d;
}

Description describeProgressBar(flecs::entity e, AccessBuild& /*build*/) {
  const ProgressBar& progress = e.get<ProgressBar>();
  AccessDescription d = accessLeaf(e, AccessRole::ProgressIndicator);
  if (!progress.indeterminate) {
    d.node.number = progress.value;
    d.node.minimum = 0.0;
    d.node.maximum = 1.0;
  }
  return d;
}

Description describeDropdown(flecs::entity e, AccessBuild& /*build*/) {
  AccessDescription d = accessPressed(e, AccessRole::ComboBox, {});
  d.node.value = firstText(e);  // what the control shows: the choice, "N selected" or the placeholder
  d.node.expanded = e.get<DropdownState>().open;
  return d;
}

// Its parts and the hex entry are nodes in it.
Description describeColorPicker(flecs::entity e, AccessBuild& /*build*/) {
  const ColorPicker& picker = e.get<ColorPicker>();
  AccessDescription d = accessGroup(e, AccessRole::ColorWell);
  d.node.value = colorToHex(picker.color, picker.alpha);
  return d;
}

float colorPartScale(ColorPart part) { return part == ColorPart::Hue ? 360.0F : 100.0F; }

Description describeColorPart(flecs::entity e, AccessBuild& /*build*/) {
  const ColorPartOf& of = e.get<ColorPartOf>();
  const ColorPicker* picker = widgetOf<ColorPicker>(of.picker);
  if (picker == nullptr) {
    return std::nullopt;
  }
  const glm::vec2 value = colorPartValue(of.picker, of.part);
  const float scale = colorPartScale(of.part);
  AccessDescription d = adjustable(e, AccessRole::Slider);
  switch (of.part) {
    case ColorPart::Field: {
      d.node.name = "Saturation and brightness";
      const glm::ivec2 percent{glm::round(value * 100.0F)};
      d.node.value = std::format("{} %, {} %", percent.x, percent.y);
      break;
    }
    case ColorPart::Hue:
      d.node.name = "Hue";
      break;
    case ColorPart::Alpha:
      d.node.name = "Opacity";
      break;
  }
  d.node.number = std::round(value.x * scale);
  d.node.minimum = 0.0;
  d.node.maximum = scale;
  d.node.step = kKeyStep * scale;
  return d;
}

Description describeDivider(flecs::entity e, AccessBuild& /*build*/) {
  const std::optional<DividerPosition> at = dividerPosition(e);
  if (!at) {
    return std::nullopt;
  }
  AccessDescription d = adjustable(e, AccessRole::Splitter);
  d.node.vertical = !e.parent().get<SplitPane>().vertical;  // the line runs across the panes' axis
  d.node.number = std::round(at->percent);
  d.node.minimum = std::round(at->lowest);
  d.node.maximum = std::round(at->highest);
  d.node.step = at->step;
  return d;
}

std::string tooltipText(flecs::entity e) {
  const Tooltip* tooltip = e.try_get<Tooltip>();
  return tooltip != nullptr ? tooltip->text : std::string{};
}

// --- What a screen reader does with them ---

// 1 or -1 for a step up or down; nullopt: another request.
std::optional<float> stepOf(const AccessActionRequest& request) {
  switch (request.action) {
    case AccessAction::Increment:
      return 1.0F;
    case AccessAction::Decrement:
      return -1.0F;
    default:
      return std::nullopt;
  }
}

bool actOnSlider(flecs::entity e, const AccessActionRequest& request) {
  if (const std::optional<float> direction = stepOf(request)) {
    stepSlider(e, *direction, e.get<Slider>().step <= 0.0F);
    return true;
  }
  if (request.action == AccessAction::SetValue && request.number) {
    setSliderValue(e, static_cast<float>(*request.number));
    return true;
  }
  if (request.action == AccessAction::Click) {  // no place on it is meant
    requestFocus(e.world(), e);
    return true;
  }
  return false;
}

// The field: its saturation, the brightness only by the keys.
bool actOnColorPart(flecs::entity e, const AccessActionRequest& request) {
  const ColorPartOf of = e.get<ColorPartOf>();
  const ColorPicker* picker = widgetOf<ColorPicker>(of.picker);
  if (picker == nullptr) {
    return true;
  }
  glm::vec2 value = colorPartValue(of.picker, of.part);
  if (const std::optional<float> direction = stepOf(request)) {
    value.x += *direction * kKeyStep;
  } else if (request.action == AccessAction::SetValue && request.number) {
    value.x = static_cast<float>(*request.number) / colorPartScale(of.part);
  } else if (request.action == AccessAction::Click) {
    requestFocus(e.world(), e);
    return true;
  } else {
    return false;
  }
  setColorPartValue(of.picker, of.part, value);
  return true;
}

// A number field's new value: clamped, snapped to its step, announced as the
// user's own changes are (ValueChanged).
void setNumber(flecs::entity e, float value) {
  NumberField& c = e.ensure<NumberField>();
  value = std::clamp(value, c.min, c.max);
  if (c.step > 0.0F) {
    value = std::clamp(c.min + std::round((value - c.min) / c.step) * c.step, c.min, c.max);
  }
  if (value == c.value) {
    return;
  }
  c.value = value;
  e.modified<NumberField>();
  e.emit<ValueChanged>({value});
}

bool actOnNumber(flecs::entity e, const AccessActionRequest& request) {
  if (const std::optional<float> direction = stepOf(request)) {
    const NumberField& c = e.get<NumberField>();
    float step = c.step;
    if (step <= 0.0F) {
      step = std::isfinite(c.max - c.min) ? (c.max - c.min) / 10.0F : 1.0F;
    }
    setNumber(e, c.value + (*direction * step));
    return true;
  }
  if (request.action == AccessAction::SetValue && request.number) {
    setNumber(e, static_cast<float>(*request.number));
    return true;
  }
  return false;
}

bool actOnDivider(flecs::entity e, const AccessActionRequest& request) {
  if (const std::optional<float> direction = stepOf(request)) {
    if (const std::optional<DividerPosition> at = dividerPosition(e)) {
      setDividerPosition(e, at->percent + (*direction * at->step));
    }
    return true;
  }
  if (request.action == AccessAction::SetValue && request.number) {
    setDividerPosition(e, static_cast<float>(*request.number));
    return true;
  }
  return false;
}

// A kind known by its component.
template <typename C>
void add(flecs::world& world, Description (*describe)(flecs::entity, AccessBuild&),
         bool (*act)(flecs::entity, const AccessActionRequest&) = nullptr) {
  addAccessKind(world, {.matches = isAccessKind<C>, .describe = describe, .act = act});
}

}  // namespace

void registerWidgetAccess(flecs::world& world) {
  addAccessKind(world, {.matches = isAccessKind<TooltipPopup>});  // no content: its text is the owner's description
  addAccessHelp(world, tooltipText);
  addAccessKind(world, {.matches = isAccessKind<DropdownPopup>,
                        .describe = describeGroup<AccessRole::ListBox>,
                        .owner = popupOwner<DropdownPopup>});
  addAccessKind(world, {.matches = isAccessKind<ContextMenuPopup>,
                        .describe = describeGroup<AccessRole::Menu>,
                        .owner = popupOwner<ContextMenuPopup>});
  add<DropdownOption>(world, describeDropdownOption);
  add<ContextMenuItem>(world, describeMenuItem);
  add<MenuBar>(world, describeGroup<AccessRole::MenuBar>);
  add<MenuBarTitle>(world, describeMenuBarTitle);
  add<Checkbox>(world, describeCheckbox);
  add<ToggleSwitch>(world, describeToggle);
  add<RadioGroup>(world, describeGroup<AccessRole::RadioGroup>);
  add<RadioOption>(world, describeRadioOption);
  add<Slider>(world, describeSlider, actOnSlider);
  add<NumberField>(world, describeNumberField, actOnNumber);
  add<ProgressBar>(world, describeProgressBar);
  add<Dropdown>(world, describeDropdown);
  add<TabBar>(world, describeGroup<AccessRole::TabList>);
  add<Tab>(world, describeTab);
  add<ColorPicker>(world, describeColorPicker);
  add<ColorPartOf>(world, describeColorPart, actOnColorPart);
  add<SplitDivider>(world, describeDivider, actOnDivider);
}

void registerTabPageAccess(flecs::world& world) {
  addAccessKind(world, {.matches = isTabPage, .describe = describeGroup<AccessRole::TabPanel>});
}

}  // namespace plum::detail
