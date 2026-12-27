# Design note: persistence (restoring the UI after a restart)

Status (2026-12-18): proposed by Claude at the owner's request ("Go ahead with
persistence.md and then start working on the steps"); all three steps implemented
(docs/NOTES.md, "Settings and persistence"; the guide, "Settings kept between runs").
Differences from this proposal: `SettingsStore` is a concrete class over an
`ISettingsBackend` (file, localStorage, none) instead of an interface; it has `forget()`
(clear, write, stop saving for the run), since the UI would otherwise save its values again
in the next frame; saving is opt in (`SettingsConfig::saveBetweenRuns`, owner); resize grips are excluded from position saving; only reorderable or
detachable tabs save their order. Several running copies share the saved values: a write
changes only the keys its run changed (`ISettingsBackend::update`, under a lock file, instead
of `save`; 2026-12-23). The open questions at the end are for the owner.

## The question

When the user closes an application and starts it again, what should it look like? A
desktop application is expected to come back as the user left it: windows where they were
and as large, the same tab selected, lists scrolled to the same place, panels at the width
the user dragged them to, torn-off tabs in their own windows again. Games keep settings
(volume, key bindings, the last profile) and have save games of their own.

## Two kinds of state

1. **Application state:** the document, the calculator's display, a game's progress. Only
   the application knows what it means, how to version it and when it is safe to write.
   The engine does not save it. It offers a place to keep *small* values (settings) and a
   way to keep a `State<T>` in it; documents and save games stay the application's.
2. **View state:** where the user left the UI. Window positions and sizes, scroll offsets,
   the selected tab and the tab order, torn-off tabs, sizes set with a resize grip. Every
   desktop application needs it, the values live inside engine widgets (the application
   would have to dig them out of `ScrollContainer`, `Tabs`, `NativeWindow`), and the
   restoring has timing problems only the engine can solve (below). This is what the
   engine does.

## What not to do: saving the ECS world

flecs can serialize a world to JSON, but a UI is not data that can be loaded back:
entity ids, `ImageId`s and `FontHandle`s, observers and closures (click handlers,
`bindEach` row builders) cannot be written; and the file would depend on internal
components, so every engine change would break saved files. Toolkits that restore UIs all
rebuild the UI from code and restore a few values by **stable keys** chosen by the
application: AppKit's `frameAutosaveName` and state restoration, Qt's
`saveGeometry`/`saveState`, SwiftUI's `@SceneStorage`, Flutter's `RestorationId`. The
engine does the same.

## Design

### 1. A settings store (module `plum/settings`)

- `SettingsStore`: string keys to string values in memory, loaded from a backend when made
  and written back by `flush()`. Keys are paths by convention (`window/main/size`,
  `gallery/tabs/selected`). `value(key)`, `setValue(key, value)` (marks the store dirty
  only when the value changed), `remove(key)`, `keys(prefix)`, `clear()`, `dirty()`,
  `flush()`. The destructor flushes. One thread (the UI thread), like `State`.
- `ISettingsBackend`: `load() -> map` (nullopt: saved values that cannot be read),
  `update(change) -> bool` (reads again, lets the store change its keys, writes), `flushDelay()`. Backends:
  - **file** (desktop): `settings.txt` in the platform's per-user directory
    (`~/Library/Application Support/<app>/`, `$XDG_CONFIG_HOME/<app>/` or
    `~/.config/<app>/`, `%APPDATA%\<app>\`), written to a temporary file and renamed over
    the old one (a crash while writing leaves the old file). Flushed one second after the
    last change, so dragging a window does not write the disk every frame.
  - **web**: the same text in one `localStorage` item named after the application,
    written at once (`flushDelay` 0): a closing tab runs no more code, so the store must not
    hold anything back. `localStorage` writes of a few kilobytes are cheap.
  - **none**: memory only (tests; `PLUM_SETTINGS_PATH=none`).
- The text format: one `key=value` per line, `#` comments, `\\`, `\n`, `\r` escaped (and
  `=` in keys). Readable and editable by hand; lines it cannot read are skipped. No
  versioning: a value that no longer decodes is ignored and the default used.
- Fruit: `getSettingsComponent()` binds `SettingsStore`, requiring a `SettingsConfig`
  (application name; optional path). `PLUM_SETTINGS_PATH` overrides the file
  (`none`: nothing is read or written), for tests and for starting a program fresh.

### 2. States kept in the store: `persistent<T>`

```cpp
State<bool> sound = persistent(store, "audio/sound", true);
```

Reads the stored value (or the default) and registers the State with the store; whenever
its version moved, `store.sync()` (called by `UiSystem::update`, or by hand) writes the
new value. Values are converted by `SettingCodec<T>`: built in for `bool`, integers,
floating point, `std::string`, enums (as their number), `glm::vec2/3/4` and
`std::vector<std::string>`; applications specialize it for their own types. This fits the
existing pattern: settings already live in States bound to widgets, so persisting one is a
one-line change at its creation.

### 3. View state: `Persist{key}`

A component the application puts on an entity whose view state should survive. Nothing is
saved without it (the app decides). What is saved depends on what the entity is:

| On | Saved under `<key>/...` | Restored |
|---|---|---|
| `NativeWindow` | `position`, `size` (screen coordinates, logical pixels) | before its OS window is made, so it opens in place |
| an entity not placed by layout (floating window, `makeWindow`) | `position` | at its first update, kept inside the window |
| `ScrollContainer` | `scroll` | once its content is laid out and tall enough (below) |
| `Tabs` | `order` (labels), `selected` (label) and torn-off windows (`detached/...`) | at its first update |
| `ResizeHandle` | `size` of its target along its axes | at its first update |

The main window has no entity; `UiSystem::setSettings(store, key)` saves it, and
`restoredWindowConfig(store, key, config)` makes the `WindowConfig` it opens with.

Timing problems that the engine solves for the application:

- **Window geometry before the first frame:** a native window is placed when its OS window
  is made, not moved afterwards (no visible jump). `NativeWindow::position` now follows
  the OS window when the user moves it (like `size` already did), in-canvas windows' too.
- **Scroll offsets need content:** a list filled later (loaded asynchronously, built by a
  binding) has nothing to scroll at the first frame. The saved offset stays *pending* until
  the content is large enough to reach it, then applies in the frame that laid that content
  out (no frame scrolled to the top first). It is given up when the user scrolls first.
  While pending, the saved value is not overwritten by the offset shown.
- **Tabs identified by label:** the saved order is matched by label text; labels not saved
  keep their order after the known ones, saved labels that are gone are dropped. The
  selection is saved as a label too, so reordering or a new tab in a new version does not
  select the wrong page.
- **Torn-off tabs:** their pages exist (the application builds every page into the bar),
  so the engine can tear them off again by itself: the saved windows are recreated with
  `detachTab`/`moveTab` at their saved place and size, without an application hook.
- **Expanded and chosen items** (added 2026-12-27) are saved by their keys, which have to mean the same
  item in the next run. What is expanded comes with `Persist`; a selection only with
  `Persist::selection`, since it is often the program's own state. The restored current item does
  not scroll the list to itself when the scroll offset is kept too. Children loaded on demand are
  asked for with `TreeToggled`, as if the user had opened the item.
- **Positions inside the window:** a restored in-canvas position is kept inside the main
  window (it may be smaller than last time) so the window can be reached.

### Writing

`UiSystem::update` ends with: each `Persist` entity's values written into the store (a
value only changes the store when it differs), `store.sync()` for persistent States, and
`store.flush()` once the backend's delay has passed since the first unsaved change
(`nextFrameIn` asks for the frame that flushes, so an idle on-demand loop still writes).
The store's destructor writes what is left when the program ends.

Keys nothing used in a run stay saved (owner, 2026-12-24; until then they were dropped).
`SettingsStore::removeUnused()`, `removePrefix()` or `clear()` forget values.

## What the application still does

- Choose keys (stable across versions; rename a key to drop a saved value).
- Save its documents and anything the user made (open documents, a game's state).
- Recreate UI that only exists because of the user (a document window per open file):
  the engine saves view state under keys the application picks per document, so restoring
  works once the application recreates the entity with the same key.

## Implementation order

1. `plum/settings`: `SettingsStore`, file/web/memory backends, text format,
   `SettingCodec`, `persistent<T>`, Fruit component; tests with the memory backend and a
   temporary file.
2. `Persist` for native windows (and the main window), free-standing windows, scroll
   containers, tabs (order and selection) and resize handles; `UiSystem::setSettings`.
   Sandbox: windows, tabs, lists and the theme come back after a restart; a "Forget"
   button.
3. Torn-off tabs restored into their windows.

## Open questions (for the owner)

1. Keeping native windows on screen when a monitor is gone: answered (owner, 2026-12-18):
   `IWindowSystem::monitors()`, and windows made at a position are kept inside a work
   area.
2. Maximized/fullscreen state of windows: answered (owner, 2026-12-18): saved and restored
   (`IWindow::setMaximized`/`setFullscreen`, `NativeWindow::maximized`/`fullscreen`).
3. Tabs moved between two application-made bars of one group: answered (owner,
   2026-12-18): a bar takes back the labels of its saved order from the other bars of its
   group.
4. Text field drafts: answered (owner, 2026-12-18): offered, through `Persist` on the
   field (never for password fields).
