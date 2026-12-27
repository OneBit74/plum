# Design note: dev mode, the inspector and templates

Status (2026-12-21): roadmap proposed by Claude at the owner's request ("create a design
roadmap under docs. Identify subtasks and open design decisions. Lets create a sequence of
managable work chunks"), from the owner's task description. Nothing is implemented yet.
The owner decided D1–D8 and D10–D14 on 2026-12-21 (see "Design decisions") and D9 (the
template file format) on 2026-12-22. Where the parts below discuss options, the
decided one is the one the table names.

## The request

The owner's requirements, numbered as in the task:

1. An application has a **dev mode** that a function turns on and off.
2. An application can be built **without** dev mode, with no overhead.
3. With dev mode on, a **native window** opens with the dev UI.
4. The dev UI has **resizable, dockable tabs**:
   1. *entity tree*: every ECS entity by name and id, children can be collapsed. Clicking
      an item selects the entity in the detail view and the render view;
   2. *entity detail*: every engine component of the entity, with editable values. Changes
      show at once in the application's UI and in the render view;
   3. *entity render*: the entity drawn on its own.
5. In dev mode **every visual** in the application's UI can be clicked.
6. Clicking a visual selects it in the tree and the detail view.
7. The dev UI also edits **templates**. Elements in the application's UI are instances of
   templates, and a change to a template shows on its instances at once.
8. A selected entity can be **moved, scaled and turned** in the application's UI with
   handles that can be dragged. These handles do not take part in dev-mode selection, so
   the same item stays selected.

The owner's reasons: a dev mode built into the program is easier to maintain for engine
developers; WYSIWYG makes trying design ideas quick; templates make GUI parts abstract and
composable.

## What exists already

| Needed for | Exists | Missing |
|---|---|---|
| Dev window | `NativeWindow` entities (OS windows; in-canvas windows on the web), `Persist` for its place | - |
| Dockable tabs | `Tabs` (closable, reorderable, `detachable` into native windows, `group`s that accept dropped tabs), `ResizeHandle` | split panes, a dock layout (splits + tab stacks + drop zones) |
| Entity tree | `bindEach` (keyed rows), `ReorderableChildren`, `ContextMenu` | a tree view widget (collapsing, keyboard, selection); virtualization (roadmap 3.3) |
| Detail view | `NumberField`, `ColorPicker`, `Checkbox`, `Dropdown`, text fields, `Slider` | component **reflection** (names, fields, types); editors for handles, paths, optionals |
| Picking any visual | `pick()`/`pickTopmost()` in entity coordinates, stacking contexts, clip shapes | a pick that also hits *non-interactive* visuals; `PathVisual` has no hit test (roadmap 2.5) |
| Handles | `Draggable` (grabbed point kept, turned and scaled parents), `confine`, snap points | rotate/scale handles; a rule for entities that layout places |
| Render view | several surfaces per renderer, draw lists per surface | drawing a *subtree* on its own; render to texture (roadmap 3.2) |
| Templates | `spawn`/`compose`, `Bundle` (compile-time groups), widget components that build their parts in the update step | everything: definitions, instances, propagation, storage |
| Reflection | flecs 4.2 is built **in full** (meta, JSON, script, prefab and slot addons are there, unused) | registering the engine's components with flecs meta |

Notes:

- The sandbox's "Inspector" is a demo of a second native window that shows the Settings
  States. It is not part of this feature and keeps its name only until D13 decides names.
- The sandbox's `Anchor` (test anchors for the browser test) and the engine's
  `SnapAnchor` already use the word "anchor".

## Parts of the work

### A. The dev-mode switch and building without it (req. 1, 2, 3)

- A CMake option `PLUM_DEV_TOOLS` (default ON for debug, OFF for release and the nix
  package, D1) builds a separate library `plum_dev` (`plum/dev/`) and defines
  `PLUM_DEV_TOOLS=1` for code that links it.
- API: `plum::dev::setEnabled(UiSystem&, bool)` / `isEnabled()`. Without dev tools the
  header has `inline` no-ops (D2), so application code compiles unchanged and the calls
  vanish.
- The engine has one hook: `UiSystem` holds a `DevHooks*` (null unless `plum_dev`
  installs one) that is called at three places in `update`/`draw` (before pointer input,
  after the frame's transforms, after `draw`). Without `PLUM_DEV_TOOLS`, `#if` removes
  the member and the calls, so the hot path is the same code as today. A test builds a
  configuration without dev tools and checks that no `plum::dev` symbol is linked
  (`nm`), and `ui_bench` numbers stay where they are.
- Turning it on opens the dev window (`NativeWindow`, `Persist{"plum-dev/window"}`);
  closing the window turns dev mode off; `F12` (configurable) toggles it in dev builds.

### B. Where the dev UI lives (D3)

The dev UI is built with the engine itself. The question is whether its entities live in
the **application's world** or in a **world of their own**:

- *Same world:* simplest (one `UiSystem`, native windows work as they do now). But the
  inspected tree contains the inspector, the application's own `world.each`/queries see
  dev entities, and editing the inspector through itself can break it.
- *Own world* (decided): a second `flecs::world` and `UiSystem` that draws into the dev
  window's surface; the inspected world is reached through a `flecs::world&` only. The
  tree and the queries stay clean, and the inspector could later inspect another
  process's world.

**Spike result (chunk 1, 2026-12-21; `tests/two_worlds_test.cpp`).** On desktop a second
world needs no engine change. Both `UiSystem`s get the same `IWindowSystem` and main window
(`setWindowSystem`); the loop updates and draws the application's world, then the second
world with an empty root and no main-window input. What works unchanged:

- The second world's `NativeWindow` gets an OS window (owned by the main window) and a
  surface of its own, is laid out at its size and drawn only into its surface; the main
  surface gets only the application's draws. Closing it removes its surface; the
  application goes on. In the renderer, beginning a surface that was already begun in the
  frame adds to its draw list (it is only cleared at the first begin), which is what lets
  the second world's `draw` switch surfaces and return to the main one.
- Input: each `UiSystem` reads its own windows' pointer and keys, so a click in the
  Inspector never reaches the application and the other way round; focus is per window.
- An application-modal `NativeWindow` blocks only its own world's windows: the Inspector
  keeps working while the application shows a dialog (wanted: the dialog can be
  inspected), and a press in the Inspector does not bring the dialog forward.
- Frame demands are per world: the loop asks for
  `std::min(UiSystem::nextFrameIn(app), UiSystem::nextFrameIn(dev))`.
- One `SettingsStore` serves both (`setSettings` on each); keys must not collide, so
  everything of the Inspector lives under `plum-dev/`, and its `UiSystem` gets no main
  window key. `sync()` and `flushIfDue()` running twice a frame are harmless.

What needs work (assigned to chunks below):

1. **Accessibility** (chunk 2, done: `AccessWindows::NativeOnly`): `setAccessibility` on the second `UiSystem` would also
   send its (empty) main-root tree to the main window's connection and replace the
   application's tree. The second `UiSystem` needs a mode that serves its native windows
   only (`forWindow` connections) and leaves the main window alone.
2. **Wake-ups and posting** (chunk 2, done: the Inspector's world wakes the main window): `setUiWakeup` is per world; the Inspector's world
   needs one too, or work posted to it does not wake a sleeping loop.
3. **Drawing into the main window from the second world** (chunk 9, and the web below):
   the overlay and handles are drawn into the application's window by the Inspector's
   world. The draw list sorts by (layer, stack, z): the two worlds' layers and stacking
   ranks are independent, so the overlay would interleave with the application's
   windows. Rule: layer 255 is reserved for dev tools (the application's modals and
   in-canvas windows take the highest layer *in use*, which stays below it unless an
   application uses 255 itself; the guide will say so).
4. **The web, no OS windows** (chunk 17, done; see the chunk table): the Inspector becomes an in-canvas window under
   the second world's root, drawn into the main surface (on the dev layer, item 3). Both
   worlds then need the main window's pointer and keys, so input must be arbitrated: the
   Inspector's world goes first; while the pointer is over its window, or it holds a
   press, a drag or the keyboard focus, the application gets the pointer without buttons
   and wheel and no keys (like a frame behind a modal window). That needs a small API on
   `UiSystem` (what of the input the update used). Desktop does not need it.
5. **Not tried on a GPU**: two `UiSystem`s drawing in one bgfx frame was checked with the
   mock renderer and by reading the renderer (above), not on hardware: `NativeWindow` has
   no hidden flag, so a GPU test would open visible windows. Chunk 2's sandbox toggle
   shows it by hand on macOS.

### C. Reflection: which components, which fields (req. 4.2, D4)

The detail view, template storage (part J) and undo all need to read and write component
fields by name. Options:

1. **flecs meta** (recommended): `world.component<BoxVisual>().member("size", &BoxVisual::size)...`
   for every engine component, registered by `plum_dev` (and by template loading, see
   D9). flecs then knows names, types and offsets, and its JSON addon can serialize them.
   Types flecs cannot describe (`std::string`, `std::optional`, `std::vector`,
   `ImageHandle`, `FontHandle`, `Path`, `std::function`) become *opaque* types with
   serialize/assign hooks or are marked "not editable".
2. Hand-written descriptors per component (`Field{"size", Vec2, offset}`): no flecs
   dependency in the format, but a second registration of the same thing.
3. C++26 static reflection (P2996): would need no registration at all, but it is in GCC 16
   only, not in clang 22 (macOS, web), the same reason `Bundle` uses structured bindings.
   Revisit when clang has it; option 1 keeps the registration in one file, so it can be
   replaced.

"Components managed by the engine" (req. 4.2): the components that `UiSystem` registers.
A test walks them and fails when one has neither a description nor an entry in a
"not editable" list, so a new component cannot be forgotten. Application components are
shown by name and size only, unless the application registers meta for them (shown in the
guide).

Writing a field goes through one function that knows the engine's rules: `modified<T>()`
after the write (widget observers only see `set`/`modified`), `markLayoutDirty` for layout
inputs, `set` for `StackingContext::order`, reloading for `fontPath`/`path` fields.

### D. Selecting in the application's UI (req. 5, 6, D5, D6)

- **Picking every visual:** a dev pick (`plum::dev::pickVisual`) built on the same
  traversal as `pick()`: draw order, stacking contexts, clip shapes and entity coordinates
  (CLAUDE.md "Pointer input"), but it hits every entity with a visual (`BoxVisual`,
  `ImageVisual`, `TextVisual` by its text bounds, `LayoutRect`) whether `Interactive` or
  not. `PathVisual` hits by its bounds first; exact stroke hits come with roadmap 2.5.
  Tests include a turned and a scaled case.
- **Who gets the click (D5):** while dev mode is on, does a click in the application select
  (and the application never sees it), or does the application keep working and selection
  needs a modifier or a "pick" button (browser devtools' "select an element")?
  Recommendation: a *select mode* switched by a button in the dev UI and a shortcut
  (`Ctrl+Shift+C`), on when dev mode opens. In select mode the dev hook takes all pointer
  input in the application's windows before `pointer` runs, so nothing in the application
  reacts. Off, the application works normally and Alt+click still selects.
- **Hover:** in select mode the entity under the pointer gets an outline and a small label
  (name, id, size), like browser devtools.
- **What a click selects (D6):** the topmost visual is often a part a widget built (the
  label inside a button, a checkbox's tick). Recommendation: select the topmost entity,
  show its chain in a breadcrumb, and let a second click on the same place (or Alt+wheel)
  step to the parent. Entities widgets make get a `WidgetPart` tag so that the tree can
  hide or dim them (part E).

### E. Entity tree (req. 4.1)

- A general **tree view widget** in the engine (desktop apps need one, roadmap 3.3):
  rows with expand arrows, indentation, selection, keyboard (arrows, Left/Right
  collapse/expand, type-to-search), built on `bindEach` with keys = entity ids so that
  expanded state, focus and scroll stay when the tree changes. Virtualization (rows only
  for visible items) is needed for worlds with thousands of entities; first version
  without, with a measured limit (D7).
- The **entity tree panel**: roots are the application's window roots (main root, each
  `NativeWindow`); each row shows name (or the most telling component: `TextVisual` text,
  widget type) and id. It follows the world through a cheap per-frame diff of `ChildOf`
  for expanded nodes only. A filter field, a toggle for widget parts and engine internals
  (observer entities are children too, see the HANDOFF flecs pitfalls), and selection
  synced both ways with part D.
- **Structure editing lives here** (task question 3; recommendation): context menu and
  shortcuts for *add child* (Box, Text, Image, layout container, a widget, an instance of a
  template), *delete*, *duplicate*, and drag to reorder or move under another parent
  (`ReorderableChildren`/drag and drop). The detail view edits the *components* of one
  entity ("Add component" there). This is the split most editors use (Unity's hierarchy +
  inspector, Godot's scene dock + inspector, Figma's layers + properties), so users know
  it. A combined view would put a tree of thousands of rows and long property lists in one
  scroll area.

### F. Entity detail (req. 4.2)

- One collapsible section per component, one row per field. Editors by type: `float`
  (`NumberField` with drag-to-scrub), `vec2/vec4` (number fields side by side), colors
  (`ColorPicker` in a popup), `bool` (`Checkbox`), enums (`Dropdown`, names from meta),
  strings (text field), `optional<T>` (checkbox + editor), `SizeRule` and other small
  structs (nested rows), handles (the path, a file picker later), read-only rows for
  computed components (`WorldTransform2D`, `LayoutRect`).
- Values the application changes (animations, layout) refresh every frame, except the
  field being edited.
- Edits go through part C's write function and onto an **undo stack** (Ctrl+Z /
  Ctrl+Shift+Z, Cmd on the Mac shortcut style); all edits of one drag or one typing burst
  are one step. The stack is the engine's undo service (part P, D14), not a private one.
- "Add component" / "Remove component" from the list of described components.

### G. Entity render (req. 4.3, D8)

Show the selected entity and its subtree alone, fitted into the panel:

1. *Draw it again into the dev window* (recommended first): a `drawSubtree(entity,
   renderer, transform, clip)` that runs the scene's draw pass for one subtree with a
   transform that maps its bounds into the panel, into the dev window's surface. No new
   render target; uses the subtree's current layout, so it shows the entity as laid out in
   the application. Things to settle: the subtree's own layers and stacking contexts
   become steps of z in the panel; popups that belong to it but live elsewhere are left out; a
   checkered background shows transparency.
2. *Render to texture* (roadmap 3.2, "rendering the UI into a texture"): the subtree drawn
   into an offscreen target, shown as an image. Needed for games anyway; once it exists
   the render view can switch to it (zoom without redrawing, pixel peeking).
3. Later: a layout preview at another size ("how does this template look at 200 px
   wide?"): lays the subtree out again in a copy; that belongs to templates (part H).

### H. Selection overlay and handles (req. 8, D10)

- The overlay draws in the application's window (the selected entity lives there) on a
  layer above everything, from entities tagged `DevOverlay` (or, with D3's own world, a
  small overlay scene drawn after the application's). The dev pick, the application's
  `pick()`, focus, accessibility, persistence and the entity tree all skip it, so dragging
  a handle never changes the selection (req. 8).
- Handles: the turned rectangle of the entity (its `LayoutRect`/visual in its own
  coordinates, mapped through `WorldTransform2D`), a move area, corner and edge handles for
  scale, a rotate handle above the top edge (Shift snaps to 15°), the pivot. All pointer
  math in the entity's own coordinates (owner's rule); tests with a turned and scaled
  entity inside a turned parent.
- **Laid-out entities (D10):** layout overwrites the position and size of what a
  `LayoutContainer` places, so a dragged laid-out button would jump back. Options: (a)
  handles only on `Floating`/free entities, laid-out ones show the outline and edit
  `LayoutItem` sizes with the edge handles; (b) a drag makes the entity `Floating` (the
  edit is visible but changes the layout); (c) handles edit a separate offset applied after
  layout (`Transform2D` is relative; a new `LayoutOffset`). Recommendation: (a), with
  rotation and scale allowed everywhere since layout does not write them (check).
- Edits from handles go onto the same undo stack as detail edits.

### I. Docking (req. 4)

A general engine widget, useful far beyond the dev UI (roadmap 3.3, desktop):

- `DockSpace`: a tree of splits (row/column, ratios, a drag handle between children, min
  sizes) whose leaves are tab stacks (the existing `Tabs`).
- Dragging a tab over a dock space shows drop zones (left, right, top, bottom, center of a
  stack); dropping splits or joins. It reuses the tab drag and drop that already works
  between bars of a `group` and the tear-off into native windows; a torn-off window can
  hold a dock space of its own and be docked back.
- The layout (tree, ratios, which tab where) is persisted with `Persist` by tab key, which
  also fixes the "tabs matched by label" weakness (roadmap 4.1) for dock spaces.

### J. Templates (req. 7, D9, D11)

What a template is: a named tree of entities with component values (a button with its
background, label and icon; a card; a list row), from which **instances** are made. A
change to the template's values or structure shows on every instance at once; an instance
can override single values (this button's label text) and keeps them.

Model options:

1. **flecs prefabs with inheritance** (`IsA`): flecs has prefab trees, instances of them
   (children are copied), and *slots* (`SlotOf`: named parts of a prefab, reachable from
   an instance, exactly the task's "anchors"). But flecs v4 copies component values into
   instances by default (`OnInstantiate, Override`), so changes do not propagate; with
   `(OnInstantiate, Inherit)` instances share the prefab's value, but then every engine
   query that writes per instance (layout writes `LayoutRect`, widgets write their state,
   `ensure` silently makes an override) must handle shared components; the engine's
   queries are written for owned components today.
2. **Engine templates over plain entities** (recommended): a `Template` is data (or a
   hidden prefab entity tree, flecs `Prefab` tag, kept out of queries); `instantiate(parent,
   template)` builds normal entities with `spawn` and records `InstanceOf{template, part}`
   on each. A sync step (in the dev hook, so it costs nothing without dev tools) copies a
   changed template value into every instance that has not **overridden** that field
   (overrides are tracked per instance as a set of (component, field)); added and removed
   template children are added to and removed from instances. The engine's systems keep
   seeing owned components only. Without dev tools templates are still instantiated (they
   are how the application builds its UI), just never changed at run time.
3. Rebuild instances on every template change: simple, but loses state (focus, typed text,
   scroll, animations) and overrides.

Widgets inside templates store the **widget component** (`Checkbox{...}`, `Tabs{...}`),
not the parts the widget builds; parts are rebuilt by the widget as today and marked
`WidgetPart` (part D), so templates stay small and widget changes in the engine reach old
templates.

Templates nest (a toolbar template contains button instances); an instance inside a
template is a reference, not a copy. Cycles are refused.

### K. Behaviors: connecting logic to templates (task question 1, D11)

(The task called this "wiring"; the owner chose the name **behavior**, D13.)

The application's code must find the template's parts and attach behaviour, and the
template author must know which parts the code expects. Options, combinable:

1. **Named parts** (recommended core): a template marks entities as parts
   (`Part{"clickSurface"}`); code gets them with `instance.part("clickSurface")`. Like WPF's
   `PART_` names in control templates and flecs slots.
2. **Behavior contracts** (decided, on top of parts): code declares what a behavior needs,
   `struct Counter { PartRef clickSurface; PartRef label; }` registered as
   `behavior<Counter>(world, "counter", fn)`; a template (or an instance) names its behaviors,
   which run at instantiation. The inspector lists the parts a behavior expects and marks
   the missing ones as errors, so a designer can see that the template no longer fits the
   code. Behaviors are compiled in, matching the owner's idea of "compiled-in logic
   wirings".
3. **Bindings by name:** template fields bound to named States (`text: counter.value`)
   that the application provides (`provideState("counter.value", state)`), on top of
   `bind`. Gives simple templates logic without code; later.

Events already bubble (`Click` with `handled`), so many behaviors attach one observer to
the instance root and look at which part was hit.

### L. Template storage (task question 2, D9)

Templates are authored data with stable names, unlike the world (the persistence note
explains why the world is not saved): only described components, versioned, no entity
ids, no handles (paths instead of `ImageHandle`/`FontHandle`).

- **Format** (D9, owner, 2026-12-22): a **small subset of C++**, so that one file can be
  compiled into an application (`#include`, no parsing and no file at run time, misspelled
  fields and wrong types are compiler errors) or read at run time by the engine's own
  parser over the reflection (hot reload, the editor, skins). The developer chooses;
  `tests/template_file_test.cpp` takes the same files both ways and compares the results:

      node("Card",
        LayoutContainer{.padding = glm::vec4{8}, .gap = 4.5F},
        node("title", TextVisual{.text = "Title"}),
        use("Button", "save",                              // a nested instance
          LayoutItem{.pushToEnd = true},
          with<&TextVisual::text>("label", "Save")))       // an override: part, value

  Allowed are `node`, `use`, `at`, `with`, `link`, components with designated initializers,
  literals, enumerators, braced values and lists, `SizeRule::grow()` and its siblings, and
  comments; no expressions, variables or helper functions (`surface(...)`), which would
  compile but not load. Overrides name their field, since compiled code cannot tell a field
  that was written from one left at its default. References to entities are `link<>`, since
  the entity does not exist yet when the component's value is made. Names are part names
  (`Part`), as code finds them. Every editable engine component is an aggregate described in
  declaration order, as designated initializers need (a test keeps it so). Built 2026-12-22
  as `plum/ecs/template_file.hpp`; what files cannot hold is in the roadmap. No paths by
  position for entities without a part name (2026-12-27): they would point at something else
  once the base is reordered. The base's entity gets a `Part` instead, which the Inspector
  offers when a save would lose something for want of one.
  Considered: JSON through flecs meta (easy, but compiling it in needs a generator that
  knows the types), XML (fits the tree, but not nested values, lists and optionals; the
  same generator), flecs script (a second language with its own template semantics).
- **Where they live** (task question 2): both. Template files sit in the application's
  source tree and are **compiled** into the program (`#include`, wrapped by a CMake
  function, `plum_add_templates(target dir)`), so release builds need no
  files (and the web build has no file system). With dev tools, the program also knows the
  source directory and **loads from disk with hot reload** (file watching), and the editor
  **saves back to the source files**, so a designer's change ends up in git.
- The editor writes template files only (the subset above); editing an application's other
  C++ code is not attempted.

### M. Editing templates in the dev UI (req. 7)

- A template list (panel): create, rename, duplicate, delete; open a template.
- An open template is shown in the same tree/detail/render panels as an entity (the tree
  shows the template's entities, the render view shows a preview instance), so there is
  one way of editing. Selecting an instance in the application offers "edit template" and
  "edit this instance" (overrides shown in bold with a reset, like Unity/Figma).
- "Make template from selection": turns an entity subtree into a template and the subtree
  into its first instance.
- Saving writes the file (part L); unsaved templates are marked; undo covers template
  edits.

### N. The dev UI made from templates (task question 5, D12)

Building the dev UI's own panels from templates tests the template system on a real UI
(dogfooding) and shows users how to use it. Recommendation: yes, the dev UI is built from
embedded templates once part J/L exist (chunk 15), but editing the dev UI is done by
opening its template files like any other in a second program run, not by inspecting the
running dev UI through itself (with D3's own world it is not in the inspected world
anyway). This keeps the dev UI working while its templates are being changed.

### O. Cross-cutting

- **Web:** native windows become in-canvas windows, so the dev UI covers the application
  in the browser; templates are embedded only, saving is a download. Acceptable for the
  first version.
- **Persistence:** the dev window, dock layout, select mode and panel sizes persist under
  `plum-dev/` keys; they must not mix with the application's keys.
- **Accessibility:** the dev UI's controls get `Accessible` roles like other widgets; the
  overlay is hidden from screen readers.
- **Sandbox:** dev mode toggle in Settings, a Templates page in the Gallery with
  instances; the browser interaction test drives select mode, a detail edit and a
  template change (`sandbox: ...` reports).
- **Guide/ALGORITHMS:** a guide chapter "Dev mode and templates", ALGORITHMS entries for
  dev picking, the template sync and the dock tree.

### P. Undo service (D14)

The owner chose an engine-level undo service that applications can use for their own
documents, rather than a stack private to the inspector. Sketch:

- `UndoStack` (in `plum/core` or a small `plum/undo` module, no ECS dependency): commands
  with `undo()`/`redo()` and a label ("Move Button", "Change color"); `group` scopes that
  make one step from many changes (one drag, one typing burst); merging of consecutive
  changes to the same target; a limit; `canUndo`/`canRedo` and labels as `State`s so menus
  bind to them; a "clean" mark for unsaved-changes indicators.
- Helpers for the common case: a command that records a component field's old and new
  value (through part C's write function) and a command for a `State<T>` change.
- Shortcuts: Ctrl+Z / Ctrl+Shift+Z / Ctrl+Y, Cmd on the Mac style (`ShortcutStyle`).
  Which stack a shortcut goes to is the app's choice (owner's principle "the app
  decides"): one per document or window; text fields keep their own `TextEditor` undo
  while focused.
- The inspector owns one stack for its edits (detail panel, handles, tree, templates).
- Sandbox: an undo/redo demo (e.g. the layout panel's values with Undo/Redo buttons and
  the shortcuts); guide section; ALGORITHMS entry for merging and groups.

## Design decisions

Decided by the owner on 2026-12-21 unless marked open.

| # | Question | Decision |
|---|---|---|
| D1 | `PLUM_DEV_TOOLS` default per preset | On in debug (and gles), off in release and the nix package; the installed package records it like `PLUM_ACCESSKIT`. The web preset (a release build, the only web preset) has it on for now (owner, 2026-12-21), so the Inspector can be tried in a browser. |
| D2 | Dev calls in a build without dev tools | Inline no-op stubs in the header: application code compiles unchanged. |
| D3 | Where the inspector's entities live | Its own flecs world and `UiSystem` (spike first: two `UiSystem`s on one window system and renderer). |
| D4 | Reflection | flecs meta, registered in one place; opaque types for strings, optionals, handles, paths. |
| D5 | Does dev mode take the application's clicks? | A select mode (inspector button + Ctrl+Shift+C), on when dev mode opens: clicks select and the application sees nothing; off, the application works and Alt+click selects. |
| D6 | Which entity a click selects | The topmost visual; a breadcrumb shows its ancestors, a second click on the same place steps to the parent. |
| D7 | Virtualizing the entity tree | Build without, measure with a ~1500-entity world; virtualize if a full expand costs more than ~2 ms per frame. Measured in chunk 6: 4.4 ms for 1516 entities, so virtualize. Done 2026-12-21: the tree view makes rows only for the items in view; fully expanded, 0.6 ms (1516 entities), 1.0 ms (2916). |
| D8 | Render view | Redraw the subtree into the dev window first; render to texture once roadmap 3.2 exists. |
| D9 | Template file format | Owner, 2026-12-22: a small subset of C++ that can be compiled into the application or parsed at run time, as the developer chooses (part L). |
| D10 | Handles on laid-out entities | Move only on free (`Floating`) entities; laid-out ones resize through `LayoutItem`; rotate and scale everywhere. Owner, 2026-12-21 (after chunk 9): every entity with a layout size, free ones such as panels too, resizes through its `LayoutItem` (Alt scales), and a resize never changes a rule's kind (fit and grow axes are left alone: the user might not expect the change and end up with bad scaling). |
| D11 | Template model and logic | Engine templates over plain entities with per-field overrides and a dev-time sync; named parts + behavior contracts compiled in; bindings by name later. |
| D12 | Inspector built from templates | Yes, once templates work; its templates are edited as files, not live through the running inspector. |
| D13 | Names | See below. |
| D14 | Undo | An engine undo service applications can use too (part P); the inspector is one user. |

### D13: names (task question 4)

| Task's word | Concern | Decision |
|---|---|---|
| dev mode | Clear to developers. | **dev mode** for the switch (`plum::dev`, `PLUM_DEV_TOOLS`), like browsers' "developer tools". |
| dev UI | Not a known term. | **Inspector** (Xcode, Safari, Godot); the sandbox's current "Inspector" demo window gets another name. |
| template | The alternatives are taken: "component" means an ECS component here, "prefab" is the flecs/Unity term (narrower in flecs), "blueprint" is Unreal's scripting. | **template**, **instance**, **override**. |
| anchor | Already used twice (sandbox test anchors, `SnapAnchor`). | **part** (WPF/WinUI "template parts"): `Part{"clickSurface"}`, `instance.part(...)`. |
| wiring | Unusual; "binding" is taken by `bind`. | **behavior** (Unity/Blend): `behavior<T>("name", fn)`. |

## Work chunks

Each chunk is one or a few commits that build warning-free, pass the tests, and bring
their guide section, sandbox demo and notes in docs/NOTES.md (CLAUDE.md). The order puts the
general engine pieces and the hard spikes early, and the template system after the
inspector, so each step is usable on its own.

| # | Chunk | Needs | Delivers / tests |
|---|---|---|---|
| 1 | **Spike: second world** (D3). Done 2026-12-21: works on desktop without engine changes; findings in part B. | - | `tests/two_worlds_test.cpp`. |
| 2 | **Dev module skeleton**. Done 2026-12-21: `plum/dev`, `PLUM_DEV_TOOLS`, the `DevHooks` point, the Inspector window in its own world (F12, close button, persisted place), `AccessWindows::NativeOnly`, a wake-up for its world, the dev layer for in-page windows, the sandbox's Dev mode switch and Mirror rename. Differences from the plan: `install(ui, config)` connects dev tools with dev mode off (so the toggle key works before any `setEnabled`); `ui_bench` was not rerun (a build without dev tools compiles the same code, the hook is removed by the preprocessor). | 1 | `tests/dev_mode_test.cpp`, `tests/check_no_dev_tools.cmake`. |
| 3 | **Reflection**. Done 2026-12-21: `plum/ecs/reflection.hpp` (in `plum_ecs`, so templates can use it in builds without dev tools): `registerReflection`, roles per component (`Editable`, `Computed`, `Internal`, `Event`, `Value`), `fieldsOf`, `readField`/`writeField` with JSON values and dotted paths, `reflect<C>` for application components, opaque `std::string`, `std::optional` (a list of 0 or 1 values) and `std::vector`. The Inspector registers it for the application's world when dev mode first turns on. Differences from the plan: instead of a "not editable" list every component has a role (internal by namespace for `detail` and anonymous ones); handles, callbacks and `Path` are left out of the descriptions rather than marked; unknown members in JSON are skipped (flecs has no strict mode for members); a text field's text is not a field yet (it lives in its editor). | - | `tests/reflection_test.cpp`: every engine component of a UI with every widget has a role, shown ones are described; every field round-trips; writes are atomic, seen by observers and laid out. |
| 4 | **Undo service**. Done 2026-12-21: `plum/core/undo.hpp` (`UndoStack`, header only: steps, groups, explicit merging through `UndoCommand::absorb`, limit, clean mark, `State`s for menus; `StateChange`/`setState`) and `plum/ecs/undo.hpp` (`FieldChange`/`writeField` with a stack on top of reflection, `undoShortcut`, `useUndoStack(scope, stack)`: shortcuts inside a scope, and every `UserAction` inside it ends merging; `emitUserAction` reports presses, key presses, screen-reader actions and the application's own input). Sandbox: the layout panel's volume and quality with Undo/Redo buttons and the shortcuts. Differences from the plan: merging ends at each separate user action (not by time); groups nest into the outermost. | 3 for field commands | `tests/undo_test.cpp`; browser test step (Undo/Redo buttons); guide section "Undo and redo". |
| 5 | **Tree view widget** (engine, general). Done 2026-12-21: `TreeView` (flat depth-first `TreeItem`s with keys, `expanded`, `selected`), lazy children (`hasChildren` + `TreeToggled`), single selection following focus, WAI-ARIA keys, type-to-search, double click / Enter activate, rows kept per key, `Tree`/`TreeItem` accessibility roles with levels. Differences from the plan: rows are reconciled by the widget itself (with `bindEach`'s `placeRows`), not through `bindEach`, since widgets are driven by their component; the sandbox demo is a page of the Widgets window (the Gallery's vertical bar is full); multi-selection, drag to move items and virtualization are left open (roadmap 2.1; virtualization per D7 after chunk 6's measurement). | - | `tests/tree_view_test.cpp` (incl. a turned tree); Widgets window "Tree" page and browser test step; guide section `TreeView` with picture. |
| 6 | **Entity tree panel**. Done 2026-12-21: the Inspector's tree of the application's root and native windows (name, kind, text, `#index`), rebuilt after each application update for expanded entities only; filter field; switches for widget parts (new `WidgetPart` tag on everything widgets make) and observers; selection with `dev::select/selected` (a hidden part marks its nearest listed ancestor). **D7 measured** (ui_bench `inspector`, release build with dev tools, M-series Mac): collapsed +0.06 ms per frame; the whole 1516-entity screen expanded (1261 rows) +4.4 ms (item rebuild 0.47, the Inspector's update 0.6, drawing its rows ~2.8 ms), 2916 entities (2461 rows) +9.6 ms: about 3.6 µs per row, over D7's 2 ms, so the tree view gets virtualization. | 2, 5 | `tests/entity_tree_test.cpp`, `DevModeTest.TheEntityTreeFollowsTheApplicationsWorldAndTheSelection`; browser test step (a click on the root row). |
| 7 | **Detail panel**. Done 2026-12-21: the Inspector's right column (window 760x560): a section per component (editable, computed read only, undescribed by name and size; internal counted), editors by meta type (number fields without buttons, checkbox, dropdown of enum names, text field, a number field per member of small vectors, color swatch with a picker, struct members indented, optional = checkbox + value editor, JSON text for the rest), values refreshed every frame except a focused text, "Add component" and remove buttons, all edits on the Inspector's `UndoStack` (`dev::undoStack`; Undo/Redo buttons, shortcuts). Engine additions: `NumberField::buttons`, `OptionalType` in reflection, `UiSystem::applyDevChanges` (an edit is laid out before the frame is drawn). Differences from the plan: no drag-to-scrub (Up/Down and typing step; scrubbing belongs to `NumberField` and is left open); a text field's text is still not a field. | 3, 4, 6 | `DevModeTest.TheDetailPanel*`, `DevModeTest.AnEditChangesTheEntityAndItsLayoutInTheSameFrameAndUndoRestoresIt`; browser test step (Up/Down in the root's x position). |
| 8 | **Dev picking + select mode**. Done 2026-12-21: `pickVisual`/`visualArea` (engine: the scene pick for every drawn entity, behind modals too), select mode (switch, Ctrl/Cmd+Shift+C, on when dev mode opens) taking the pointer of every application window (`DevHooks::windowPointer` for native ones), hover outline and label drawn from the Inspector's world into the window under the pointer (`UiSystem::nativeSurface`), click selects, same place again steps to the parent, Alt+click outside select mode, a breadcrumb of ancestors above the detail panel. Differences from the plan: the overlay is not on the dev layer of the application's draw list but submitted after the application into that window's surface (also native windows); no Alt+wheel stepping. | 6 | `InteractionTest.PickVisual*`, `ModalTest.PickVisualReachesWhatTheModalCovers`, `DevModeTest.InSelectMode*`, `DevModeTest.SelectMode*` (turned and scaled, native window), `DevModeTest.TheBreadcrumbSelectsAnAncestor`; browser test step (two clicks on the layout panel's header, the shortcut). |
| 9 | **Overlay and handles**. Done 2026-12-21: the selection outlined in the window that shows it with eight size handles, a rotate handle (Shift: 15° steps) and the pivot, drawn from the Inspector's world on the dev layer after the application (like chunk 8's hover outline), hit-tested in each handle's own coordinates before select mode's pick; move by the area inside the outline (select mode, free entities, 3 px threshold: a shorter press is a click), scale keeping the opposite handle in place, entities with a layout size resize through their `LayoutItem` rule values, never changing a rule's kind (D10, owner's addition; Alt scales), each drag one undo step on the Inspector's stack; `dev::Handle`, `dev::handlePosition`. Then: a draggable pivot (a free entity's center by default, snapping to the handles; laid-out entities turn about their origin), Shift keeps proportions when resizing, a GPU test of the overlays under partial redraws and kept frames. Differences from the plan: the pivot is the Inspector's, not a component; handles work outside select mode too (the move area and the pivot do not). | 7, 8 | `HandleTest.*` in `tests/dev_mode_test.cpp` (turned and scaled parents, laid-out, outside select mode, native window, pivot, Shift); `gpu_dev_overlay` (Metal); browser test step (a row turned 45° and back; the layout panel moved, widened and Alt-scaled, then undone with the Inspector's Undo button). |
| 10 | **Render view**. Done 2026-12-21: `drawSubtree(entity, renderer, SubtreeView{transform, clip, order})` and `drawnBounds` in the engine; a panel below the detail panel (window 760x680) with the selection fitted (at most 4x, on whole pixels) over a checkered backdrop, drawn into the Inspector's surface after its scene; notes for nothing selected, hidden, draws nothing; `dev::renderView`, `dev::renderViewTransform`. Then (owner's request, as the basis of the template editor): the view shows what is selected outside it (tree, breadcrumb, application) and keeps that root while clicks in it select (same place again: the parent), the selection's handles work in it through the view's fit (frozen during a drag), `dev::renderViewHandlePosition`, `PointerHeld::modifiers`. Then: a hover outline in the view, the wheel pans it and Ctrl+wheel zooms it (a Fit button; the engine's `TakesWheel` / `WheelTurned`), the fit holds still for changes of a pixel or two, `dev::renderViewHovered`, a browser test step. Differences from the plan: the subtree's layers and stacking contexts become steps of z on the panel's (since 2026-12-22; first only z and scene order decided within it). | 2 | `SceneTest.DrawSubtree*`, `InteractionTest.DrawnBounds*`, `DevModeTest.TheRenderView*`, `RenderViewTest.*`, `ScrollTest.TakesWheel*`; GPU `RenderViewTest` (Metal) comparing with the subtree drawn in place; browser test step (hover, a handle, zoom, pan). |
| 11 | **Split panes + dock space** (engine, general): splits with handles, tab stacks, drop zones, persistence; the Inspector's panels become docked tabs. Split panes done 2026-12-21: `SplitPane{vertical, ratios, minPane, divider}` (percent rules in proportion, dividers dragged or moved by arrow keys, `SplitResized`, persisted ratios), Gallery page (now Docking). Dock space done 2026-12-21: `DockSpace{group}` over SplitPanes and Tabs stacks, drop zones (edges: beside, middle: into) with a preview, `TabDockRequested` and `dockTab`, requests of a dock's stacks at the DockSpace, emptied stacks pruned and one-pane splits collapsed; Gallery page Docking. Persistence done 2026-12-21: `Tabs::keys`, Tabs saved by key, `DockSpace` layout saved and restored around the app's tabs (`key/layout`). Inspector docked done 2026-12-22: tabs Entities, Details and Render in a DockSpace (`plum-dev/dock`), panels torn off into windows of the Inspector's world (the render view draws into the window that shows it), closing such a window docks its panels back, dev mode off closes them. Chunk 11 done. | widget: -; use: 6, 7, 10 | Widget tests; Gallery page; Inspector docked. Can run in parallel with 6–10. |
| 11b | **Structure editing in the entity tree** (owner, 2026-12-22). Done 2026-12-22: `TreeView::draggable` with `TreeMoveRequested` and `moveTreeItem` (engine), `cloneSubtree` with the `MakesParts` trait (engine), the Inspector's `StructureEditor` (`plum/dev/src/tree_edit.cpp`): add child (Empty, Box, Text, Row, Column, Button), duplicate, copy, cut, paste, move up/down, delete, drag to move, each an undo step; deleted entities are set aside disabled for undo. | 5, 6, 7 | `DraggableTreeTest.*`, `CloneTest.*`, `StructureEditTest.*`; browser test step for the tree drag (sandbox Tree page). |
| 12 | **Templates core**: definition, `instantiate`, `InstanceOf`, parts, nested templates, per-field overrides, value and structure propagation; templates written in C++ first. Done 2026-12-22: `plum/ecs/templates.hpp` (`makeTemplate`, `instantiate`, `InstanceOf`, `Part`/`part`, `TemplateOverrides`, `isOverridden`/`revertOverride`, `templateChanged`, `syncTemplates` in `UiSystem::update`); templates are flecs prefab trees, instances plain copies. Differences from the plan: the sync runs in `UiSystem::update` in every build (costs one check when nothing is marked) instead of a dev hook, and changes are marked explicitly (`templateChanged`; `writeField` does it) rather than detected, since an observer would cost every `set`; overrides are recorded when a template change meets an instance's own value (no override API needed); an instance inside a template is a live copy (the nested template's changes travel through it), written to files as a reference plus overrides in chunk 13. | 3 | Unit tests (propagation, overrides, add/remove child, nested, no cycles); guide recipe. |
| 13 | **Storage** (D9). Done 2026-12-22: parser, compiled form and writer (`plum/ecs/template_file.hpp`), compiling a folder in (`plum_add_templates`, `plum/ecs/template_folder.hpp`), hot reload and saving in builds with dev tools (`plum/dev/template_files.hpp`). | 12 | Round-trip tests; a file change updates running instances. |
| 14 | **Behaviors**: `part()`, behavior contracts registered in code, run at instantiation, missing parts reported. Done 2026-12-22: `plum/ecs/behaviors.hpp` (`behavior<Contract>(world, name, run)`, `PartRef`, `Behaviors`, `BehaviorErrors`, `behaviorProblems`). Beyond the plan: a behavior is detached and run again when a template change gives its instance other parts or names. | 12 | Tests; the sandbox's Templates page has a counter behavior. |
| 15 | **Template editing in the Inspector**: template list, edit template vs instance, overrides shown and reset, make template from selection, structure editing from the tree, undo. Done 2026-12-22: the Templates tab (`plum/dev/src/template_panel.cpp`), the detail panel's line about the template with Revert and Edit template, Make template and Add instance in the trees' menu, a preview instance in the render view whose handles edit the template. Differences from the plan: templates have a tree of their own beside the entity tree rather than being opened in it. | 7, 9, 12–14 | Browser test: change a template, instances follow. |
| 16 | **Inspector from templates** (D12). | 15 | The Inspector's panels are templates; guide chapter complete. |
| 17 | **Inspector on the web**. Done 2026-12-21 (pulled forward by the owner): `DevHooks::beforeUpdate` splits the page's input between the two worlds as item 4 of part B describes; `InCanvasWindow::close`. Open: screen-reader access to the in-page Inspector. | 2 | `DevModeTest.AnInPageInspectorTakesThePointerOverItAndTheKeysAfterAPressOnIt`; browser test step (drag, close button, F12). |
| 18 | **Template variants** (owner, 2026-12-22). Done 2026-12-22: `makeVariant` and what tools need (`changesOf`, `removedParts`, `restorePart`, `makeVariantFrom`), files (`variant`, `without`, `before`), the Inspector (New variant, Make variant, marks in the tree, the list of changes). A variant is a whole template whose root is an instance of its base, so using one costs nothing extra (`bench/template_bench`). | 12, 13, 15 | `VariantTest.*`, `TemplateFileTest.*`, `ChangesListTest.*`; browser test step. |

Things left for later: render-to-texture for the render view (roadmap 3.2), bindings by
name in templates (K.3), inspecting another process's
world, editing on the web with saving to a server.
