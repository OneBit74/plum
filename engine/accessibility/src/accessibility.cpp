#include <cstdio>
#include <mutex>
#include <utility>
#include <vector>

#include "engine/accessibility/accessibility_component.hpp"

#if defined(ENGINE_HAS_ACCESSKIT) && defined(__APPLE__)
#define ENGINE_ACCESSKIT_MACOS 1
#include <accesskit.h>
#endif

namespace engine {
namespace {

#if !defined(ENGINE_ACCESSKIT_MACOS)
// Never active: platforms without an adapter yet (web, Windows, Linux for now) and builds
// without AccessKit.
class NoAccessibility final : public IAccessibility {
 public:
  INJECT(NoAccessibility()) = default;
  [[nodiscard]] bool active() const override { return false; }
  [[nodiscard]] std::uint64_t activations() const override { return 0; }
  void update(const AccessTreeUpdate&) override {}
  [[nodiscard]] std::vector<AccessActionRequest> takeActions() override { return {}; }
};
#endif

#if defined(ENGINE_ACCESSKIT_MACOS)

accesskit_role roleOf(AccessRole role) {
  switch (role) {
    case AccessRole::Window: return ACCESSKIT_ROLE_WINDOW;
    case AccessRole::Dialog: return ACCESSKIT_ROLE_DIALOG;
    case AccessRole::Group: return ACCESSKIT_ROLE_GROUP;
    case AccessRole::Label: return ACCESSKIT_ROLE_LABEL;
    case AccessRole::Image: return ACCESSKIT_ROLE_IMAGE;
    case AccessRole::Button: return ACCESSKIT_ROLE_BUTTON;
    case AccessRole::CheckBox: return ACCESSKIT_ROLE_CHECK_BOX;
    case AccessRole::Switch: return ACCESSKIT_ROLE_SWITCH;
    case AccessRole::RadioGroup: return ACCESSKIT_ROLE_RADIO_GROUP;
    case AccessRole::RadioButton: return ACCESSKIT_ROLE_RADIO_BUTTON;
    case AccessRole::Slider: return ACCESSKIT_ROLE_SLIDER;
    case AccessRole::SpinButton: return ACCESSKIT_ROLE_SPIN_BUTTON;
    case AccessRole::ProgressIndicator: return ACCESSKIT_ROLE_PROGRESS_INDICATOR;
    case AccessRole::ComboBox: return ACCESSKIT_ROLE_COMBO_BOX;
    case AccessRole::ListBox: return ACCESSKIT_ROLE_LIST_BOX;
    case AccessRole::ListBoxOption: return ACCESSKIT_ROLE_LIST_BOX_OPTION;
    case AccessRole::Menu: return ACCESSKIT_ROLE_MENU;
    case AccessRole::MenuItem: return ACCESSKIT_ROLE_MENU_ITEM;
    case AccessRole::MenuItemCheckBox: return ACCESSKIT_ROLE_MENU_ITEM_CHECK_BOX;
    case AccessRole::TabList: return ACCESSKIT_ROLE_TAB_LIST;
    case AccessRole::Tab: return ACCESSKIT_ROLE_TAB;
    case AccessRole::TabPanel: return ACCESSKIT_ROLE_TAB_PANEL;
    case AccessRole::TextInput: return ACCESSKIT_ROLE_TEXT_INPUT;
    case AccessRole::MultilineTextInput: return ACCESSKIT_ROLE_MULTILINE_TEXT_INPUT;
    case AccessRole::PasswordInput: return ACCESSKIT_ROLE_PASSWORD_INPUT;
    case AccessRole::ScrollView: return ACCESSKIT_ROLE_SCROLL_VIEW;
    case AccessRole::ColorWell: return ACCESSKIT_ROLE_COLOR_WELL;
    case AccessRole::Tooltip: return ACCESSKIT_ROLE_TOOLTIP;
    case AccessRole::Unknown: break;
  }
  return ACCESSKIT_ROLE_GENERIC_CONTAINER;
}

accesskit_action actionOf(AccessAction action) {
  switch (action) {
    case AccessAction::Click: return ACCESSKIT_ACTION_CLICK;
    case AccessAction::Focus: return ACCESSKIT_ACTION_FOCUS;
    case AccessAction::Increment: return ACCESSKIT_ACTION_INCREMENT;
    case AccessAction::Decrement: return ACCESSKIT_ACTION_DECREMENT;
    case AccessAction::SetValue: return ACCESSKIT_ACTION_SET_VALUE;
    case AccessAction::ShowContextMenu: return ACCESSKIT_ACTION_SHOW_CONTEXT_MENU;
  }
  return ACCESSKIT_ACTION_CLICK;
}

std::optional<AccessAction> fromAccessKit(accesskit_action action) {
  switch (action) {
    case ACCESSKIT_ACTION_CLICK: return AccessAction::Click;
    case ACCESSKIT_ACTION_FOCUS: return AccessAction::Focus;
    case ACCESSKIT_ACTION_INCREMENT: return AccessAction::Increment;
    case ACCESSKIT_ACTION_DECREMENT: return AccessAction::Decrement;
    case ACCESSKIT_ACTION_SET_VALUE: return AccessAction::SetValue;
    case ACCESSKIT_ACTION_SHOW_CONTEXT_MENU: return AccessAction::ShowContextMenu;
    default: return std::nullopt;
  }
}

accesskit_node* toAccessKit(const AccessNode& n) {
  accesskit_node* node = accesskit_node_new(roleOf(n.role));
  if (!n.name.empty()) {
    accesskit_node_set_label_with_length(node, n.name.data(), n.name.size());
  }
  if (!n.description.empty()) {
    accesskit_node_set_description_with_length(node, n.description.data(), n.description.size());
  }
  if (!n.value.empty()) {
    accesskit_node_set_value_with_length(node, n.value.data(), n.value.size());
  }
  if (!n.placeholder.empty()) {
    accesskit_node_set_placeholder_with_length(node, n.placeholder.data(), n.placeholder.size());
  }
  if (n.checked) {
    accesskit_node_set_toggled(node, *n.checked ? ACCESSKIT_TOGGLED_TRUE : ACCESSKIT_TOGGLED_FALSE);
  }
  if (n.expanded) {
    accesskit_node_set_expanded(node, *n.expanded);
  }
  if (n.selected) {
    accesskit_node_set_selected(node, *n.selected);
  }
  if (n.number) {
    accesskit_node_set_numeric_value(node, *n.number);
  }
  if (n.minimum) {
    accesskit_node_set_min_numeric_value(node, *n.minimum);
  }
  if (n.maximum) {
    accesskit_node_set_max_numeric_value(node, *n.maximum);
  }
  if (n.step) {
    accesskit_node_set_numeric_value_step(node, *n.step);
  }
  if (n.disabled) {
    accesskit_node_set_disabled(node);
  }
  if (n.modal) {
    accesskit_node_set_modal(node);
  }
  if (n.max != n.min) {
    accesskit_node_set_bounds(node, {n.min.x, n.min.y, n.max.x, n.max.y});
  }
  if (n.scale > 0.0F) {
    // AccessKit expects physical pixels: the window node scales its logical subtree.
    accesskit_node_set_transform(node, accesskit_affine_scale(n.scale));
  }
  if (!n.children.empty()) {
    accesskit_node_set_children(node, n.children.size(), n.children.data());
  }
  for (const AccessAction action : n.actions) {
    accesskit_node_add_action(node, actionOf(action));
  }
  return node;
}

// AccessKit's macOS adapter on the GLFW window's NSWindow. AppKit calls the callbacks on
// the main thread while events are processed (inside pollEvents/waitEvents); the queue is
// locked anyway, as other platforms' adapters call from other threads.
class AccessKitAccessibility final : public IAccessibility {
 public:
  INJECT(AccessKitAccessibility(IWindow* window, WindowConfig* config)) : window_(window), title_(config->title) {
    void* nsWindow = window->nativeHandle().window;
    if (nsWindow == nullptr) {
      return;
    }
    // Lets the window report the focused element of its content view (GLFW's class).
    accesskit_macos_add_focus_forwarder_to_window_class("GLFWWindow");
    adapter_ = accesskit_macos_subclassing_adapter_for_window(nsWindow, &activate, this, &act, this);
  }
  ~AccessKitAccessibility() override {
    if (adapter_ != nullptr) {
      accesskit_macos_subclassing_adapter_free(adapter_);
    }
  }
  AccessKitAccessibility(const AccessKitAccessibility&) = delete;
  AccessKitAccessibility& operator=(const AccessKitAccessibility&) = delete;
  AccessKitAccessibility(AccessKitAccessibility&&) = delete;
  AccessKitAccessibility& operator=(AccessKitAccessibility&&) = delete;

  [[nodiscard]] bool active() const override { return active_; }
  [[nodiscard]] std::uint64_t activations() const override { return activations_; }

  void update(const AccessTreeUpdate& changes) override {
    if (!active_ || adapter_ == nullptr) {
      return;
    }
    const bool focused = window_->isFocused();
    if (focused != windowFocused_) {
      windowFocused_ = focused;
      raise(accesskit_macos_subclassing_adapter_update_view_focus_state(adapter_, focused));
    }
    if (changes.nodes.empty() && changes.focus == sentFocus_) {
      return;
    }
    sentFocus_ = changes.focus;
    pending_ = &changes;
    raise(accesskit_macos_subclassing_adapter_update_if_active(adapter_, &factory, this));
    pending_ = nullptr;
  }

  [[nodiscard]] std::vector<AccessActionRequest> takeActions() override {
    const std::scoped_lock lock(mutex_);
    return std::exchange(actions_, {});
  }

 private:
  static void raise(accesskit_macos_queued_events* events) {
    if (events != nullptr) {
      accesskit_macos_queued_events_raise(events);
    }
  }

  // An assistive technology connected: the window node alone (the next frame sends the
  // rest, see UiSystem).
  static accesskit_tree_update* activate(void* userdata) {
    auto* self = static_cast<AccessKitAccessibility*>(userdata);
    self->active_ = true;
    ++self->activations_;
    self->sentFocus_ = kAccessWindowNode;
    self->window_->wake();
    accesskit_tree_update* update = accesskit_tree_update_with_focus(kAccessWindowNode);
    accesskit_tree_info* tree = accesskit_tree_info_new(kAccessWindowNode);
    accesskit_tree_info_set_toolkit_name(tree, "engine");
    accesskit_tree_update_set_tree_info(update, tree);
    const AccessNode window{.id = kAccessWindowNode, .role = AccessRole::Window, .name = self->title_,
                            .scale = self->window_->contentScale()};
    accesskit_tree_update_push_node(update, kAccessWindowNode, toAccessKit(window));
    return update;
  }

  static accesskit_tree_update* factory(void* userdata) {
    const AccessTreeUpdate& changes = *static_cast<AccessKitAccessibility*>(userdata)->pending_;
    accesskit_tree_update* update = accesskit_tree_update_with_capacity_and_focus(changes.nodes.size(), changes.focus);
    for (const AccessNode& node : changes.nodes) {
      accesskit_tree_update_push_node(update, node.id, toAccessKit(node));
    }
    return update;
  }

  static void act(accesskit_action_request* request, void* userdata) {
    auto* self = static_cast<AccessKitAccessibility*>(userdata);
    if (const std::optional<AccessAction> action = fromAccessKit(request->action)) {
      AccessActionRequest r{.action = *action, .target = request->target_node};
      if (request->data.has_value) {
        const accesskit_action_data& data = request->data.value;
        if (data.tag == ACCESSKIT_ACTION_DATA_VALUE && data.value != nullptr) {
          r.text = data.value;
        } else if (data.tag == ACCESSKIT_ACTION_DATA_NUMERIC_VALUE) {
          r.number = data.numeric_value;
        }
      }
      {
        const std::scoped_lock lock(self->mutex_);
        self->actions_.push_back(std::move(r));
      }
      self->window_->wake();
    }
    accesskit_action_request_free(request);
  }

  IWindow* window_;
  std::string title_;
  accesskit_macos_subclassing_adapter* adapter_{nullptr};
  bool active_{false};
  std::uint64_t activations_{0};
  bool windowFocused_{false};
  std::uint64_t sentFocus_{kAccessWindowNode};
  const AccessTreeUpdate* pending_{nullptr};
  std::mutex mutex_;
  std::vector<AccessActionRequest> actions_;
};

#endif

}  // namespace

fruit::Component<fruit::Required<IWindow, WindowConfig>, IAccessibility> getAccessibilityComponent() {
#if defined(ENGINE_ACCESSKIT_MACOS)
  return fruit::createComponent().bind<IAccessibility, AccessKitAccessibility>();
#else
  return fruit::createComponent().bind<IAccessibility, NoAccessibility>();
#endif
}

}  // namespace engine
