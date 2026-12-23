// SPDX-License-Identifier: MPL-2.0
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "plum/accessibility/accessibility_component.hpp"

#if defined(PLUM_HAS_ACCESSKIT) && defined(__APPLE__)
#define PLUM_ACCESSKIT_MACOS 1
#include <accesskit.h>
#endif

#if defined(__EMSCRIPTEN__)
// accessibility_web.js
extern "C" {
void plum_a11y_update(const char* json);
char* plum_a11y_take();
}
#endif

namespace plum {
namespace {

#if !defined(PLUM_ACCESSKIT_MACOS) && !defined(__EMSCRIPTEN__)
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

#if defined(__EMSCRIPTEN__)

void appendJsonString(std::string& out, std::string_view text) {
  out += '"';
  for (const char c : text) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          char escaped[8];
          std::snprintf(escaped, sizeof escaped, "\\u%04x", c);
          out += escaped;
        } else {
          out += c;  // UTF-8 passes through
        }
    }
  }
  out += '"';
}

void appendNumber(std::string& out, const char* key, double value) {
  char buffer[64];
  std::snprintf(buffer, sizeof buffer, ",\"%s\":%.17g", key, value);
  out += buffer;
}

// The update as JSON for accessibility_web.js (ids are flecs ids below 2^53, exact in JS).
std::string toJson(const AccessTreeUpdate& changes, const std::string& title) {
  std::string out = "{\"focus\":" + std::to_string(changes.focus) + ",\"nodes\":[";
  bool first = true;
  for (const AccessNode& n : changes.nodes) {
    out += first ? "{" : ",{";
    first = false;
    out += "\"id\":" + std::to_string(n.id) + ",\"role\":\"" + accessRoleName(n.role) + "\",\"name\":";
    appendJsonString(out, accessNodeName(n, title));
    out += ",\"value\":";
    appendJsonString(out, n.value);
    out += ",\"description\":";
    appendJsonString(out, n.description);
    out += ",\"placeholder\":";
    appendJsonString(out, n.placeholder);
    if (!n.keyShortcuts.empty()) {
      out += ",\"keyShortcuts\":";
      appendJsonString(out, n.keyShortcuts);
    }
    const auto flag = [&out](const char* key, std::optional<bool> value) {
      if (value) {
        out += std::string{",\""} + key + "\":" + (*value ? "true" : "false");
      }
    };
    flag("checked", n.checked);
    flag("expanded", n.expanded);
    flag("selected", n.selected);
    flag("vertical", n.vertical);
    flag("disabled", n.disabled);
    flag("modal", n.modal);
    flag("multiselectable", n.multiselectable ? std::optional{true} : std::nullopt);
    flag("focusable", std::ranges::find(n.actions, AccessAction::Focus) != n.actions.end() ||
                          std::ranges::find(n.actions, AccessAction::Click) != n.actions.end());
    const auto number = [&out](const char* key, const auto& value) {
      if (value) {
        appendNumber(out, key, static_cast<double>(*value));
      }
    };
    number("level", n.level);
    number("setPosition", n.setPosition);
    number("setSize", n.setSize);
    number("rowCount", n.rowCount);
    number("columnCount", n.columnCount);
    number("rowIndex", n.rowIndex);
    number("columnIndex", n.columnIndex);
    number("number", n.number);
    number("minimum", n.minimum);
    number("maximum", n.maximum);
    if (n.sort) {
      out += *n.sort == AccessSort::Ascending    ? ",\"sort\":\"ascending\""
             : *n.sort == AccessSort::Descending ? ",\"sort\":\"descending\""
                                                 : ",\"sort\":\"other\"";
    }
    if (n.live != AccessLive::Off) {
      out += n.live == AccessLive::Polite ? ",\"live\":\"polite\"" : ",\"live\":\"assertive\"";
    }
    char bounds[160];
    std::snprintf(bounds, sizeof bounds, ",\"bounds\":[%.3f,%.3f,%.3f,%.3f]", static_cast<double>(n.min.x),
                  static_cast<double>(n.min.y), static_cast<double>(n.max.x), static_cast<double>(n.max.y));
    out += bounds;
    out += ",\"children\":[";
    for (std::size_t i = 0; i < n.children.size(); ++i) {
      out += (i == 0 ? "" : ",") + std::to_string(n.children[i]);
    }
    out += "]}";
  }
  out += "]}";
  return out;
}

// The browser: a hidden copy of the tree in the page (accessibility_web.js). Browsers do
// not tell a page whether a screen reader runs, so it is always active; apps that want no
// accessibility do not install the component.
class WebAccessibility final : public IAccessibility {
 public:
  INJECT(WebAccessibility(WindowConfig* config)) : title_(config->title) {}

  [[nodiscard]] bool active() const override { return true; }
  [[nodiscard]] std::uint64_t activations() const override { return 1; }
  [[nodiscard]] bool takesText() const override { return false; }  // no way to tell a browser
  void update(const AccessTreeUpdate& changes) override {
    if (changes.nodes.empty() && changes.focus == sentFocus_) {
      return;
    }
    sentFocus_ = changes.focus;
    plum_a11y_update(toJson(changes, title_).c_str());
  }
  [[nodiscard]] std::vector<AccessActionRequest> takeActions() override {
    std::vector<AccessActionRequest> requests;
    char* text = plum_a11y_take();
    if (text == nullptr) {
      return requests;
    }
    // Lines "c <id>" (a screen reader pressed it) and "f <id>" (it moved focus there).
    std::string_view rest{text};
    while (!rest.empty()) {
      const std::size_t end = rest.find('\n');
      const std::string_view line = rest.substr(0, end);
      rest = end == std::string_view::npos ? std::string_view{} : rest.substr(end + 1);
      if (line.size() > 2) {
        const std::uint64_t id = std::strtoull(std::string{line.substr(2)}.c_str(), nullptr, 10);
        requests.push_back({.action = line[0] == 'f' ? AccessAction::Focus : AccessAction::Click, .target = id});
      }
    }
    std::free(text);
    return requests;
  }

 private:
  std::string title_;
  std::uint64_t sentFocus_{~std::uint64_t{0}};
};

#endif

#if defined(PLUM_ACCESSKIT_MACOS)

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
    case AccessRole::MenuBar:
      return ACCESSKIT_ROLE_MENU_BAR;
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
    case AccessRole::Tree: return ACCESSKIT_ROLE_TREE;
    case AccessRole::TreeItem: return ACCESSKIT_ROLE_TREE_ITEM;
    case AccessRole::Splitter: return ACCESSKIT_ROLE_SPLITTER;
    case AccessRole::List:
      return ACCESSKIT_ROLE_LIST;
    case AccessRole::ListItem:
      return ACCESSKIT_ROLE_LIST_ITEM;
    case AccessRole::Table:
      return ACCESSKIT_ROLE_TABLE;
    case AccessRole::Grid:
      return ACCESSKIT_ROLE_GRID;
    case AccessRole::Row:
      return ACCESSKIT_ROLE_ROW;
    case AccessRole::Cell:
      return ACCESSKIT_ROLE_CELL;
    case AccessRole::GridCell:
      return ACCESSKIT_ROLE_GRID_CELL;
    case AccessRole::ColumnHeader:
      return ACCESSKIT_ROLE_COLUMN_HEADER;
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
    case AccessAction::Expand:
      return ACCESSKIT_ACTION_EXPAND;
    case AccessAction::Collapse:
      return ACCESSKIT_ACTION_COLLAPSE;
    case AccessAction::Custom:
      return ACCESSKIT_ACTION_CUSTOM_ACTION;
    case AccessAction::ScrollIntoView:
      return ACCESSKIT_ACTION_SCROLL_INTO_VIEW;
    case AccessAction::ScrollUp:
      return ACCESSKIT_ACTION_SCROLL_UP;
    case AccessAction::ScrollDown:
      return ACCESSKIT_ACTION_SCROLL_DOWN;
    case AccessAction::ScrollLeft:
      return ACCESSKIT_ACTION_SCROLL_LEFT;
    case AccessAction::ScrollRight:
      return ACCESSKIT_ACTION_SCROLL_RIGHT;
    case AccessAction::SetScrollOffset:
      return ACCESSKIT_ACTION_SET_SCROLL_OFFSET;
    case AccessAction::SetTextSelection:
      return ACCESSKIT_ACTION_SET_TEXT_SELECTION;
    case AccessAction::ReplaceSelectedText:
      return ACCESSKIT_ACTION_REPLACE_SELECTED_TEXT;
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
    case ACCESSKIT_ACTION_EXPAND:
      return AccessAction::Expand;
    case ACCESSKIT_ACTION_COLLAPSE:
      return AccessAction::Collapse;
    case ACCESSKIT_ACTION_CUSTOM_ACTION:
      return AccessAction::Custom;
    case ACCESSKIT_ACTION_SCROLL_INTO_VIEW:
      return AccessAction::ScrollIntoView;
    case ACCESSKIT_ACTION_SCROLL_UP:
      return AccessAction::ScrollUp;
    case ACCESSKIT_ACTION_SCROLL_DOWN:
      return AccessAction::ScrollDown;
    case ACCESSKIT_ACTION_SCROLL_LEFT:
      return AccessAction::ScrollLeft;
    case ACCESSKIT_ACTION_SCROLL_RIGHT:
      return AccessAction::ScrollRight;
    case ACCESSKIT_ACTION_SET_SCROLL_OFFSET:
      return AccessAction::SetScrollOffset;
    case ACCESSKIT_ACTION_SET_TEXT_SELECTION:
      return AccessAction::SetTextSelection;
    case ACCESSKIT_ACTION_REPLACE_SELECTED_TEXT:
      return AccessAction::ReplaceSelectedText;
    default: return std::nullopt;
  }
}

// Levels, positions and indices count from 1 in the engine (as in ARIA), from 0 in AccessKit.
std::size_t fromZero(int index) { return static_cast<std::size_t>(std::max(index, 1) - 1); }
std::size_t countOf(int count) { return static_cast<std::size_t>(std::max(count, 0)); }

void setPlace(accesskit_node* node, const AccessNode& n) {
  if (n.level) {
    accesskit_node_set_level(node, fromZero(*n.level));
  }
  if (n.setPosition) {
    accesskit_node_set_position_in_set(node, fromZero(*n.setPosition));
  }
  if (n.setSize) {
    accesskit_node_set_size_of_set(node, countOf(*n.setSize));
  }
  if (n.rowCount) {
    accesskit_node_set_row_count(node, countOf(*n.rowCount));
  }
  if (n.columnCount) {
    accesskit_node_set_column_count(node, countOf(*n.columnCount));
  }
  if (n.rowIndex) {
    accesskit_node_set_row_index(node, fromZero(*n.rowIndex));
  }
  if (n.columnIndex) {
    accesskit_node_set_column_index(node, fromZero(*n.columnIndex));
  }
  if (n.sort) {
    accesskit_node_set_sort_direction(node, *n.sort == AccessSort::Ascending    ? ACCESSKIT_SORT_DIRECTION_ASCENDING
                                            : *n.sort == AccessSort::Descending ? ACCESSKIT_SORT_DIRECTION_DESCENDING
                                                                                : ACCESSKIT_SORT_DIRECTION_OTHER);
  }
}

void setScroll(accesskit_node* node, const AccessScroll& scroll) {
  if (scroll.range.x > 0.0F) {
    accesskit_node_set_scroll_x(node, scroll.offset.x);
    accesskit_node_set_scroll_x_min(node, 0.0);
    accesskit_node_set_scroll_x_max(node, scroll.range.x);
  }
  if (scroll.range.y > 0.0F) {
    accesskit_node_set_scroll_y(node, scroll.offset.y);
    accesskit_node_set_scroll_y_min(node, 0.0);
    accesskit_node_set_scroll_y_max(node, scroll.range.y);
  }
}

// The nodes of a text field's text: AccessKit wants one per run (a child of the field, of the
// role TextRun), and a group around them, which says where the text stands. Their ids are the
// field's with a number in the bits flecs does not use (32 of an entity's number, 16 of its
// generation): 0 for the group, then the runs.
constexpr std::uint64_t kTextNode = std::uint64_t{1} << 63U;
constexpr unsigned kRunShift = 48;
constexpr std::uint64_t kFieldBits = (std::uint64_t{1} << kRunShift) - 1;
constexpr std::size_t kMostRuns = (std::size_t{1} << (63U - kRunShift)) - 1;

std::uint64_t textNodeId(std::uint64_t field, std::size_t number) {
  return kTextNode | (static_cast<std::uint64_t>(number) << kRunShift) | field;
}
std::uint64_t runNodeId(std::uint64_t field, std::size_t run) { return textNodeId(field, run + 1); }
bool isTextNode(std::uint64_t id) { return (id & kTextNode) != 0; }

// Longer texts are read as a whole only, by the field's value.
bool sendsText(const AccessNode& n) { return n.text != nullptr && n.text->runs.size() <= kMostRuns; }

accesskit_text_position toAccessKit(std::uint64_t field, const AccessTextPosition& position) {
  return {.node = runNodeId(field, position.run), .character_index = position.character};
}

AccessTextPosition fromAccessKit(const accesskit_text_position& position) {
  const auto number = static_cast<std::size_t>((position.node & ~kTextNode) >> kRunShift);
  return {.run = std::max<std::size_t>(number, 1) - 1, .character = position.character_index};
}

accesskit_node* toAccessKit(const AccessTextRun& run, std::uint64_t field, std::size_t number) {
  accesskit_node* node = accesskit_node_new(ACCESSKIT_ROLE_TEXT_RUN);
  accesskit_node_set_value_with_length(node, run.text.data(), run.text.size());
  accesskit_node_set_character_lengths(node, run.lengths.size(), run.lengths.data());
  accesskit_node_set_character_positions(node, run.positions.size(), run.positions.data());
  accesskit_node_set_character_widths(node, run.widths.size(), run.widths.data());
  accesskit_node_set_word_starts(node, run.wordStarts.size(), run.wordStarts.data());
  accesskit_node_set_text_direction(
      node, run.rtl ? ACCESSKIT_TEXT_DIRECTION_RIGHT_TO_LEFT : ACCESSKIT_TEXT_DIRECTION_LEFT_TO_RIGHT);
  accesskit_node_set_bounds(node, {run.min.x, run.min.y, run.max.x, run.max.y});
  if (!run.startsLine) {
    accesskit_node_set_previous_on_line(node, runNodeId(field, number - 1));
  }
  if (!run.endsLine) {
    accesskit_node_set_next_on_line(node, runNodeId(field, number + 1));
  }
  return node;
}

// The group around the runs of the text field `n`.
accesskit_node* textGroup(const AccessNode& n) {
  accesskit_node* node = accesskit_node_new(ACCESSKIT_ROLE_GENERIC_CONTAINER);
  std::vector<std::uint64_t> runs;
  runs.reserve(n.text->runs.size());
  for (std::size_t i = 0; i < n.text->runs.size(); ++i) {
    runs.push_back(runNodeId(n.id, i));
  }
  accesskit_node_set_children(node, runs.size(), runs.data());
  const glm::dmat3 m{n.textPlace};
  accesskit_node_set_transform(node, {{m[0].x, m[0].y, m[1].x, m[1].y, m[2].x, m[2].y}});
  return node;
}

// What a request brings with it.
void readData(const accesskit_action_data& data, AccessActionRequest& request) {
  switch (data.tag) {
    case ACCESSKIT_ACTION_DATA_VALUE:
      if (data.value != nullptr) {
        request.text = data.value;
      }
      break;
    case ACCESSKIT_ACTION_DATA_NUMERIC_VALUE:
      request.number = data.numeric_value;
      break;
    case ACCESSKIT_ACTION_DATA_CUSTOM_ACTION:
      request.custom = data.custom_action;
      break;
    case ACCESSKIT_ACTION_DATA_SCROLL_UNIT:
      request.byStep = data.scroll_unit == ACCESSKIT_SCROLL_UNIT_ITEM;
      break;
    case ACCESSKIT_ACTION_DATA_SET_SCROLL_OFFSET:
      request.offset = glm::vec2{glm::dvec2{data.set_scroll_offset.x, data.set_scroll_offset.y}};
      break;
    case ACCESSKIT_ACTION_DATA_SET_TEXT_SELECTION:
      request.selection = {.anchor = fromAccessKit(data.set_text_selection.anchor),
                           .focus = fromAccessKit(data.set_text_selection.focus)};
      break;
    default:
      break;
  }
}

accesskit_node* toAccessKit(const AccessNode& n, std::string_view title) {
  accesskit_node* node = accesskit_node_new(roleOf(n.role));
  if (const std::string_view name = accessNodeName(n, title); !name.empty()) {
    accesskit_node_set_label_with_length(node, name.data(), name.size());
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
  if (n.multiselectable) {
    accesskit_node_set_multiselectable(node);
  }
  setPlace(node, n);
  if (n.scroll) {
    setScroll(node, *n.scroll);
  }
  if (n.live != AccessLive::Off) {  // else as the node around it
    accesskit_node_set_live(node, n.live == AccessLive::Polite ? ACCESSKIT_LIVE_POLITE : ACCESSKIT_LIVE_ASSERTIVE);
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
  if (n.vertical) {
    accesskit_node_set_orientation(node, *n.vertical ? ACCESSKIT_ORIENTATION_VERTICAL : ACCESSKIT_ORIENTATION_HORIZONTAL);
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
  if (sendsText(n)) {
    accesskit_node_push_child(node, textNodeId(n.id, 0));
    if (n.textSelection) {
      accesskit_node_set_text_selection(node, {.anchor = toAccessKit(n.id, n.textSelection->anchor),
                                               .focus = toAccessKit(n.id, n.textSelection->focus)});
    }
  }
  for (const AccessAction action : n.actions) {
    accesskit_node_add_action(node, actionOf(action));
  }
  if (!n.customActions.empty()) {
    accesskit_node_add_action(node, ACCESSKIT_ACTION_CUSTOM_ACTION);
    for (const AccessCustomAction& action : n.customActions) {
      accesskit_custom_action* custom = accesskit_custom_action_new(action.id);
      accesskit_custom_action_set_description_with_length(custom, action.name.data(), action.name.size());
      accesskit_node_push_custom_action(node, custom);  // takes it over
    }
  }
  if (!n.keyShortcuts.empty()) {
    accesskit_node_set_keyboard_shortcut_with_length(node, n.keyShortcuts.data(), n.keyShortcuts.size());
  }
  return node;
}

// AccessKit's macOS adapter on the GLFW window's NSWindow. AppKit calls the callbacks on
// the main thread while events are processed (inside pollEvents/waitEvents); the queue is
// locked anyway, as other platforms' adapters call from other threads.
class AccessKitAccessibility final : public IAccessibility {
 public:
  INJECT(AccessKitAccessibility(IWindow* window, WindowConfig* config))
      : AccessKitAccessibility(window, config->title) {}
  AccessKitAccessibility(IWindow* window, std::string title) : window_(window), title_(std::move(title)) {
    void* nsWindow = window->nativeHandle().window;
    if (nsWindow == nullptr) {
      return;
    }
    // Lets windows report the focused element of their content view (GLFW's class; it
    // changes the class, so once for all windows).
    static const bool forwarding = [] {
      accesskit_macos_add_focus_forwarder_to_window_class("GLFWWindow");
      return true;
    }();
    (void)forwarding;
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
    for (const std::uint64_t id : changes.removed) {
      sentTexts_.erase(id);
    }
    pending_ = &changes;
    raise(accesskit_macos_subclassing_adapter_update_if_active(adapter_, &factory, this));
    pending_ = nullptr;
  }

  [[nodiscard]] std::vector<AccessActionRequest> takeActions() override {
    const std::scoped_lock lock(mutex_);
    return std::exchange(actions_, {});
  }

  [[nodiscard]] std::unique_ptr<IAccessibility> forWindow(IWindow& window, const std::string& title) override {
    return std::make_unique<AccessKitAccessibility>(&window, title);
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
    self->sentTexts_.clear();
    self->window_->wake();
    accesskit_tree_update* update = accesskit_tree_update_with_focus(kAccessWindowNode);
    accesskit_tree_info* tree = accesskit_tree_info_new(kAccessWindowNode);
    accesskit_tree_info_set_toolkit_name(tree, "PLUM");
    accesskit_tree_update_set_tree_info(update, tree);
    const AccessNode window{.id = kAccessWindowNode, .role = AccessRole::Window, .scale = self->window_->contentScale()};
    accesskit_tree_update_push_node(update, kAccessWindowNode, toAccessKit(window, self->title_));
    return update;
  }

  static accesskit_tree_update* factory(void* userdata) {
    auto* self = static_cast<AccessKitAccessibility*>(userdata);
    const AccessTreeUpdate& changes = *self->pending_;
    accesskit_tree_update* update = accesskit_tree_update_with_capacity_and_focus(changes.nodes.size(), changes.focus);
    for (const AccessNode& node : changes.nodes) {
      accesskit_tree_update_push_node(update, node.id, toAccessKit(node, self->title_));
      self->pushText(update, node);
    }
    return update;
  }

  // The nodes of a field's text; of its runs only those AccessKit does not have yet.
  void pushText(accesskit_tree_update* update, const AccessNode& node) {
    if (!sendsText(node)) {
      sentTexts_.erase(node.id);
      return;
    }
    accesskit_tree_update_push_node(update, textNodeId(node.id, 0), textGroup(node));
    std::shared_ptr<const AccessText>& sent = sentTexts_[node.id];
    for (std::size_t i = 0; i < node.text->runs.size(); ++i) {
      const std::shared_ptr<const AccessTextRun>& run = node.text->runs[i];
      if (sent == nullptr || i >= sent->runs.size() || sent->runs[i] != run) {
        accesskit_tree_update_push_node(update, runNodeId(node.id, i), toAccessKit(*run, node.id, i));
      }
    }
    sent = node.text;
  }

  static void act(accesskit_action_request* request, void* userdata) {
    auto* self = static_cast<AccessKitAccessibility*>(userdata);
    if (const std::optional<AccessAction> action = fromAccessKit(request->action)) {
      const std::uint64_t target = request->target_node;
      AccessActionRequest r{.action = *action, .target = isTextNode(target) ? target & kFieldBits : target};
      if (request->data.has_value) {
        readData(request->data.value, r);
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
  std::unordered_map<std::uint64_t, std::shared_ptr<const AccessText>> sentTexts_;  // by field: what AccessKit has
  std::mutex mutex_;
  std::vector<AccessActionRequest> actions_;
};

#endif

}  // namespace

fruit::Component<fruit::Required<IWindow, WindowConfig>, IAccessibility> getAccessibilityComponent() {
#if defined(PLUM_ACCESSKIT_MACOS)
  return fruit::createComponent().bind<IAccessibility, AccessKitAccessibility>();
#elif defined(__EMSCRIPTEN__)
  return fruit::createComponent().bind<IAccessibility, WebAccessibility>();
#else
  return fruit::createComponent().bind<IAccessibility, NoAccessibility>();
#endif
}

}  // namespace plum
