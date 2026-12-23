// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "plum/platform/input.hpp"

namespace plum {

/// A key combination of a menu item, written once for every system: `{.key = Key::S}` is
/// Cmd+S on a Mac and Ctrl+S elsewhere, `{.key = Key::F5, .primary = false}` F5 alone.
struct Shortcut {
  Key key{Key::Unknown};  // Unknown: none
  bool primary{true};     // Cmd on a Mac, Ctrl elsewhere (primaryModifier())
  bool shift{false};
  bool alt{false};        // Option on a Mac

  [[nodiscard]] constexpr bool set() const { return key != Key::Unknown; }
  friend bool operator==(const Shortcut&, const Shortcut&) = default;
};

/// Whether `event` is the shortcut, with exactly its modifiers.
[[nodiscard]] constexpr bool matchesShortcut(const Shortcut& shortcut, const KeyEvent& event, ShortcutStyle style) {
  const KeyModifiers& held = event.modifiers;
  const bool other = style == ShortcutStyle::Mac ? held.control : held.super;
  return shortcut.set() && event.key == shortcut.key && primaryModifier(held, style) == shortcut.primary &&
         held.shift == shortcut.shift && held.alt == shortcut.alt && !other;
}

/// The key press that is the shortcut in `style`.
[[nodiscard]] constexpr KeyEvent keyOf(const Shortcut& shortcut, ShortcutStyle style) {
  const bool mac = style == ShortcutStyle::Mac;
  return {.key = shortcut.key,
          .action = KeyAction::Press,
          .modifiers = {.shift = shortcut.shift,
                        .control = shortcut.primary && !mac,
                        .alt = shortcut.alt,
                        .super = shortcut.primary && mac},
          .place = shortcut.key};
}

/// What a menu item (or menu) is on every system, so that it can be put where people look for
/// it and works with what has the keyboard. It brings its usual shortcut when the item has
/// none of its own (menuShortcut()).
enum class MenuRole : std::uint8_t {
  None,
  // Items. In macOS's menu bar these three are in the application menu, wherever the program
  // lists them.
  About,
  Settings,
  Quit,  // not `handled` (MenuChosen): asks to close the main window, like its close button
  // Items for what has the keyboard: a text field gets the key (Cmd+C...) as if it had been
  // pressed. The program gets MenuChosen when nothing used it.
  Undo,
  Redo,
  Cut,
  Copy,
  Paste,
  SelectAll,
  // Menus. In macOS's menu bar the first joins the system's Window menu, the second is the
  // last one, with the system's search field.
  Window,
  Help,
};

/// Undo, Redo, Cut, Copy, Paste, SelectAll.
[[nodiscard]] constexpr bool isEditRole(MenuRole role) {
  return role >= MenuRole::Undo && role <= MenuRole::SelectAll;
}

/// One entry of a menu: something to choose, a line between groups, or a menu of its own.
/// Used by ContextMenu and MenuBar (ecs/widgets.hpp) and by the system's menu bar.
struct MenuItem {
  std::string label{};
  bool enabled{true};  // disabled items are dim and cannot be chosen
  bool checked{false};  // shows a check mark (an option that is on; bindWith keeps it current)
  /// A thin line between groups of items (`label` and the rest are not used); the keyboard
  /// and the pointer pass over it.
  bool separator{false};
  /// Items of a submenu: the row shows an arrow and opens them beside the menu (on hover,
  /// a click, Right, Enter or Space) instead of being chosen.
  std::vector<MenuItem> submenu{};
  /// Shown beside the label. In a MenuBar pressing it chooses the item; a ContextMenu, which
  /// is there only while it is open, just shows it.
  Shortcut shortcut{};
  /// The program's name for it, given back in MenuChosen::id ("file.save"): handlers then need
  /// not know where in the menus it is.
  std::string id{};
  MenuRole role{MenuRole::None};

  friend bool operator==(const MenuItem&, const MenuItem&) = default;
};

/// The item's shortcut: its own, else its role's (unset: neither has one).
[[nodiscard]] constexpr Shortcut menuShortcut(const MenuItem& item, ShortcutStyle style) {
  if (item.shortcut.set()) {
    return item.shortcut;
  }
  switch (item.role) {
    case MenuRole::Settings:
      return {.key = Key::Comma};
    case MenuRole::Quit:
      return {.key = Key::Q};
    case MenuRole::Undo:
      return {.key = Key::Z};
    case MenuRole::Redo:
      return style == ShortcutStyle::Mac ? Shortcut{.key = Key::Z, .shift = true} : Shortcut{.key = Key::Y};
    case MenuRole::Cut:
      return {.key = Key::X};
    case MenuRole::Copy:
      return {.key = Key::C};
    case MenuRole::Paste:
      return {.key = Key::V};
    case MenuRole::SelectAll:
      return {.key = Key::A};
    default:
      return {};
  }
}

/// The item with `id` in `menus` or their submenus (null: none), to change it:
/// `findMenuItem(bar.menus, "view.grid")->checked = true`.
[[nodiscard]] inline MenuItem* findMenuItem(std::vector<MenuItem>& menus, std::string_view id) {
  for (MenuItem& item : menus) {
    if (!item.separator && item.id == id) {
      return &item;
    }
    if (MenuItem* inside = findMenuItem(item.submenu, id)) {
      return inside;
    }
  }
  return nullptr;
}

/// The usual Edit menu: Undo, Redo, Cut, Copy, Paste, Select All, with their roles.
[[nodiscard]] inline MenuItem editMenu() {
  return {.label = "Edit",
          .submenu = {{.label = "Undo", .role = MenuRole::Undo},
                      {.label = "Redo", .role = MenuRole::Redo},
                      {.separator = true},
                      {.label = "Cut", .role = MenuRole::Cut},
                      {.label = "Copy", .role = MenuRole::Copy},
                      {.label = "Paste", .role = MenuRole::Paste},
                      {.separator = true},
                      {.label = "Select All", .role = MenuRole::SelectAll}}};
}

/// The menu bar the system has for a program, outside its windows (macOS). Connect it with
/// UiSystem::setSystemMenu(); a MenuBar entity then says what is in it. Applications do not
/// call it themselves.
class ISystemMenu {
 public:
  virtual ~ISystemMenu() = default;

  /// Whether there is one. False on Windows, Linux and the web: menu bars are in the window.
  [[nodiscard]] virtual bool available() const = 0;
  /// Shows `menus` between the system's own ones; empty: only those. Items that stay in their
  /// place are changed, not made again, so a menu may be open meanwhile.
  virtual void setMenus(const std::vector<MenuItem>& menus) = 0;
  /// What was chosen since the last call, by click or shortcut: the indices from the menu down
  /// to the item. Items with an edit role are not among them: they reach the window with the
  /// keyboard as key presses.
  [[nodiscard]] virtual std::vector<std::vector<int>> takeChoices() = 0;
  /// The shortcuts of the menu bars inside the window, when they changed: a browser must not
  /// use them for itself too (Ctrl+S would save the page).
  virtual void setWindowShortcuts(std::span<const Shortcut> /*shortcuts*/) {}
};

}  // namespace plum
