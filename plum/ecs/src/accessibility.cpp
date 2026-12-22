// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/accessibility.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <utility>

#include "describe.hpp"
#include "plum/core/profiling.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/render/affine2d.hpp"
#include "widgets/widget_parts.hpp"

namespace plum {
namespace {

// The first text in `e`'s subtree (depth first, skipping hidden parts).
std::string firstText(flecs::entity e) {
  if (e.has<Hidden>()) {
    return {};
  }
  if (const TextVisual* text = e.try_get<TextVisual>(); text != nullptr && !text->text.empty()) {
    return text->text;
  }
  std::string found;
  e.children([&](flecs::entity child) {
    if (found.empty()) {
      found = firstText(child);
    }
  });
  return found;
}

// Where the entity is, in window pixels: its upright bounds.
std::optional<ClipRect> boundsOf(flecs::entity e) {
  const WorldTransform2D* world = e.try_get<WorldTransform2D>();
  if (world == nullptr) {
    return std::nullopt;
  }
  if (const LayoutRect* rect = e.try_get<LayoutRect>()) {
    return transformedBounds(world->matrix, glm::vec2{0.0F}, rect->size);
  }
  if (const BoxVisual* box = e.try_get<BoxVisual>()) {
    const glm::vec2 topLeft = -box->pivot * box->size;
    return transformedBounds(world->matrix, topLeft, topLeft + box->size);
  }
  return std::nullopt;
}

void setBounds(flecs::entity e, AccessNode& node) {
  if (const std::optional<ClipRect> bounds = boundsOf(e)) {
    node.min = bounds->min;
    node.max = bounds->max;
  }
}

void addFocusAction(flecs::entity e, AccessNode& node) {
  if (e.has<Focusable>()) {
    node.actions.push_back(AccessAction::Focus);
  }
}

struct Description {
  AccessNode node;
  bool leaf{true};  // its parts are not nodes of their own
};

// A node whose parts are not nodes of their own.
Description leaf(flecs::entity e, AccessRole role, std::string name = {}) {
  return {.node = {.id = e.id(), .role = role, .name = std::move(name)}, .leaf = true};
}
// ... that is pressed.
Description pressed(flecs::entity e, AccessRole role, std::string name) {
  Description d = leaf(e, role, std::move(name));
  d.node.actions.push_back(AccessAction::Click);
  return d;
}
// A node with the nodes below it as its children.
Description group(flecs::entity e, AccessRole role, std::string name = {}) {
  return {.node = {.id = e.id(), .role = role, .name = std::move(name)}, .leaf = false};
}
// A leaf with a number that steps and can be set.
Description adjustable(flecs::entity e, AccessRole role) {
  Description d = leaf(e, role);
  d.node.actions = {AccessAction::Increment, AccessAction::Decrement, AccessAction::SetValue};
  return d;
}

// `items[index]` when there is one.
template <typename Item>
const Item* itemAt(const std::vector<Item>& items, int index) {
  return index >= 0 && index < static_cast<int>(items.size()) ? &items[static_cast<std::size_t>(index)] : nullptr;
}

// The component of the widget a part belongs to (null: it is gone).
template <typename Widget>
const Widget* widgetOf(flecs::entity owner) {
  return owner.is_valid() && owner.is_alive() ? owner.try_get<Widget>() : nullptr;
}

// --- One function per kind of entity; nullopt: no node ---

std::optional<Description> describeDropdownOption(flecs::entity e, const DropdownOption& option) {
  const DropdownPopup* popup = widgetOf<DropdownPopup>(e.parent());
  const Dropdown* dropdown = popup != nullptr ? widgetOf<Dropdown>(popup->owner) : nullptr;
  const std::string* text = dropdown != nullptr ? itemAt(dropdown->options, option.index) : nullptr;
  if (text == nullptr) {
    return std::nullopt;
  }
  Description d = pressed(e, AccessRole::ListBoxOption, *text);
  d.node.selected = dropdown->multiple ? std::ranges::contains(dropdown->chosen, option.index)
                                       : dropdown->selected == option.index;
  d.node.disabled = std::ranges::contains(dropdown->disabled, option.index);
  return d;
}

std::optional<Description> describeMenuItem(flecs::entity e) {
  const MenuItem* item = detail::menuItemOf(e);
  if (item == nullptr || item->separator) {
    return std::nullopt;
  }
  Description d = pressed(e, item->checked ? AccessRole::MenuItemCheckBox : AccessRole::MenuItem, item->label);
  if (item->checked) {
    d.node.checked = true;
  }
  if (!item->submenu.empty()) {
    d.node.expanded = false;  // opened by Click
  }
  d.node.disabled = !item->enabled;
  return d;
}

std::optional<Description> describeRadioOption(flecs::entity e, const RadioOption& option) {
  const RadioGroup* radios = widgetOf<RadioGroup>(e.parent());
  const std::string* text = radios != nullptr ? itemAt(radios->options, option.index) : nullptr;
  if (text == nullptr) {
    return std::nullopt;
  }
  Description d = pressed(e, AccessRole::RadioButton, *text);
  d.node.checked = radios->selected == option.index;
  return d;
}

std::optional<Description> describeTreeRow(flecs::entity e, const TreeRow& row) {
  const TreeView* tree = widgetOf<TreeView>(e.parent());
  const TreeItem* item = tree != nullptr ? itemAt(tree->items, row.index) : nullptr;
  if (item == nullptr) {
    return std::nullopt;
  }
  Description d = pressed(e, AccessRole::TreeItem, item->label);
  d.node.selected = tree->selected == item->key;
  d.node.level = item->depth + 1;
  const TreeItem* next = itemAt(tree->items, row.index + 1);
  if (item->hasChildren || (next != nullptr && next->depth > item->depth)) {
    d.node.expanded = treeExpanded(*tree, item->key);
  }
  return d;
}

Description describeTab(flecs::entity e, const Tab& tab) {
  const TabBar* bar = widgetOf<TabBar>(e.parent());
  const Tabs* tabs = bar != nullptr ? widgetOf<Tabs>(bar->owner) : nullptr;
  Description d = pressed(e, AccessRole::Tab, firstText(e));
  d.node.selected = tabs != nullptr && tabs->selected == tab.index;
  return d;
}

Description describeSlider(flecs::entity e, const Slider& slider) {
  Description d = adjustable(e, AccessRole::Slider);
  d.node.number = slider.value;
  d.node.minimum = slider.min;
  d.node.maximum = slider.max;
  if (slider.step > 0.0F) {
    d.node.step = slider.step;
  }
  return d;
}

Description describeNumberField(flecs::entity e, const NumberField& number) {
  Description d = adjustable(e, AccessRole::SpinButton);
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

Description describeProgressBar(flecs::entity e, const ProgressBar& progress) {
  Description d = leaf(e, AccessRole::ProgressIndicator);
  if (!progress.indeterminate) {
    d.node.number = progress.value;
    d.node.minimum = 0.0;
    d.node.maximum = 1.0;
  }
  return d;
}

Description describeDropdown(flecs::entity e, const Dropdown& dropdown) {
  Description d = pressed(e, AccessRole::ComboBox, {});
  d.node.value = firstText(e);  // what the control shows: the choice, "N selected" or the placeholder
  d.node.expanded = dropdown.open;
  return d;
}

Description describeTextField(flecs::entity e, const TextField& field) {
  Description d = leaf(e, field.password    ? AccessRole::PasswordInput
                          : field.multiline ? AccessRole::MultilineTextInput
                                            : AccessRole::TextInput);
  if (!field.password) {
    d.node.value = field.editor.text();
  }
  d.node.placeholder = field.placeholder;
  d.node.actions.push_back(AccessAction::SetValue);
  return d;
}

std::optional<Description> describeDivider(flecs::entity e) {
  const std::optional<detail::DividerPosition> at = detail::dividerPosition(e);
  if (!at) {
    return std::nullopt;
  }
  Description d = adjustable(e, AccessRole::Splitter);
  d.node.vertical = !e.parent().get<SplitPane>().vertical;  // the line runs across the panes' axis
  d.node.number = std::round(at->percent);
  d.node.minimum = std::round(at->lowest);
  d.node.maximum = std::round(at->highest);
  d.node.step = at->step;
  return d;
}

bool isTabPage(flecs::entity e) {
  const flecs::entity parent = e.parent();
  return parent.is_valid() && parent.has<Tabs>() && !e.has<Floating>() && e.has<Transform2D>();
}

// The first kind that fits: parts of widgets, then widgets, then what the entity is by its
// visuals and input. The order matters (a tab's page may be a scroll container).
std::optional<Description> describeKind(flecs::entity e) {
  if (e.has<Modal>()) {
    Description d = group(e, AccessRole::Dialog, firstText(e));
    d.node.modal = true;
    return d;
  }
  if (e.has<DropdownPopup>()) {
    return group(e, AccessRole::ListBox);
  }
  if (e.has<ContextMenuPopup>()) {
    return group(e, AccessRole::Menu);
  }
  if (const DropdownOption* option = e.try_get<DropdownOption>()) {
    return describeDropdownOption(e, *option);
  }
  if (e.has<ContextMenuItem>()) {
    return describeMenuItem(e);
  }
  if (const Checkbox* checkbox = e.try_get<Checkbox>()) {
    Description d = pressed(e, AccessRole::CheckBox, checkbox->label);
    d.node.checked = checkbox->checked;
    return d;
  }
  if (const ToggleSwitch* toggle = e.try_get<ToggleSwitch>()) {
    Description d = pressed(e, AccessRole::Switch, toggle->label);
    d.node.checked = toggle->on;
    return d;
  }
  if (e.has<RadioGroup>()) {
    return group(e, AccessRole::RadioGroup);
  }
  if (const RadioOption* radio = e.try_get<RadioOption>()) {
    return describeRadioOption(e, *radio);
  }
  if (e.has<TreeView>()) {
    return group(e, AccessRole::Tree);
  }
  if (const TreeRow* row = e.try_get<TreeRow>()) {
    return describeTreeRow(e, *row);
  }
  if (const Slider* slider = e.try_get<Slider>()) {
    return describeSlider(e, *slider);
  }
  if (const NumberField* number = e.try_get<NumberField>()) {
    return describeNumberField(e, *number);
  }
  if (const ProgressBar* progress = e.try_get<ProgressBar>()) {
    return describeProgressBar(e, *progress);
  }
  if (const Dropdown* dropdown = e.try_get<Dropdown>()) {
    return describeDropdown(e, *dropdown);
  }
  if (e.has<TabBar>()) {
    return group(e, AccessRole::TabList);
  }
  if (const Tab* tab = e.try_get<Tab>()) {
    return describeTab(e, *tab);
  }
  if (isTabPage(e)) {
    return group(e, AccessRole::TabPanel);
  }
  if (const TextField* field = e.try_get<TextField>()) {
    return describeTextField(e, *field);
  }
  if (const ColorPicker* picker = e.try_get<ColorPicker>()) {
    Description d = leaf(e, AccessRole::ColorWell);
    d.node.value = colorToHex(picker->color, picker->alpha);
    return d;
  }
  if (e.has<Button>()) {
    return pressed(e, AccessRole::Button, firstText(e));
  }
  if (e.has<ScrollContainer>()) {
    return group(e, AccessRole::ScrollView);
  }
  if (e.has<SplitDivider>()) {
    return describeDivider(e);
  }
  if (e.has<StackingContext>()) {
    // A window inside the main window (makeWindow): a group named by its title.
    return group(e, AccessRole::Group, firstText(e));
  }
  if (e.has<Interactive>() && e.has<Focusable>()) {
    return pressed(e, AccessRole::Button, firstText(e));
  }
  if (const TextVisual* text = e.try_get<TextVisual>(); text != nullptr && !text->text.empty()) {
    return leaf(e, AccessRole::Label, text->text);
  }
  return std::nullopt;
}

// What the engine knows `e` to be, from its components.
std::optional<Description> describe(flecs::entity e) {
  std::optional<Description> description = describeKind(e);
  if (description) {
    addFocusAction(e, description->node);
  }
  return description;
}

// Engine overlays that are not content.
bool skipped(flecs::entity e) {
  if (e.has<Hidden>() || e.has<FocusRing>() || e.has<ScrollbarTrack>() || e.has<TooltipPopup>()) {
    return true;
  }
  const Accessible* accessible = e.try_get<Accessible>();
  return accessible != nullptr && accessible->hidden;
}

class TreeBuilder {
 public:
  explicit TreeBuilder(float contentScale) {
    nodes_.push_back({.id = kAccessWindowNode, .role = AccessRole::Window, .scale = contentScale});
  }

  void visit(flecs::entity e, std::size_t parent) {
    if (skipped(e)) {
      return;
    }
    // Popups hang under the scene's top entity; they are listed under their owner.
    if (const DropdownPopup* popup = e.try_get<DropdownPopup>()) {
      deferred_.emplace_back(e, popup->owner);
      return;
    }
    if (const ContextMenuPopup* popup = e.try_get<ContextMenuPopup>()) {
      deferred_.emplace_back(e, popup->owner);
      return;
    }
    std::optional<Description> description = describe(e);
    const Accessible* accessible = e.try_get<Accessible>();
    if (!description && accessible != nullptr && accessible->role != AccessRole::Unknown) {
      description = Description{AccessNode{.id = e.id()}, false};
    }
    if (!description) {
      e.children([&](flecs::entity child) { visit(child, parent); });
      return;
    }
    AccessNode& node = description->node;
    if (accessible != nullptr) {
      if (accessible->role != AccessRole::Unknown) {
        node.role = accessible->role;
      }
      if (!accessible->name.empty()) {
        node.name = accessible->name;
      }
      node.description = accessible->description;
    }
    if (node.description.empty()) {
      if (const Tooltip* tooltip = e.try_get<Tooltip>()) {
        node.description = tooltip->text;
      }
    }
    setBounds(e, node);
    const std::size_t index = add(std::move(node), parent);
    if (!description->leaf) {
      e.children([&](flecs::entity child) { visit(child, index); });
    }
  }

  // Attaches the popups under their owners (or the window when the owner is no node).
  void finish() {
    for (std::size_t i = 0; i < deferred_.size(); ++i) {  // popups may defer more (none today)
      const auto [popup, owner] = deferred_[i];
      const auto found = owner.is_valid() ? index_.find(owner.id()) : index_.end();
      const std::size_t parent = found != index_.end() ? found->second : 0;
      std::optional<Description> description = describe(popup);
      if (!description) {
        continue;
      }
      setBounds(popup, description->node);
      const std::size_t index = add(std::move(description->node), parent);
      popup.children([&](flecs::entity child) { visit(child, index); });
    }
  }

  [[nodiscard]] std::uint64_t focusNode(flecs::entity focused) const {
    for (flecs::entity e = focused; e.is_valid() && e.id() != 0; e = e.parent()) {
      if (index_.contains(e.id())) {
        return e.id();
      }
    }
    return kAccessWindowNode;
  }

  std::vector<AccessNode> take() { return std::move(nodes_); }

 private:
  std::size_t add(AccessNode node, std::size_t parent) {
    const std::size_t index = nodes_.size();
    nodes_[parent].children.push_back(node.id);
    index_[node.id] = index;
    nodes_.push_back(std::move(node));
    return index;
  }

  std::vector<AccessNode> nodes_;
  std::unordered_map<std::uint64_t, std::size_t> index_;
  std::vector<std::pair<flecs::entity, flecs::entity>> deferred_;
};

glm::vec2 centerOf(flecs::entity e) {
  const ClipRect bounds = boundsOf(e).value_or(ClipRect{glm::vec2{0.0F}, glm::vec2{0.0F}});
  return (bounds.min + bounds.max) * 0.5F;
}

// A slider's or number field's new value: clamped, snapped to its step, announced as the
// user's own changes are (ValueChanged).
template <typename C>
void setNumber(flecs::entity e, float value) {
  C& c = e.ensure<C>();
  value = std::clamp(value, c.min, c.max);
  if (c.step > 0.0F) {
    value = std::clamp(c.min + std::round((value - c.min) / c.step) * c.step, c.min, c.max);
  }
  if (value == c.value) {
    return;
  }
  c.value = value;
  e.modified<C>();
  e.emit<ValueChanged>({value});
}

template <typename C>
void stepNumber(flecs::entity e, float direction) {
  const C& c = e.get<C>();
  float step = c.step;
  if (step <= 0.0F) {
    step = std::isfinite(c.max - c.min) ? (c.max - c.min) / 10.0F : 1.0F;
  }
  setNumber<C>(e, c.value + direction * step);
}

}  // namespace

std::vector<AccessNode> buildAccessTree(flecs::entity root, float contentScale, flecs::entity focused,
                                        std::uint64_t* focusNode) {
  PLUM_ZONE_SCOPED;
  TreeBuilder builder(contentScale);
  root.children([&](flecs::entity child) { builder.visit(child, 0); });
  builder.finish();
  if (focusNode != nullptr) {
    *focusNode = builder.focusNode(focused);
  }
  return builder.take();
}

std::size_t AccessTreeSender::send(flecs::entity root, IAccessibility& access, float contentScale,
                                   flecs::entity focused) {
  if (!access.active()) {
    return 0;
  }
  PLUM_ZONE_SCOPED;
  if (access.activations() != activations_) {
    activations_ = access.activations();
    sent_.clear();  // a new connection knows only the window node: send everything
  }
  AccessTreeUpdate update;
  std::vector<AccessNode> nodes = buildAccessTree(root, contentScale, focused, &update.focus);
  std::unordered_map<std::uint64_t, AccessNode> now;
  now.reserve(nodes.size());
  for (AccessNode& node : nodes) {
    const auto old = sent_.find(node.id);
    if (old == sent_.end() || old->second != node) {
      update.nodes.push_back(node);
    }
    const std::uint64_t id = node.id;
    now.emplace(id, std::move(node));
  }
  sent_ = std::move(now);
  access.update(update);
  return update.nodes.size();
}

bool applyAccessActions(flecs::entity root, std::span<const AccessActionRequest> requests) {
  flecs::world world = root.world();
  bool applied = false;
  for (const AccessActionRequest& request : requests) {
    if (request.target == kAccessWindowNode || !world.is_alive(request.target)) {
      continue;
    }
    const flecs::entity e = world.entity(request.target);
    if (blockedByModal(e, activeModal(root))) {
      continue;
    }
    emitUserAction(e);  // each screen-reader action is an action of its own
    switch (request.action) {
      case AccessAction::Click: {
        Click click{.position = centerOf(e)};
        bubble(e, click);
        break;
      }
      case AccessAction::Focus:
        requestFocus(world, e);
        break;
      case AccessAction::Increment:
      case AccessAction::Decrement: {
        const float direction = request.action == AccessAction::Increment ? 1.0F : -1.0F;
        if (e.has<Slider>()) {
          stepNumber<Slider>(e, direction);
        } else if (e.has<NumberField>()) {
          stepNumber<NumberField>(e, direction);
        } else if (const auto at = e.has<SplitDivider>() ? detail::dividerPosition(e) : std::nullopt) {
          detail::setDividerPosition(e, at->percent + (direction * at->step));
        }
        break;
      }
      case AccessAction::SetValue:
        if (request.number && e.has<Slider>()) {
          setNumber<Slider>(e, static_cast<float>(*request.number));
        } else if (request.number && e.has<NumberField>()) {
          setNumber<NumberField>(e, static_cast<float>(*request.number));
        } else if (request.number && e.has<SplitDivider>()) {
          detail::setDividerPosition(e, static_cast<float>(*request.number));
        } else if (e.has<TextField>()) {
          e.ensure<TextField>().editor.setText(request.text);
          e.modified<TextField>();
          e.emit<TextChanged>();
        }
        break;
      case AccessAction::ShowContextMenu: {
        AccessNode bounds;
        setBounds(e, bounds);
        ContextRequested context{.position = {bounds.min.x, bounds.max.y}};
        bubble(e, context);
        break;
      }
    }
    applied = true;
  }
  return applied;
}

std::string describeAccessNode(const AccessNode& node) {
  std::string line = accessRoleName(node.role);
  if (!node.name.empty()) {
    line += std::format(" \"{}\"", node.name);
  }
  if (!node.value.empty()) {
    line += std::format(" = \"{}\"", node.value);
  }
  if (node.number) {
    line += std::format(" = {:g}", *node.number);
  }
  if (node.checked) {
    line += *node.checked ? " checked" : " unchecked";
  }
  if (node.selected && *node.selected) {
    line += " selected";
  }
  if (node.expanded) {
    line += *node.expanded ? " expanded" : " collapsed";
  }
  if (node.level) {
    line += std::format(" level {}", *node.level);
  }
  if (node.disabled) {
    line += " disabled";
  }
  return line;
}

void registerAccessibilityComponents(flecs::world& world) { world.component<Accessible>(); }

void detail::describeAccessibility(flecs::world& world) {
  as<AccessRole>(world, kValue);
  as<Accessible>(world, kEditable)
      .member(&Accessible::role, "role")
      .member(&Accessible::name, "name")
      .member(&Accessible::description, "description")
      .member(&Accessible::hidden, "hidden");
  inGroup<Accessible>(world, ComponentGroup::Other);
}

}  // namespace plum
