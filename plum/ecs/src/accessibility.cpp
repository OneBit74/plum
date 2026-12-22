#include "plum/ecs/accessibility.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <optional>
#include <utility>

#include "plum/core/profiling.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/widgets.hpp"
#include "widgets/widget_parts.hpp"

namespace plum {
namespace {

constexpr std::string_view kCheckMark = "✓";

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

// The texts of `e`'s direct children, in order.
std::vector<std::string> childTexts(flecs::entity e) {
  std::vector<std::string> texts;
  e.children([&](flecs::entity child) {
    if (const TextVisual* text = child.try_get<TextVisual>()) {
      texts.push_back(text->text);
    }
  });
  return texts;
}

void setBounds(flecs::entity e, AccessNode& node) {
  const WorldTransform2D* world = e.try_get<WorldTransform2D>();
  if (world == nullptr) {
    return;
  }
  glm::vec2 lo{0.0F};
  glm::vec2 hi{0.0F};
  if (const LayoutRect* rect = e.try_get<LayoutRect>()) {
    hi = rect->size;
  } else if (const BoxVisual* box = e.try_get<BoxVisual>()) {
    lo = -box->pivot * box->size;
    hi = lo + box->size;
  } else {
    return;
  }
  glm::vec2 min{std::numeric_limits<float>::infinity()};
  glm::vec2 max{-std::numeric_limits<float>::infinity()};
  for (const glm::vec2 corner : {lo, glm::vec2{hi.x, lo.y}, hi, glm::vec2{lo.x, hi.y}}) {
    const glm::vec2 p{world->matrix * glm::vec3{corner, 1.0F}};
    min = glm::min(min, p);
    max = glm::max(max, p);
  }
  node.min = min;
  node.max = max;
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

// What the engine knows `e` to be, from its components.
std::optional<Description> describe(flecs::entity e) {
  AccessNode n{.id = e.id()};
  bool leaf = true;
  const flecs::entity parent = e.parent();
  if (e.has<Modal>()) {
    n.role = AccessRole::Dialog;
    n.modal = true;
    n.name = firstText(e);
    leaf = false;
  } else if (e.has<DropdownPopup>()) {
    n.role = AccessRole::ListBox;
    leaf = false;
  } else if (e.has<ContextMenuPopup>()) {
    n.role = AccessRole::Menu;
    leaf = false;
  } else if (const DropdownOption* option = e.try_get<DropdownOption>()) {
    const DropdownPopup* popup = parent.is_valid() ? parent.try_get<DropdownPopup>() : nullptr;
    const Dropdown* d = popup != nullptr && popup->owner.is_alive() ? popup->owner.try_get<Dropdown>() : nullptr;
    if (d == nullptr || option->index < 0 || option->index >= static_cast<int>(d->options.size())) {
      return std::nullopt;
    }
    n.role = AccessRole::ListBoxOption;
    n.name = d->options[static_cast<std::size_t>(option->index)];
    n.selected = d->multiple ? std::ranges::contains(d->chosen, option->index) : d->selected == option->index;
    n.disabled = std::ranges::contains(d->disabled, option->index);
    n.actions.push_back(AccessAction::Click);
  } else if (e.has<ContextMenuItem>()) {
    if (e.has<MenuSeparator>()) {
      return std::nullopt;
    }
    // Rows are a check column, the label and (with a submenu) an arrow.
    const std::vector<std::string> texts = childTexts(e);
    const bool checked = !texts.empty() && texts[0] == kCheckMark;
    n.role = checked ? AccessRole::MenuItemCheckBox : AccessRole::MenuItem;
    n.name = texts.size() > 1 ? texts[1] : std::string{};
    if (checked) {
      n.checked = true;
    }
    if (texts.size() > 2) {
      n.expanded = false;  // has a submenu (opened by Click)
    }
    n.disabled = !e.has<Interactive>();
    n.actions.push_back(AccessAction::Click);
  } else if (const Checkbox* checkbox = e.try_get<Checkbox>()) {
    n.role = AccessRole::CheckBox;
    n.name = checkbox->label;
    n.checked = checkbox->checked;
    n.actions.push_back(AccessAction::Click);
  } else if (const ToggleSwitch* toggle = e.try_get<ToggleSwitch>()) {
    n.role = AccessRole::Switch;
    n.name = toggle->label;
    n.checked = toggle->on;
    n.actions.push_back(AccessAction::Click);
  } else if (e.has<RadioGroup>()) {
    n.role = AccessRole::RadioGroup;
    leaf = false;
  } else if (const RadioOption* radio = e.try_get<RadioOption>()) {
    const RadioGroup* group = parent.is_valid() ? parent.try_get<RadioGroup>() : nullptr;
    if (group == nullptr || radio->index < 0 || radio->index >= static_cast<int>(group->options.size())) {
      return std::nullopt;
    }
    n.role = AccessRole::RadioButton;
    n.name = group->options[static_cast<std::size_t>(radio->index)];
    n.checked = group->selected == radio->index;
    n.actions.push_back(AccessAction::Click);
  } else if (e.has<TreeView>()) {
    n.role = AccessRole::Tree;
    leaf = false;
  } else if (const TreeRow* row = e.try_get<TreeRow>()) {
    const TreeView* tree = parent.is_valid() ? parent.try_get<TreeView>() : nullptr;
    if (tree == nullptr || row->index < 0 || row->index >= static_cast<int>(tree->items.size())) {
      return std::nullopt;
    }
    const auto index = static_cast<std::size_t>(row->index);
    const TreeItem& item = tree->items[index];
    n.role = AccessRole::TreeItem;
    n.name = item.label;
    n.selected = tree->selected == item.key;
    n.level = item.depth + 1;
    if (item.hasChildren || (index + 1 < tree->items.size() && tree->items[index + 1].depth > item.depth)) {
      n.expanded = treeExpanded(*tree, item.key);
    }
    n.actions.push_back(AccessAction::Click);
  } else if (const Slider* slider = e.try_get<Slider>()) {
    n.role = AccessRole::Slider;
    n.number = slider->value;
    n.minimum = slider->min;
    n.maximum = slider->max;
    if (slider->step > 0.0F) {
      n.step = slider->step;
    }
    n.actions = {AccessAction::Increment, AccessAction::Decrement, AccessAction::SetValue};
  } else if (const NumberField* number = e.try_get<NumberField>()) {
    n.role = AccessRole::SpinButton;
    n.number = number->value;
    if (std::isfinite(number->min)) {
      n.minimum = number->min;
    }
    if (std::isfinite(number->max)) {
      n.maximum = number->max;
    }
    n.step = number->step;
    n.actions = {AccessAction::Increment, AccessAction::Decrement, AccessAction::SetValue};
  } else if (const ProgressBar* progress = e.try_get<ProgressBar>()) {
    n.role = AccessRole::ProgressIndicator;
    if (!progress->indeterminate) {
      n.number = progress->value;
      n.minimum = 0.0;
      n.maximum = 1.0;
    }
  } else if (const Dropdown* dropdown = e.try_get<Dropdown>()) {
    n.role = AccessRole::ComboBox;
    n.value = firstText(e);  // what the control shows: the choice, "N selected" or the placeholder
    n.expanded = dropdown->open;
    n.actions.push_back(AccessAction::Click);
  } else if (e.has<TabBar>()) {
    n.role = AccessRole::TabList;
    leaf = false;
  } else if (const Tab* tab = e.try_get<Tab>()) {
    const TabBar* bar = parent.is_valid() ? parent.try_get<TabBar>() : nullptr;
    const Tabs* tabs = bar != nullptr && bar->owner.is_alive() ? bar->owner.try_get<Tabs>() : nullptr;
    n.role = AccessRole::Tab;
    n.name = firstText(e);
    n.selected = tabs != nullptr && tabs->selected == tab->index;
    n.actions.push_back(AccessAction::Click);
  } else if (parent.is_valid() && parent.has<Tabs>() && !e.has<TabBar>() && !e.has<Floating>() &&
             e.has<Transform2D>()) {
    n.role = AccessRole::TabPanel;
    leaf = false;
  } else if (const TextField* field = e.try_get<TextField>()) {
    n.role = field->password ? AccessRole::PasswordInput
             : field->multiline ? AccessRole::MultilineTextInput
                                : AccessRole::TextInput;
    if (!field->password) {
      n.value = field->editor.text();
    }
    n.placeholder = field->placeholder;
    n.actions.push_back(AccessAction::SetValue);
  } else if (const ColorPicker* picker = e.try_get<ColorPicker>()) {
    n.role = AccessRole::ColorWell;
    n.value = colorToHex(picker->color, picker->alpha);
  } else if (e.has<Button>()) {
    n.role = AccessRole::Button;
    n.name = firstText(e);
    n.actions.push_back(AccessAction::Click);
  } else if (e.has<ScrollContainer>()) {
    n.role = AccessRole::ScrollView;
    leaf = false;
  } else if (e.has<SplitDivider>()) {
    const std::optional<detail::DividerPosition> at = detail::dividerPosition(e);
    if (!at) {
      return std::nullopt;
    }
    n.role = AccessRole::Splitter;
    n.vertical = !parent.get<SplitPane>().vertical;  // the line runs across the panes' axis
    n.number = std::round(at->percent);
    n.minimum = std::round(at->lowest);
    n.maximum = std::round(at->highest);
    n.step = at->step;
    n.actions = {AccessAction::Increment, AccessAction::Decrement, AccessAction::SetValue};
  } else if (e.has<StackingContext>()) {
    // A window inside the main window (makeWindow): a group named by its title.
    n.role = AccessRole::Group;
    n.name = firstText(e);
    leaf = false;
  } else if (e.has<Interactive>() && e.has<Focusable>()) {
    n.role = AccessRole::Button;
    n.name = firstText(e);
    n.actions.push_back(AccessAction::Click);
  } else if (const TextVisual* text = e.try_get<TextVisual>(); text != nullptr && !text->text.empty()) {
    n.role = AccessRole::Label;
    n.name = text->text;
  } else {
    return std::nullopt;
  }
  addFocusAction(e, n);
  return Description{std::move(n), leaf};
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

const char* roleName(AccessRole role) {
  switch (role) {
    case AccessRole::Unknown: return "Unknown";
    case AccessRole::Window: return "Window";
    case AccessRole::Dialog: return "Dialog";
    case AccessRole::Group: return "Group";
    case AccessRole::Label: return "Label";
    case AccessRole::Image: return "Image";
    case AccessRole::Button: return "Button";
    case AccessRole::CheckBox: return "CheckBox";
    case AccessRole::Switch: return "Switch";
    case AccessRole::RadioGroup: return "RadioGroup";
    case AccessRole::RadioButton: return "RadioButton";
    case AccessRole::Slider: return "Slider";
    case AccessRole::SpinButton: return "SpinButton";
    case AccessRole::ProgressIndicator: return "ProgressIndicator";
    case AccessRole::ComboBox: return "ComboBox";
    case AccessRole::ListBox: return "ListBox";
    case AccessRole::ListBoxOption: return "ListBoxOption";
    case AccessRole::Menu: return "Menu";
    case AccessRole::MenuItem: return "MenuItem";
    case AccessRole::MenuItemCheckBox: return "MenuItemCheckBox";
    case AccessRole::TabList: return "TabList";
    case AccessRole::Tab: return "Tab";
    case AccessRole::TabPanel: return "TabPanel";
    case AccessRole::TextInput: return "TextInput";
    case AccessRole::MultilineTextInput: return "MultilineTextInput";
    case AccessRole::PasswordInput: return "PasswordInput";
    case AccessRole::ScrollView: return "ScrollView";
    case AccessRole::ColorWell: return "ColorWell";
    case AccessRole::Tooltip: return "Tooltip";
    case AccessRole::Tree: return "Tree";
    case AccessRole::TreeItem: return "TreeItem";
    case AccessRole::Splitter: return "Splitter";
  }
  return "?";
}

glm::vec2 centerOf(flecs::entity e) {
  AccessNode bounds;
  setBounds(e, bounds);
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
  std::string line = roleName(node.role);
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

}  // namespace plum
