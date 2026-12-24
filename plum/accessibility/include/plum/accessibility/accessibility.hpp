// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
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
  MenuBar,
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
  List,      // items to read; one to choose from is a ListBox
  ListItem,
  Table,  // rows of cells to read
  Grid,   // rows of cells the user moves between, selects or edits
  Row,
  Cell,      // in a Table
  GridCell,  // in a Grid
  ColumnHeader,
  Link,     // opens an address
  Heading,  // of a part of a text; screen readers jump from one to the next
};

/// The role as text ("Button"), for logs, tests and the browser's adapter.
[[nodiscard]] constexpr const char* accessRoleName(AccessRole role) {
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
    case AccessRole::MenuBar:
      return "MenuBar";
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
    case AccessRole::List:
      return "List";
    case AccessRole::ListItem:
      return "ListItem";
    case AccessRole::Table:
      return "Table";
    case AccessRole::Grid:
      return "Grid";
    case AccessRole::Row:
      return "Row";
    case AccessRole::Cell:
      return "Cell";
    case AccessRole::Link:
      return "Link";
    case AccessRole::Heading:
      return "Heading";
    case AccessRole::GridCell:
      return "GridCell";
    case AccessRole::ColumnHeader:
      return "ColumnHeader";
  }
  return "Unknown";
}

/// What a screen reader can ask a node to do.
enum class AccessAction : std::uint8_t {
  Click,           // the default action: press, toggle, choose
  Focus,
  Increment,       // sliders, number fields, splitters
  Decrement,
  SetValue,        // text fields (text), sliders, number fields and splitters (number)
  ShowContextMenu,
  Expand,          // offered while it is collapsed: a tree item with children
  Collapse,        // ... expanded
  Custom,          // one of the node's own (AccessNode::customActions)
  ScrollIntoView,  // what is in a scroll container, a line of a text field (AccessActionRequest::run)
  ScrollUp,        // a scroll container, offered while it can go that way: by a page, or by a step
  ScrollDown,      // (AccessActionRequest::byStep)
  ScrollLeft,
  ScrollRight,
  SetScrollOffset,  // ... to a place (AccessActionRequest::offset)
  SetTextSelection,  // a text field with `text`: caret and selection (AccessActionRequest::selection)
  ReplaceSelectedText,  // ... types AccessActionRequest::text over the selection
};

/// Something only this kind of node can do, by the name a screen reader lists it under
/// ("Move up").
struct AccessCustomAction {
  int id{0};  // comes back in AccessActionRequest::custom
  std::string name{};

  friend bool operator==(const AccessCustomAction&, const AccessCustomAction&) = default;
};

/// Whether a screen reader speaks a node's text (and that of the nodes in it) when it
/// changes, without the user going there: a status line, an error message.
enum class AccessLive : std::uint8_t {
  Off,
  Polite,     // after what it is saying
  Assertive,  // at once, interrupting: for what cannot wait
};

/// How far a scroll container is scrolled, in logical pixels.
struct AccessScroll {
  glm::vec2 offset{0.0F};
  glm::vec2 range{0.0F};  // the furthest it goes; 0: not along this axis

  friend bool operator==(const AccessScroll&, const AccessScroll&) = default;
};

/// A stretch of a text field's text on one visual line, in one writing direction. Coordinates
/// are the text's own (AccessNode::textPlace). A character is what readers see as one: an
/// accented letter, an emoji of several code points.
struct AccessTextRun {
  std::string text{};                      // a line break at the end of its line belongs to it
  std::vector<std::uint8_t> lengths{};     // each character's bytes of `text`
  std::vector<float> positions{};          // where each starts, from the run's start in its direction
  std::vector<float> widths{};
  std::vector<std::uint8_t> wordStarts{};  // the characters words start with
  bool rtl{false};
  bool startsLine{false};  // the first of its visual line
  bool endsLine{false};    // the last
  glm::vec2 min{0.0F};
  glm::vec2 max{0.0F};

  friend bool operator==(const AccessTextRun&, const AccessTextRun&) = default;
};

/// What a text field shows, for reading it character by character: its runs in the order of
/// the text, which is theirs joined. Of a password only the bullets. Runs that stayed the same
/// are the same objects in the next one.
struct AccessText {
  std::vector<std::shared_ptr<const AccessTextRun>> runs{};
};

struct AccessTextPosition {
  std::size_t run{0};
  std::size_t character{0};  // before it; as many as the run has: at its end

  friend bool operator==(const AccessTextPosition&, const AccessTextPosition&) = default;
};
/// The caret (`focus`) and where the selection was begun; equal: nothing is selected.
struct AccessTextSelection {
  AccessTextPosition anchor{};
  AccessTextPosition focus{};

  friend bool operator==(const AccessTextSelection&, const AccessTextSelection&) = default;
};

/// How the rows of a table are sorted by a column.
enum class AccessSort : std::uint8_t {
  Ascending,
  Descending,
  Other,  // sorted by it in another way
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
  // Where an item stands among those next to it, counted from 1, and how many there are:
  // also those that are no nodes (rows a virtualized tree or list does not make). A list
  // whose items are one set has `setSize` too (AccessKit reads it there).
  std::optional<int> setPosition{};
  std::optional<int> setSize{};
  std::optional<int> rowCount{};     // table, grid: all rows, the one of the column headers included
  std::optional<int> columnCount{};
  std::optional<int> rowIndex{};     // row, cell: counted from 1, the column headers' row included
  std::optional<int> columnIndex{};  // cell, column header: counted from 1
  std::optional<AccessSort> sort{};  // column header: the rows are sorted by it
  AccessLive live{AccessLive::Off};
  std::optional<double> number{};  // slider, number field, progress bar, splitter (percent)
  std::optional<double> minimum{};
  std::optional<double> maximum{};
  std::optional<double> step{};
  std::optional<bool> vertical{};  // splitter: its line runs up and down (panes side by side)
  std::optional<AccessScroll> scroll{};  // what scrolls (a list, a table, a scroll view)
  bool multiselectable{false};     // list box, tree, grid: several items may be selected at once
  bool disabled{false};
  bool readOnly{false};            // a text field nobody can type into
  bool modal{false};
  glm::vec2 min{0.0F};  // bounds in logical pixels, window coordinates, y down
  glm::vec2 max{0.0F};
  float scale{0.0F};    // the window node only: physical pixels per logical pixel
  std::vector<std::uint64_t> children{};
  std::vector<AccessAction> actions{};
  std::vector<AccessCustomAction> customActions{};
  /// A text field's text in runs, for adapters that take it (IAccessibility::takesText);
  /// another object when anything in it changed.
  std::shared_ptr<const AccessText> text{};
  glm::mat3 textPlace{1.0F};  // from the text's coordinates to the window's: its scrolling is in it
  std::optional<AccessTextSelection> textSelection{};
  /// Keys that work while the node has the focus, for readers to tell ("Alt+ArrowUp
  /// Alt+ArrowDown": as ARIA's aria-keyshortcuts). In a browser the page takes them, so that
  /// Alt+ArrowLeft does not go back in the history.
  std::string keyShortcuts{};

  friend bool operator==(const AccessNode&, const AccessNode&) = default;
};

/// The window node's id.
inline constexpr std::uint64_t kAccessWindowNode = 0;

/// What an adapter calls a node: its name, for the window's node without one the window's
/// title (the tree does not know it).
[[nodiscard]] constexpr std::string_view accessNodeName(const AccessNode& node, std::string_view title) {
  return node.id == kAccessWindowNode && node.name.empty() ? title : std::string_view{node.name};
}

/// Changes to the tree since the last update. The first update after the adapter became
/// active holds every node; later ones only new and changed nodes (a node whose children
/// changed is sent again with its new list; nodes no longer listed anywhere are gone).
struct AccessTreeUpdate {
  std::vector<AccessNode> nodes{};
  std::uint64_t focus{0};  // a node in the tree (0: the window)
  std::vector<std::uint64_t> removed{};  // nodes that are gone
  /// IAccessibility::activations() when the changes were found: an adapter another reader
  /// connected to since (from a thread of its own) leaves them out, as it knows only the window.
  std::uint64_t activation{0};
};

/// A request from a screen reader.
struct AccessActionRequest {
  AccessAction action{AccessAction::Click};
  std::uint64_t target{};
  std::optional<double> number{};  // SetValue on a slider, number field or splitter
  std::string text{};              // SetValue on a text field, ReplaceSelectedText
  int custom{0};                   // Custom: AccessCustomAction::id
  bool byStep{false};              // ScrollUp...: a step (a line or an item) instead of a page
  std::optional<glm::vec2> offset{};  // SetScrollOffset: logical pixels, as AccessScroll::offset
  std::optional<AccessTextSelection> selection{};  // SetTextSelection
  std::optional<std::size_t> run{};  // ScrollIntoView: this run of the text field's text, not the field alone
};

class IWindow;

/// The window's connection to the platform's screen readers (AccessKit on macOS, Windows
/// and Linux; a hidden copy of the tree in a web page). UiSystem builds the tree and sends it while
/// active(); actions arrive between frames.
class IAccessibility {
 public:
  virtual ~IAccessibility() = default;
  /// Whether an assistive technology is connected. Until then nothing has to be built.
  [[nodiscard]] virtual bool active() const = 0;
  /// How many times the adapter became active (a new connection needs the whole tree).
  [[nodiscard]] virtual std::uint64_t activations() const = 0;
  /// Whether text fields should have their AccessNode::text: not made for an adapter that does
  /// nothing with it (the web's).
  [[nodiscard]] virtual bool takesText() const { return true; }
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

}  // namespace plum
