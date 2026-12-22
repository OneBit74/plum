#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace plum {

/// What a node is for a screen reader (mapped to the platform's roles by the adapter).
enum class AccessRole : std::uint8_t {
  Unknown,
  Window,
  Dialog,
  Group,
  Label,
  Image,
  Button,
  CheckBox,
  Switch,
  RadioGroup,
  RadioButton,
  Slider,
  SpinButton,
  ProgressIndicator,
  ComboBox,
  ListBox,
  ListBoxOption,
  Menu,
  MenuItem,
  MenuItemCheckBox,
  TabList,
  Tab,
  TabPanel,
  TextInput,
  MultilineTextInput,
  PasswordInput,
  ScrollView,
  ColorWell,
  Tooltip,
  Tree,
  TreeItem,
  Splitter,  // a divider between two panes that can be moved
};

/// What a screen reader can ask a node to do.
enum class AccessAction : std::uint8_t {
  Click,           // the default action: press, toggle, choose
  Focus,
  Increment,       // sliders, number fields, splitters
  Decrement,
  SetValue,        // text fields (text), sliders, number fields and splitters (number)
  ShowContextMenu,
};

/// One node of the accessibility tree. Ids are stable for the node's lifetime (the engine
/// uses flecs entity ids; 0 is the window).
struct AccessNode {
  std::uint64_t id{};
  AccessRole role{AccessRole::Unknown};
  std::string name{};         // what it is called ("Sound", "Save"); a label's text
  std::string description{};  // longer help (a tooltip)
  std::string value{};        // text shown in it (a text field, a dropdown's choice)
  std::string placeholder{};  // an empty text field's hint
  std::optional<bool> checked{};   // checkbox, switch, radio button, checked menu item
  std::optional<bool> expanded{};  // dropdown, submenu row
  std::optional<bool> selected{};  // tab, list option, tree item
  std::optional<int> level{};      // tree item: 1 for a top-level item, 2 for its children...
  std::optional<double> number{};  // slider, number field, progress bar, splitter (percent)
  std::optional<double> minimum{};
  std::optional<double> maximum{};
  std::optional<double> step{};
  std::optional<bool> vertical{};  // splitter: its line runs up and down (panes side by side)
  bool disabled{false};
  bool modal{false};
  glm::vec2 min{0.0F};  // bounds in logical pixels, window coordinates, y down
  glm::vec2 max{0.0F};
  float scale{0.0F};    // the window node only: physical pixels per logical pixel
  std::vector<std::uint64_t> children{};
  std::vector<AccessAction> actions{};

  friend bool operator==(const AccessNode&, const AccessNode&) = default;
};

/// Changes to the tree since the last update. The first update after the adapter became
/// active holds every node; later ones only new and changed nodes (a node whose children
/// changed is sent again with its new list; nodes no longer listed anywhere are gone).
struct AccessTreeUpdate {
  std::vector<AccessNode> nodes{};
  std::uint64_t focus{0};  // a node in the tree (0: the window)
};

/// A request from a screen reader.
struct AccessActionRequest {
  AccessAction action{AccessAction::Click};
  std::uint64_t target{};
  std::optional<double> number{};  // SetValue on a slider, number field or splitter
  std::string text{};              // SetValue on a text field
};

class IWindow;

/// The window's connection to the platform's screen readers (AccessKit on macOS, Windows
/// and Linux; nothing on the web yet). UiSystem builds the tree and sends it while
/// active(); actions arrive between frames.
class IAccessibility {
 public:
  virtual ~IAccessibility() = default;
  /// Whether an assistive technology is connected. Until then nothing has to be built.
  [[nodiscard]] virtual bool active() const = 0;
  /// How many times the adapter became active (a new connection needs the whole tree).
  [[nodiscard]] virtual std::uint64_t activations() const = 0;
  /// Sends changes (while active).
  virtual void update(const AccessTreeUpdate& changes) = 0;
  /// The requests that arrived since the last call, in order.
  [[nodiscard]] virtual std::vector<AccessActionRequest> takeActions() = 0;
  /// The same kind of connection for another window of the program (a NativeWindow), whose
  /// window node is called `title`; null where there is none (no adapter, the web).
  [[nodiscard]] virtual std::unique_ptr<IAccessibility> forWindow(IWindow& /*window*/, const std::string& /*title*/) {
    return nullptr;
  }
};

/// The window node's id.
inline constexpr std::uint64_t kAccessWindowNode = 0;

}  // namespace plum
