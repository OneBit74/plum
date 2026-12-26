# Changelog

What changed for programs that use PLUM. Until 1.0, a new minor version (0.3) may change the API, and a new
patch version (0.2.1) does not.

## 0.2.0 (not released yet)

The first public version.

- **Layout:** rows, columns and grids, with fixed, growing and percent sizes, scrolling and wrapping.
- **Widgets:** buttons, checkboxes, switches, radio groups, sliders, number and text fields, dropdowns,
  tabs, menus, trees, lists, tables, color pickers, split panes and docking.
- **Text:** drawn from its curves, with shaping, right-to-left scripts, fallback fonts, styled parts, links
  and input methods.
- **State and bindings,** keyed lists, undo, saved settings, animation, themes, templates and template
  files.
- **Desktop:** several native windows, system menu bar on macOS, file dialogs, drag and drop, screen
  readers.
- **Games:** gamepads, embedding into a bgfx renderer, UI in a texture, shaders of your own. The last
  three are experimental.
- **Systems:** macOS (Apple Silicon), Linux, Windows (x86_64) and the browser, there also
  with fingers.
- **Widget libraries:** `plum_widget_library`, a template to start from (`nix flake init -t ...#widgets`),
  and `Plum::testing`, which drives a UI in tests without a window or a GPU.
- **An Inspector** for development builds.
- **Testing:** `plum::UiTest` uses a UI as a person would, without a window.
- **A tutorial** of 23 lessons, and a guide.
