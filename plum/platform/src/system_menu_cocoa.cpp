// SPDX-License-Identifier: MPL-2.0
// macOS: the menu bar at the top of the screen. GLFW makes one with the application menu and
// the Window menu; the program's menus go between and into them. Plain C++ through the
// Objective-C runtime (objc.hpp).
#include "system_menu.hpp"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>

#include "objc.hpp"

namespace plum::detail {
namespace {

// What a key is called in a menu item: its character, or for keys without one a code of
// AppKit's (NSEvent.h, NSF1FunctionKey...).
char16_t keyEquivalent(Key key) {
  const auto from = [key](Key first, char16_t character) {
    return static_cast<char16_t>(character + (static_cast<int>(key) - static_cast<int>(first)));
  };
  if (key >= Key::A && key <= Key::Z) {
    return from(Key::A, u'a');
  }
  if (key >= Key::Num0 && key <= Key::Num9) {
    return from(Key::Num0, u'0');
  }
  if (key >= Key::F1 && key <= Key::F12) {
    return from(Key::F1, 0xF704);
  }
  switch (key) {
    case Key::Space:
      return u' ';
    case Key::Enter:
      return u'\r';
    case Key::Tab:
      return u'\t';
    case Key::Backspace:
      return 0x0008;
    case Key::Delete:
      return 0xF728;
    case Key::Escape:
      return 0x001B;
    case Key::Insert:
      return 0xF727;
    case Key::Up:
      return 0xF700;
    case Key::Down:
      return 0xF701;
    case Key::Left:
      return 0xF702;
    case Key::Right:
      return 0xF703;
    case Key::Home:
      return 0xF729;
    case Key::End:
      return 0xF72B;
    case Key::PageUp:
      return 0xF72C;
    case Key::PageDown:
      return 0xF72D;
    case Key::Comma:
      return u',';
    case Key::Period:
      return u'.';
    case Key::Slash:
      return u'/';
    case Key::Semicolon:
      return u';';
    case Key::Apostrophe:
      return u'\'';
    case Key::Minus:
      return u'-';
    case Key::Equal:
      return u'=';
    case Key::LeftBracket:
      return u'[';
    case Key::RightBracket:
      return u']';
    case Key::Backslash:
      return u'\\';
    case Key::GraveAccent:
      return u'`';
    default:
      return 0;
  }
}

unsigned long modifierMask(const KeyModifiers& held) {  // NSEventModifierFlags
  return (held.shift ? 1UL << 17U : 0) | (held.control ? 1UL << 18U : 0) | (held.alt ? 1UL << 19U : 0) |
         (held.super ? 1UL << 20U : 0);
}

// The system's own actions for the edit roles. They go to whatever has the keyboard: a window
// of the program (text_input_cocoa.cpp turns them into key presses), or a field in one of the
// system's dialogs.
const char* editAction(MenuRole role) {
  switch (role) {
    case MenuRole::Undo:
      return "undo:";
    case MenuRole::Redo:
      return "redo:";
    case MenuRole::Cut:
      return "cut:";
    case MenuRole::Copy:
      return "copy:";
    case MenuRole::Paste:
      return "paste:";
    default:
      return "selectAll:";
  }
}

// An item of the program's description and the way to it.
struct Placed {
  const MenuItem* item;
  std::vector<int> path;
};
bool applicationItem(const MenuItem& item) {
  return !item.separator && item.submenu.empty() &&
         (item.role == MenuRole::About || item.role == MenuRole::Settings || item.role == MenuRole::Quit);
}

// What one level shows: without the items that belong in the application menu, and without the
// lines that then stand at an end or next to another.
std::vector<Placed> shownItems(const std::vector<MenuItem>& items, const std::vector<int>& path) {
  std::vector<Placed> shown;
  bool line = false;
  for (std::size_t i = 0; i < items.size(); ++i) {
    if (applicationItem(items[i])) {
      continue;
    }
    if (items[i].separator) {
      line = !shown.empty();
      continue;
    }
    if (std::exchange(line, false)) {
      static const MenuItem separator{.separator = true};
      shown.push_back({.item = &separator, .path = {}});
    }
    std::vector<int> to = path;
    to.push_back(static_cast<int>(i));
    shown.push_back({.item = &items[i], .path = std::move(to)});
  }
  return shown;
}

std::optional<Placed> findRole(const std::vector<MenuItem>& items, MenuRole role, const std::vector<int>& path = {}) {
  for (std::size_t i = 0; i < items.size(); ++i) {
    std::vector<int> to = path;
    to.push_back(static_cast<int>(i));
    if (applicationItem(items[i]) && items[i].role == role) {
      return Placed{.item = &items[i], .path = std::move(to)};
    }
    if (std::optional<Placed> inside = findRole(items[i].submenu, role, to)) {
      return inside;
    }
  }
  return std::nullopt;
}

class CocoaMenu;
CocoaMenu* current = nullptr;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables): one menu bar

class CocoaMenu final : public ISystemMenu {
 public:
  explicit CocoaMenu(std::function<void()> chosen) : chosen_(std::move(chosen)) {
    const AutoreleasePool pool;
    static const Class targetClass = makeTargetClass();
    target_ = class_createInstance(targetClass, 0);
    app_ = send<id>(type("NSApplication"), "sharedApplication");
    current = this;
  }
  CocoaMenu(const CocoaMenu&) = delete;
  CocoaMenu& operator=(const CocoaMenu&) = delete;
  ~CocoaMenu() override {
    try {
      setMenus({});
    } catch (const std::exception&) {
      current = nullptr;  // the items stay, and choose nothing
    }
    current = nullptr;
    send(target_, "release");
  }

  [[nodiscard]] bool available() const override { return send<id>(app_, "mainMenu") != nullptr; }

  void setMenus(const std::vector<MenuItem>& menus) override {
    const AutoreleasePool pool;
    const id bar = send<id>(app_, "mainMenu");
    if (bar == nullptr) {
      return;
    }
    std::vector<Placed> own;
    std::vector<Placed> window;
    std::vector<Placed> help;
    const id windowMenu = send<id>(app_, "windowsMenu");
    for (const Placed& menu : shownItems(menus, {})) {
      if (menu.item->separator) {
        continue;
      }
      if (menu.item->role == MenuRole::Window && windowMenu != nullptr) {
        std::ranges::move(shownItems(menu.item->submenu, menu.path), std::back_inserter(window));
      } else {
        (menu.item->role == MenuRole::Help ? help : own).push_back(menu);
      }
    }
    constexpr long kFirst = 1;  // after the application menu
    sync(bar, kFirst, own_, own, true);
    static const MenuItem separator{.separator = true};
    if (!window.empty()) {
      window.push_back({.item = &separator, .path = {}});
    }
    sync(windowMenu, 0, window_, window, false);
    sync(bar, send<long>(bar, "numberOfItems") - static_cast<long>(help_.size()), help_, help, true);
    const id helpMenu = help_.empty() ? nullptr : send<id>(help_.front().item, "submenu");
    if (helpMenu != send<id>(app_, "helpMenu")) {
      send(app_, "setHelpMenu:", helpMenu);
    }
    syncApplicationMenu(send<id>(send<id>(bar, "itemAtIndex:", 0L), "submenu"), menus);
  }

  [[nodiscard]] std::vector<std::vector<int>> takeChoices() override { return std::exchange(choices_, {}); }

 private:
  enum class Kind : std::uint8_t { Separator,
                                   Command,
                                   Menu };
  // An NSMenuItem of ours (retained) and what it stands for.
  struct Node {
    id item;
    Kind kind;
    bool enabled{true};
    std::vector<int> path;
    std::vector<Node> children;
  };
  // An item the system made whose action the program takes over.
  struct TakenOver {
    id item{nullptr};
    SEL action{nullptr};
    bool enabled{true};
    std::vector<int> path;
  };

  static Class makeTargetClass() {
    const Class made = objc_allocateClassPair(objc_getClass("NSObject"), "PlumMenuTarget", 0);
    class_addMethod(made, sel_registerName("menuItemChosen:"), reinterpret_cast<IMP>(+[](id, SEL, id item) {
                      if (current != nullptr) {
                        current->choose(item);
                      }
                    }),
                    "v@:@");
    // For our items in menus that enable their items by themselves (the system's).
    class_addMethod(made, sel_registerName("validateMenuItem:"), reinterpret_cast<IMP>(+[](id, SEL, id item) -> signed char {
                      return current != nullptr && current->enabled(item) ? kYes : kNo;
                    }),
                    "c@:@");
    objc_registerClassPair(made);
    return made;
  }

  static Kind kindOf(const MenuItem& item, bool inBar) {
    return item.separator                   ? Kind::Separator
           : inBar || !item.submenu.empty() ? Kind::Menu
                                            : Kind::Command;
  }

  // Makes `nodes`, which stand in `menu` from `first` on, show `wanted`. Items of the same kind
  // in the same place are changed, so that a menu that is open stays so.
  void sync(id menu, long first, std::vector<Node>& nodes, const std::vector<Placed>& wanted, bool inBar) {
    const auto remove = [menu](const Node& node) {
      send(menu, "removeItem:", node.item);
      release(node);
    };
    while (nodes.size() > wanted.size()) {
      remove(nodes.back());
      nodes.pop_back();
    }
    for (std::size_t i = 0; i < wanted.size(); ++i) {
      const Kind kind = kindOf(*wanted[i].item, inBar);
      if (i < nodes.size() && nodes[i].kind != kind) {
        remove(nodes[i]);
        nodes[i] = make(kind);
        send(menu, "insertItem:atIndex:", nodes[i].item, first + static_cast<long>(i));
      } else if (i == nodes.size()) {
        nodes.push_back(make(kind));
        send(menu, "insertItem:atIndex:", nodes[i].item, first + static_cast<long>(i));
      }
      update(nodes[i], wanted[i]);
    }
  }

  static Node make(Kind kind) {
    if (kind == Kind::Separator) {
      return {.item = send<id>(send<id>(type("NSMenuItem"), "separatorItem"), "retain"), .kind = kind, .path = {}, .children = {}};
    }
    const id item = send<id>(send<id>(type("NSMenuItem"), "alloc"), "init");
    if (kind == Kind::Menu) {
      const id menu = send<id>(send<id>(type("NSMenu"), "alloc"), "init");
      send(menu, "setAutoenablesItems:", kNo);
      send(item, "setSubmenu:", menu);
      send(menu, "release");
    }
    return {.item = item, .kind = kind, .path = {}, .children = {}};
  }
  static void release(const Node& node) {
    std::ranges::for_each(node.children, release);
    send(node.item, "release");
  }

  void update(Node& node, const Placed& placed) {
    if (node.kind == Kind::Separator) {
      return;
    }
    const MenuItem& item = *placed.item;
    node.path = placed.path;
    node.enabled = item.enabled;
    const id label = nsString(item.label);
    const id title = label != nullptr ? label : nsString("");
    if (send<signed char>(send<id>(node.item, "title"), "isEqualToString:", title) == 0) {
      send(node.item, "setTitle:", title);
    }
    send(node.item, "setEnabled:", static_cast<signed char>(item.enabled));
    if (node.kind == Kind::Menu) {
      const id menu = send<id>(node.item, "submenu");
      if (send<signed char>(send<id>(menu, "title"), "isEqualToString:", title) == 0) {
        send(menu, "setTitle:", title);  // what the menu bar shows
      }
      sync(menu, 0, node.children, shownItems(item.submenu, placed.path), false);
      return;
    }
    send(node.item, "setState:", static_cast<long>(item.checked));
    setShortcut(node.item, menuShortcut(item, ShortcutStyle::Mac));
    if (isEditRole(item.role)) {
      send(node.item, "setTarget:", static_cast<id>(nullptr));  // whatever has the keyboard
      send(node.item, "setAction:", sel_registerName(editAction(item.role)));
    } else {
      send(node.item, "setTarget:", target_);
      send(node.item, "setAction:", sel_registerName("menuItemChosen:"));
    }
  }

  // The system looks for shortcuts before what has the keyboard does. So it gets only those
  // that cannot be typing; the MenuBar matches the rest (Delete, Option+E) after that.
  static void setShortcut(id item, const Shortcut& shortcut) {
    const bool typing = !shortcut.primary && (shortcut.key < Key::F1 || shortcut.key > Key::F12);
    const char16_t key = typing ? u'\0' : keyEquivalent(shortcut.key);
    const id text = send<id>(type("NSString"), "stringWithCharacters:length:", &key, key != 0 ? 1UL : 0UL);
    send(item, "setKeyEquivalent:", text);
    send(item, "setKeyEquivalentModifierMask:", modifierMask(keyOf(shortcut, ShortcutStyle::Mac).modifiers));
  }

  // About and Quit are there, in the system's words; the program's take over what they do.
  // Settings goes between them, after About.
  void syncApplicationMenu(id menu, const std::vector<MenuItem>& menus) {
    if (menu == nullptr) {
      return;
    }
    takeOver(about_, menu, "orderFrontStandardAboutPanel:", findRole(menus, MenuRole::About));
    takeOver(quit_, menu, "terminate:", findRole(menus, MenuRole::Quit));
    std::vector<Placed> settings;
    if (const std::optional<Placed> found = findRole(menus, MenuRole::Settings)) {
      static const MenuItem separator{.separator = true};
      settings = {*found, {.item = &separator, .path = {}}};
    }
    sync(menu, 2, settings_, settings, false);  // after About and a line
  }
  void takeOver(TakenOver& taken, id menu, const char* action, const std::optional<Placed>& by) const {
    if (!by) {
      if (taken.item != nullptr) {
        send(taken.item, "setTarget:", static_cast<id>(nullptr));
        send(taken.item, "setAction:", taken.action);
        send(taken.item, "release");
        taken = {};
      }
      return;
    }
    if (taken.item == nullptr) {
      const SEL usual = sel_registerName(action);
      const long at = send<long>(menu, "indexOfItemWithTarget:andAction:", static_cast<id>(nullptr), usual);
      if (at < 0) {
        return;
      }
      taken = {.item = send<id>(send<id>(menu, "itemAtIndex:", at), "retain"), .action = usual, .path = {}};
      send(taken.item, "setTarget:", target_);
      send(taken.item, "setAction:", sel_registerName("menuItemChosen:"));
    }
    taken.path = by->path;
    taken.enabled = by->item->enabled;
  }

  // The path and state of one of our items; null: none of them.
  static const Node* find(const std::vector<Node>& nodes, id item) {
    for (const Node& node : nodes) {
      if (node.item == item) {
        return &node;
      }
      if (const Node* inside = find(node.children, item)) {
        return inside;
      }
    }
    return nullptr;
  }
  template <typename Use>
  void with(id item, const Use& use) const {
    for (const TakenOver* taken : {&about_, &quit_}) {
      if (taken->item == item) {
        use(taken->path, taken->enabled);
        return;
      }
    }
    for (const std::vector<Node>* nodes : {&own_, &window_, &help_, &settings_}) {
      if (const Node* node = find(*nodes, item)) {
        use(node->path, node->enabled);
        return;
      }
    }
  }
  [[nodiscard]] bool enabled(id item) const {
    bool found = false;
    with(item, [&found](const std::vector<int>&, bool on) { found = on; });
    return found;
  }
  void choose(id item) {
    with(item, [this](const std::vector<int>& path, bool on) {
      if (on) {
        choices_.push_back(path);
        chosen_();
      }
    });
  }

  std::function<void()> chosen_;
  id target_{nullptr};
  id app_{nullptr};
  std::vector<Node> own_;       // in the bar, after the application menu
  std::vector<Node> window_;    // at the top of the system's Window menu
  std::vector<Node> help_;      // in the bar, last
  std::vector<Node> settings_;  // in the application menu
  TakenOver about_;
  TakenOver quit_;
  std::vector<std::vector<int>> choices_;
};

}  // namespace

std::unique_ptr<ISystemMenu> makeSystemMenu(std::function<void()> chosen) {
  return std::make_unique<CocoaMenu>(std::move(chosen));
}

}  // namespace plum::detail
